#include "OnlineAdmin.h"

#include "AppSettingsImpl.h"
#include "OnlineDialogs.h"
#include "PageUtil.h"
#include "ProjectOps.h"
#include "ConnectionTest.h"
#include "LicenseManager.h"
#include "Session.h"

#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QApplication>
#include <QGuiApplication>
#include <QPointer>
#include <QMessageBox>
#include <QThread>
#include <memory>

using namespace LicenseTool;

namespace
{
	// What a snapshot may change in the document: lets the refresh mark the project dirty only when it did.
	QString remembered(const ProjectDocument& doc)
	{
		QString s;
		for (const LicenseRecord& l : doc.licenses)
			s += l.hash + (l.onServer ? "s" : "-") + (l.blocked ? "b" : "-") + (l.pending ? "p" : "-") + ";";
		return s;
	}
}

OnlineAdmin::OnlineAdmin(Session* session, Preferences* prefs, QObject* parent)
	: QObject(parent), m_session(session), m_prefs(prefs), m_admin(this)
{
	m_statusText = "Cloudflare: not checked";
	connect(&m_admin, &ServerAdmin::progress, this, [this](quint64 job, const QString& line) {
		if (job == m_jobId)
			emit progress(line);
	});
}

OnlineAdmin::~OnlineAdmin()
{
	// First thing: a job that ends during the destruction must not call into members that are already gone.
	disconnect(&m_admin, nullptr, this, nullptr);
}

bool OnlineAdmin::validScriptsFolder(const QString& dir)
{
	return isScriptsFolder(dir);
}

QString OnlineAdmin::instance() const
{
	return m_session->isOpen() ? instanceNameFor(m_session->document()) : QString();
}

void OnlineAdmin::setCanned(const ServerSnapshot& snapshot, const QString& statusText)
{
	m_canned = true;
	m_snapshot = snapshot;
	m_hasSnapshot = true;
	m_statusText = statusText;
	m_loggedIn = true;
	emit statusChanged();
	emit snapshotChanged();
}

void OnlineAdmin::setBusy(bool busy)
{
	if (m_busy == busy)
		return;
	m_busy = busy;
	emit busyChanged();
}

void OnlineAdmin::projectChanged()
{
	if (m_canned)
		return;
	++m_generation;   // results of jobs of the previous project are dropped
	m_admin.cancelAll();
	if (!m_nonCancelable)   // a running `add` keeps the busy state until its answer arrived
	{
		m_jobId = 0;
		m_busy = false;
	}
	m_statusJob = 0;
	m_statusRunning = false;
	m_snapshot = ServerSnapshot();
	m_hasSnapshot = false;
	m_log.clear();
	m_loggedIn = false;
	m_statusDetail.clear();
	m_statusDoc = QJsonObject();
	m_lastTest = ConnectionRecord();
	m_statusText = "Cloudflare: not checked";
	emit busyChanged();
	emit snapshotChanged();
	emit statusChanged();
	if (m_session->isOpen() && m_session->document().onlineMode)
		checkStatus(nullptr, false);
}

QString OnlineAdmin::scriptsRoot() const
{
	return m_prefs->scriptsRoot;
}

void OnlineAdmin::applyPrefs()
{
	m_admin.setScriptsRoot(m_prefs->scriptsRoot);
}

void OnlineAdmin::setScriptsOverride(const QString& dir)
{
	m_prefs->scriptsRoot = dir;
	m_prefs->save();
	applyPrefs();
}

QString OnlineAdmin::friendlyText(const ScriptResult& r) const
{
	if (r.error == ServerError::unknownInstance)
		return "The server for " + instance() + " is not set up yet. Open the Server page and click Set up.";
	if (r.error == ServerError::notLoggedIn)
		return "Log in on the Server page.";
	if (r.error == ServerError::toolsMissing)
		return "The Cloudflare tools (wrangler) are not installed. Click \"Refresh status\" on the Server page to install them.";
	return r.message.isEmpty() ? serverErrorName(r.error) : r.message;
}
QString OnlineAdmin::friendlyMessage(const ScriptResult& r) const
{
	const QString text = friendlyText(r);
	return r.message.isEmpty() || r.message == text ? text : text + "\n\nDetails: " + r.message;
}

void OnlineAdmin::offerInstall(QWidget* parent)
{
	if (m_busy)
		return;
	if (!m_prefs->installToolsAllowed)
	{
		QMessageBox box(QMessageBox::Question, "Install the Cloudflare tools",
						"The online functions need the Cloudflare tools (wrangler). Install them now?\n\nThis downloads the packages listed in package-lock.json from the npm registry "
						"(about 300 MB) into " + QDir::toNativeSeparators(m_admin.effectiveRoot() + "/node_modules") + ".",
						QMessageBox::Yes | QMessageBox::No, parent);
		box.setTextFormat(Qt::PlainText);
		if (box.exec() != QMessageBox::Yes)
			return;
		m_prefs->installToolsAllowed = true;
		m_prefs->save();
	}
	m_nonCancelable = false;
	setBusy(true);
	m_statusText = "Cloudflare: installing tools...";
	emit statusChanged();
	if (QFileInfo::exists(m_admin.effectiveRoot() + "/node_modules/wrangler/bin/wrangler.js"))
		emit progress("The installed Cloudflare tools do not match package-lock.json (tool update): reinstalling them.");
	emit progress("Installing the Cloudflare tools (npm ci --omit=dev). This can take a few minutes.");
	QPointer<QWidget> owner(parent);
	track(m_admin.runInstall(), nullptr, [this, owner](const ScriptResult& r) {
		if (r.ok())
			checkStatus(nullptr, false);
		else
		{
			m_statusText = "Cloudflare: tools missing";
			emit statusChanged();
			emit progress("Installation failed: " + friendlyMessage(r));   // the log must never end silently
			if (r.error != ServerError::canceled)
				PageUtil::messagePlain(owner ? owner.data() : QApplication::activeWindow(), QMessageBox::Warning, "Installation failed", friendlyMessage(r) + "\n\nThe log on the Server page shows the output of npm.");
		}
	});
}

bool OnlineAdmin::ensureReady(QWidget* parent)
{
	if (m_canned)
		return false;
	applyPrefs();
	QString error;
	if (m_admin.resolveNode(&error).isEmpty())
	{
		QMessageBox::warning(parent, "Node.js not found", error);
		return false;
	}
	if (m_admin.effectiveRoot(&error).isEmpty())
	{
		QMessageBox::warning(parent, "Server scripts", error);
		return false;
	}
	if (!m_admin.toolsInstalled())
	{
		offerInstall(parent);
		return false;
	}
	return true;
}

void OnlineAdmin::checkStatus(QWidget* parent, bool interactive)
{
	if (m_canned || m_statusRunning)
		return;
	if (interactive)
	{
		if (!ensureReady(parent))
			return;
	}
	else
	{
		applyPrefs();
		if (m_admin.resolveNode().isEmpty() || !m_admin.toolsInstalled())   // quietly: nothing is asked or installed without a click
			return;
	}
	m_statusRunning = true;
	m_statusText = "Cloudflare: checking...";
	emit statusChanged();
	const quint64 gen = m_generation;
	const quint64 job = m_admin.runStatus(instance());
	m_statusJob = job;
	auto conn = std::make_shared<QMetaObject::Connection>();
	*conn = connect(&m_admin, &ServerAdmin::finished, this, [this, job, gen, conn](quint64 id, const ScriptResult& r) {
		if (id != job)
			return;
		disconnect(*conn);
		if (job != m_statusJob || gen != m_generation)   // a stale answer must not overwrite the chip
			return;
		m_statusJob = 0;
		m_statusRunning = false;
		acceptStatus(r);
	});
}

bool OnlineAdmin::startConnectionTest(QWidget* parent)
{
	if (m_canned || !m_session->isOpen() || m_testRunning)
		return false;
	const ProjectDocument& doc = m_session->document();
	if (doc.serverUrl.isEmpty())
	{
		QMessageBox::information(parent, "Connection test", "The project has no server URL yet. Deploy the server first.");
		return false;
	}
	// The WinHTTP client blocks: it runs in a thread of its own that owns nothing of the tool and ends by itself.
	const QString url = doc.serverUrl, pub = doc.serverKey.publicPem;
	auto result = std::make_shared<LicenseTool::ConnectionResult>();
	const quint64 gen = m_generation;
	QThread* t = QThread::create([result, url, pub]() { *result = runConnectionTest(url, pub); });
	connect(t, &QThread::finished, t, &QObject::deleteLater);
	m_testRunning = true;
	m_lastTest = ConnectionRecord();
	connect(t, &QThread::finished, this, [this, result, gen]() {
		m_testRunning = false;
		if (gen == m_generation)   // the project was not changed meanwhile
		{
			m_lastTest.done = true;
			m_lastTest.ok = result->ok;
			m_lastTest.text = result->text;
			m_lastTest.at = currentIsoUtc();
		}
		emit connectionTestChanged();
	});
	t->start();
	emit connectionTestChanged();
	return true;
}

void OnlineAdmin::cancelCurrent()
{
	if (m_busy && !m_nonCancelable && m_jobId)
		m_admin.cancel(m_jobId);
	if (m_statusRunning && m_statusJob)
		m_admin.cancel(m_statusJob);
}

void OnlineAdmin::forgetServer()
{
	if (m_canned || !m_session->isOpen())
		return;
	m_snapshot = ServerSnapshot();
	m_snapshot.readAt = currentIsoUtc();
	m_hasSnapshot = true;
	bool changed = false;
	for (LicenseRecord& l : m_session->document().licenses)
		if (l.kind == "online" && l.onServer)
		{
			l.onServer = false;
			changed = true;
		}
	if (changed)
		m_session->markChanged();
	emit snapshotChanged();
}

void OnlineAdmin::acceptStatus(const ScriptResult& r)
{
	if (r.error == ServerError::canceled)
	{
		m_statusText = "Cloudflare: not checked";
		m_statusDetail.clear();
		emit statusChanged();
		return;
	}
	if (!r.ok())
	{
		m_loggedIn = false;
		m_statusDoc = QJsonObject();
		m_statusText = r.error == ServerError::nodeMissing ? "Cloudflare: Node.js missing" : r.error == ServerError::toolsMissing ? "Cloudflare: tools missing" : "Cloudflare: error";
		m_statusDetail = friendlyMessage(r);
	}
	else
	{
		m_statusDoc = r.doc;
		m_loggedIn = r.doc.value("loggedIn").toBool();
		const QString account = r.doc.value("account").toString().left(80);
		m_statusText = m_loggedIn ? "Cloudflare: " + (account.isEmpty() ? QString("logged in") : account) : "Cloudflare: not logged in";
		m_statusDetail = m_loggedIn ? QString() : "Log in on the Server page.";
	}
	emit statusChanged();
}

bool OnlineAdmin::refresh(QWidget* parent)
{
	return run(parent, callSnapshot(), [this](const ScriptResult& r) {
		if (!r.ok())
		{
			emit notice(r.message, true);
			return;
		}
		ServerSnapshot snap;
		QString error;
		if (!parseSnapshot(r.doc, snap, &error, r.startedAt))
		{
			emit notice("The server answer could not be read: " + error, true);
			return;
		}
		m_snapshot = snap;
		m_hasSnapshot = true;
		if (m_session->isOpen())
		{
			// Remembers onServer / blocked and settles pending records (spec 9.1, 9.2).
			const QString before = remembered(m_session->document());
			applySnapshot(m_session->document(), m_snapshot);
			if (remembered(m_session->document()) != before)
				m_session->markChanged();
		}
		emit snapshotChanged();
		emit notice(QString(), false);
	});
}

bool OnlineAdmin::run(QWidget* parent, const OnlineCall& call, Done done)
{
	if (m_canned)
	{
		emit notice("Screenshot mode: no server calls.", true);
		return false;
	}
	if (m_busy)
		return false;
	if (!call.ok)
	{
		QMessageBox::warning(parent, "Not sent", call.error);
		return false;
	}
	if (!ensureReady(parent))
		return false;
	const bool isAdd = call.command == "add";
	m_nonCancelable = isAdd;
	setBusy(true);
	const quint64 job = m_admin.runLicense(call.command, instance(), call.options);
	track(job, isAdd ? std::function<void(const ScriptResult&)>([this](const ScriptResult& r) { lateAdd(r); }) : nullptr, done);
	return true;
}

bool OnlineAdmin::runServer(QWidget* parent, ServerAction action, int leaseDays, int maxReleases, Done done)
{
	if (m_canned)
	{
		emit notice("Screenshot mode: no server calls.", true);
		return false;
	}
	if (m_busy || !m_session->isOpen())
		return false;
	const ProjectDocument& doc = m_session->document();
	if (action == ServerAction::setup && (doc.serverKey.privatePem.isEmpty() || doc.appKeyHex.isEmpty()))
	{
		QMessageBox::warning(parent, "No keys", "The project has no signing key or no application key, so there is nothing to deploy. "
							 "Create a project with keys or import the keys folder of an existing instance.");
		return false;
	}
	if (!ensureReady(parent))
		return false;
	m_nonCancelable = action != ServerAction::login;
	setBusy(true);
	quint64 job = 0;
	if (action == ServerAction::login)
		job = m_admin.runLogin(instance());
	else if (action == ServerAction::setup)
		job = m_admin.runSetup(instance(), leaseDays, maxReleases, doc.serverKey.privatePem, doc.appKeyHex);   // the keys go into the child's environment only
	else
		job = m_admin.runDelete(instance());
	track(job, action == ServerAction::setup ? std::function<void(const ScriptResult&)>([](const ScriptResult& r) {
			  if (r.ok())
				  PageUtil::messagePlain(nullptr, QMessageBox::Information, "Server deployed after the project changed",
										 "A server instance was deployed, but the project it belonged to is not open any more. Its URL was not stored: " +
											 r.doc.value("url").toString().left(200));
		  }) : nullptr, done);
	return true;
}

bool OnlineAdmin::runBackup(QWidget* parent, bool restore, const QString& instanceName, const QString& file, bool replace, Done done)
{
	if (m_canned)
	{
		emit notice("Screenshot mode: no server calls.", true);
		return false;
	}
	if (m_busy || !m_session->isOpen())
		return false;
	if (!m_prefs->scriptsRoot.isEmpty() && !QFileInfo(m_prefs->scriptsRoot + "/scripts/backup.mjs").isFile())
	{
		QMessageBox::warning(parent, "Server scripts", "Your scripts folder has no scripts/backup.mjs, which the server backup needs. Copy it from server/cloudflare/scripts or switch back to the built-in scripts (Server page, Scripts folder).");
		return false;
	}
	if (!ensureReady(parent))
		return false;
	m_nonCancelable = restore;
	setBusy(true);
	const quint64 job = restore ? m_admin.runBackupImport(instanceName, file, replace) : m_admin.runBackupExport(instanceName, file);
	track(job, nullptr, done);
	return true;
}

bool OnlineAdmin::runSafeReplace(QWidget* parent, const QString& instanceName, const QString& dumpFile, const QString& safetyFile, std::shared_ptr<QTemporaryDir> tmp, Done done)
{
	const QString plainFile = tmp->filePath("safety.sql");
	return runBackup(parent, false, instanceName, plainFile, false, [this, parent, instanceName, dumpFile, safetyFile, plainFile, tmp, done](const ScriptResult& r) {
		auto fail = [&done](const QString& message) {
			ScriptResult x;
			x.error = ServerError::startFailed;
			x.message = message;
			done(x);
		};
		if (!r.ok())
		{
			ScriptResult x = r;
			x.message = "The safety backup of the instance failed, nothing was replaced: " + r.message;
			done(x);
			return;
		}
		QByteArray plain, sealed;
		QFile f(plainFile);
		const bool read = f.open(QIODevice::ReadOnly) && (plain = f.readAll(), true);
		f.close();
		QFile::remove(plainFile);
		const ProjectStore::Error e = read ? m_session->encryptBlob(ProjectStore::serverBackupMagic(), ProjectStore::serverBackupPlain(m_session->document(), instanceName, plain), sealed) : ProjectStore::Error::ioError;
		wipeBytes(plain);
		QSaveFile out(safetyFile);
		if (e != ProjectStore::Error::none || !out.open(QIODevice::WriteOnly) || out.write(sealed) != sealed.size() || !out.commit())
		{
			fail("The safety backup could not be written, nothing was replaced.");
			return;
		}
		if (!runBackup(parent, true, instanceName, dumpFile, true, done))
			fail("The restore could not be started; nothing was replaced.");
	});
}

void OnlineAdmin::track(quint64 job, std::function<void(const ScriptResult&)> late, Done done)
{
	const quint64 gen = m_generation;
	m_jobId = job;
	auto conn = std::make_shared<QMetaObject::Connection>();
	*conn = connect(&m_admin, &ServerAdmin::finished, this, [this, job, gen, late, conn, done](quint64 id, const ScriptResult& r) {
		if (id != job)
			return;
		disconnect(*conn);
		if (m_jobId == job)   // the current job: free the page before done() (it may start the next call)
		{
			m_jobId = 0;
			m_nonCancelable = false;
			setBusy(false);
		}
		if (gen != m_generation)
		{
			// The project changed meanwhile: nothing of this answer goes into the open document.
			if (late)
				late(r);
			return;
		}
		m_log = r.log;
		if (!r.ok() && !r.message.isEmpty())
			m_log += (m_log.isEmpty() || m_log.endsWith('\n') ? "" : "\n") + QString("Error: ") + r.message + "\n";
		emit logChanged();
		done(r);
	});
}

void OnlineAdmin::lateAdd(const ScriptResult& r)
{
	const QString id = r.ok() ? r.doc.value("id").toString() : r.failedId;
	const QString hash = r.ok() ? r.doc.value("hash").toString() : r.failedHash;
	if (id.isEmpty())
		return;
	// Shown once. The id is never written into a project that was not the one the license was made for.
	const QString key = QString::fromStdString(LicenseManager::License::formatProductKey(id.toStdString()));
	if (QMessageBox::question(nullptr, "License created after the project changed",
							  "A license was created on the server, but the project it belonged to is not open any more. It is not stored in any project.\n\n"
							  "Copy its product key and hash to the clipboard now? Keep them: without them the license can only be found again by its hash on the server.",
							  QMessageBox::Yes | QMessageBox::No) == QMessageBox::Yes)
		QGuiApplication::clipboard()->setText("Product key: " + key + "\nHash: " + hash);
}

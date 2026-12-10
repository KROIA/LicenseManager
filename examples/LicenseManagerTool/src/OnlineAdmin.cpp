#include "OnlineAdmin.h"

#include "AppSettingsImpl.h"
#include "OnlineDialogs.h"
#include "LicenseManager.h"
#include "Session.h"

#include <QClipboard>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMessageBox>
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
	m_statusText = "Cloudflare: not checked";
	emit busyChanged();
	emit snapshotChanged();
	emit statusChanged();
	if (m_session->isOpen() && m_session->document().onlineMode && validScriptsFolder(m_prefs->scriptsRoot))
		checkStatus(nullptr, false);
}

bool OnlineAdmin::ensureReady(QWidget* parent)
{
	if (m_canned)
		return false;
	if (!validScriptsFolder(m_prefs->scriptsRoot))
	{
		// Nothing is run before the user confirmed a folder: the scripts are started with this user's rights.
		ScriptsFolderDialog dlg(m_admin.autoScriptsRoot(), parent);
		if (dlg.exec() != QDialog::Accepted)
			return false;
		m_prefs->scriptsRoot = QFileInfo(dlg.path()).canonicalFilePath();   // absolute and resolved: it never depends on the working directory
		if (!validScriptsFolder(m_prefs->scriptsRoot))
		{
			m_prefs->scriptsRoot.clear();
			return false;
		}
		m_prefs->save();
	}
	m_admin.setScriptsRoot(m_prefs->scriptsRoot);
	QString error;
	if (m_admin.resolveNode(&error).isEmpty())
	{
		QMessageBox::warning(parent, "Node.js not found", error.isEmpty() ? QString("Node.js was not found. Install Node.js and restart the tool.") : error);
		return false;
	}
	return true;
}

void OnlineAdmin::checkStatus(QWidget* parent, bool interactive)
{
	if (m_canned || m_statusRunning)
		return;
	if (interactive ? !ensureReady(parent) : !validScriptsFolder(m_prefs->scriptsRoot))
		return;
	m_admin.setScriptsRoot(m_prefs->scriptsRoot);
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
		if (!r.ok())
		{
			m_loggedIn = false;
			m_statusText = r.error == ServerError::nodeMissing ? "Cloudflare: Node.js missing" : "Cloudflare: error";
			m_statusDetail = r.message;
		}
		else
		{
			m_loggedIn = r.doc.value("loggedIn").toBool();
			const QString account = r.doc.value("account").toString().left(80);
			m_statusText = m_loggedIn ? "Cloudflare: " + (account.isEmpty() ? QString("logged in") : account) : "Cloudflare: not logged in";
			m_statusDetail = m_loggedIn ? QString() : "Run setup-cloudflare.bat in the scripts folder (a browser window opens for the login), then click here again.";
		}
		emit statusChanged();
	});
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
	const quint64 gen = m_generation;
	const bool isAdd = call.command == "add";
	m_nonCancelable = isAdd;
	setBusy(true);
	const quint64 job = m_admin.runLicense(call.command, instance(), call.options);
	m_jobId = job;
	auto conn = std::make_shared<QMetaObject::Connection>();
	*conn = connect(&m_admin, &ServerAdmin::finished, this, [this, job, gen, isAdd, conn, done](quint64 id, const ScriptResult& r) {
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
			if (isAdd)
				lateAdd(r);
			return;
		}
		m_log = r.log;
		emit logChanged();
		done(r);
	});
	return true;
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

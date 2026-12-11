#include "ServerPage.h"

#include "Dialogs.h"
#include "OnlineAdmin.h"
#include "OnlineDialogs.h"
#include "PageUtil.h"
#include "ProjectOps.h"
#include "Session.h"
#include "ToolRules.h"

#include <QDate>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QJsonObject>
#include <QLineEdit>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QStyle>
#include <QUrl>
#include <QVBoxLayout>
#include <memory>

using namespace LicenseTool;
using PageUtil::label;

namespace
{
	QLabel* value()
	{
		QLabel* l = new QLabel;
		l->setTextFormat(Qt::PlainText);   // the values come from scripts and the project: never rich text
		l->setTextInteractionFlags(Qt::TextSelectableByMouse);
		l->setWordWrap(true);
		return l;
	}
}

ServerPage::ServerPage(Session* session, OnlineAdmin* online, QWidget* parent)
	: QFrame(parent), m_session(session), m_online(online)
{
	setObjectName("page");
	m_login = value();
	m_instance = value();
	m_config = value();
	m_database = value();
	m_deployment = value();
	m_url = value();
	m_deployed = value();
	m_settings = value();
	m_folder = value();
	m_lastBackup = value();
	m_lastBackup->setProperty("testId", "serverLastBackup");
	m_result = label(QString(), "muted");
	m_modeNote = label(QString(), "muted");
	QFormLayout* form = new QFormLayout;
	form->setHorizontalSpacing(24);
	form->setVerticalSpacing(6);
	form->addRow("Cloudflare login", m_login);
	form->addRow("Instance", m_instance);
	form->addRow("Instance configuration", m_config);
	form->addRow("Database id", m_database);
	form->addRow("Last deployment (Cloudflare)", m_deployment);
	form->addRow("Server URL (project)", m_url);
	form->addRow("Deployed from this tool", m_deployed);
	form->addRow("Lease / releases (project)", m_settings);
	form->addRow("Last server backup", m_lastBackup);
	form->addRow("Server scripts", m_folder);

	m_cancelBtn = new QPushButton("Cancel");
	m_cancelBtn->setToolTip("Stops the login or the status check (set up and delete cannot be stopped)");
	m_refreshBtn = new QPushButton("Refresh status");
	m_loginBtn = new QPushButton("Log in...");
	m_testBtn = new QPushButton("Connection test");
	m_dashBtn = new QPushButton("Open Cloudflare dashboard");
	m_setupBtn = new QPushButton("Set up / Deploy again...");
	m_setupBtn->setObjectName("primary");
	m_settingsBtn = new QPushButton("Change settings...");
	m_deleteBtn = new QPushButton("Delete server...");
	m_backupBtn = new QPushButton("Download server backup...");
	m_backupBtn->setObjectName("serverBackup");
	m_backupBtn->setToolTip("Saves the licenses, activations and releases of the server, encrypted with the project password");
	m_restoreBtn = new QPushButton("Restore server backup...");
	m_restoreBtn->setObjectName("serverRestore");
	m_restoreBtn->setToolTip("Writes a server backup into an instance (to move the server, or after a loss)");
	m_folderBtn = new QPushButton("Scripts folder (advanced)...");
	QHBoxLayout* row1 = new QHBoxLayout;
	for (QPushButton* b : {m_refreshBtn, m_loginBtn, m_testBtn, m_dashBtn, m_cancelBtn})
		row1->addWidget(b);
	row1->addStretch(1);
	QHBoxLayout* row2 = new QHBoxLayout;
	for (QPushButton* b : {m_setupBtn, m_settingsBtn, m_deleteBtn, m_folderBtn})
		row2->addWidget(b);
	row2->addStretch(1);

	QHBoxLayout* row3 = new QHBoxLayout;
	row3->addWidget(m_backupBtn);
	row3->addWidget(m_restoreBtn);
	row3->addStretch(1);

	m_log = new QPlainTextEdit;
	m_log->setReadOnly(true);
	m_log->setMinimumHeight(140);
	m_log->setMaximumBlockCount(2000);
	m_log->setAccessibleName("Server log");
	m_log->setPlaceholderText("The output of set up, deploy and delete (stderr of the script) appears here. It never holds keys.");

	QVBoxLayout* top = new QVBoxLayout(this);
	top->setContentsMargins(20, 16, 20, 16);
	top->setSpacing(8);
	top->addWidget(label("Server", "h1"));
	top->addWidget(m_modeNote);
	top->addLayout(form);
	top->addWidget(label("STATUS AND TESTS", "h2"));
	top->addLayout(row1);
	top->addWidget(label("The connection test sends one lease request with a made-up license id and expects \"unknown license\". It creates nothing. "
						 "Load figures (CPU time, request counts) stay in the Cloudflare dashboard.", "muted"));
	top->addWidget(label("DEPLOYMENT", "h2"));
	top->addLayout(row2);
	top->addWidget(label("Set up and deploy again use the keys of this project and are safe to repeat. The keys travel to the script through its "
						 "environment only; they are never shown, logged or written to a folder. Delete removes the Worker and the database from your account.", "muted"));
	top->addWidget(label("SERVER BACKUP", "h2"));
	top->addLayout(row3);
	top->addWidget(label("The backup holds the license data of the server (seats, activations), not the keys: they are in the project. To move the server, deploy the new "
						 "instance from this project, then restore. Tip: serve the Worker on your own domain (Cloudflare: custom domain or route) so the URL compiled into "
						 "your application survives a move. See \"Moving the license server\" in documentation/OnlineLicensing.md.", "muted"));
	top->addWidget(m_result);
	top->addWidget(label("LOG", "h2"));
	top->addWidget(m_log, 1);

	connect(m_cancelBtn, &QPushButton::clicked, this, [this]() { m_online->cancelCurrent(); });
	connect(m_refreshBtn, &QPushButton::clicked, this, [this]() { m_online->checkStatus(this, true); });
	connect(m_loginBtn, &QPushButton::clicked, this, &ServerPage::login);
	connect(m_testBtn, &QPushButton::clicked, this, &ServerPage::connectionTest);
	connect(m_dashBtn, &QPushButton::clicked, this, &ServerPage::openDashboard);
	connect(m_setupBtn, &QPushButton::clicked, this, [this]() { deploy(false); });
	connect(m_settingsBtn, &QPushButton::clicked, this, [this]() { deploy(true); });
	connect(m_deleteBtn, &QPushButton::clicked, this, &ServerPage::deleteServer);
	connect(m_backupBtn, &QPushButton::clicked, this, &ServerPage::backupServer);
	connect(m_restoreBtn, &QPushButton::clicked, this, &ServerPage::restoreServer);
	connect(m_folderBtn, &QPushButton::clicked, this, &ServerPage::chooseScriptsFolder);
	connect(m_online, &OnlineAdmin::progress, this, [this](const QString& line) { m_log->appendPlainText(line); });
	connect(m_online, &OnlineAdmin::statusChanged, this, &ServerPage::refresh);
	connect(m_online, &OnlineAdmin::connectionTestChanged, this, [this]() {
		const OnlineAdmin::ConnectionRecord t = m_online->lastConnectionTest();
		if (m_online->connectionTestRunning())
			setResult("Testing...", false);
		else if (t.done)
			setResult("Connection test: " + t.text, !t.ok);
		refresh();
	});
	connect(m_online, &OnlineAdmin::busyChanged, this, &ServerPage::refresh);
	auto changed = [this]() { ++m_epoch; m_log->clear(); setResult(QString(), false); refresh(); };
	connect(session, &Session::opened, this, changed);
	connect(session, &Session::closed, this, changed);
	connect(session, &Session::changed, this, &ServerPage::refresh);
	refresh();
}

ServerPage::~ServerPage() = default;

void ServerPage::setResult(const QString& text, bool error)
{
	m_result->setText(text);
	m_result->setObjectName(error ? "crit" : "muted");
	m_result->style()->unpolish(m_result);
	m_result->style()->polish(m_result);
}

void ServerPage::showSample(const QStringList& logLines, const QString& result, bool error)
{
	m_log->setPlainText(logLines.join('\n'));
	setResult(result, error);
}

void ServerPage::startLog(const QString& heading)
{
	m_log->clear();
	m_log->appendPlainText(heading);
	setResult(QString(), false);
}

void ServerPage::refresh()
{
	const bool open = m_session->isOpen();
	const ProjectDocument* d = open ? &m_session->document() : nullptr;
	const bool online = d && d->onlineMode;
	m_modeNote->setText(online ? QString() : "This project uses the offline mode only: it has no server.");
	const QJsonObject st = m_online->statusDoc();
	m_login->setText(m_online->statusText().mid(QString("Cloudflare: ").size()));
	m_instance->setText(online ? m_online->instance() : QString());
	auto known = [&st](const char* key, const QString& none) {
		if (!st.contains(key))
			return QString("not read yet");
		const QJsonValue v = st.value(key);
		return v.isString() && !v.toString().isEmpty() ? v.toString().left(200) : none;
	};
	m_config->setText(st.contains("instanceConfig") ? (st.value("instanceConfig").toBool() ? "present" : "none: not deployed from this computer yet") : "not read yet");
	m_database->setText(known("databaseId", "none"));
	m_deployment->setText(known("lastDeployment", "none or not readable"));
	m_url->setText(d && !d->serverUrl.isEmpty() ? d->serverUrl : QString("(not set)"));
	m_deployed->setText(d && !d->serverDeployedAt.isEmpty() ? QString(d->serverDeployedAt).replace('T', ' ') + " UTC" : QString("never"));
	m_settings->setText(d ? QString("%1 days / %2 releases per 30 days / request log %3").arg(d->leaseDays).arg(d->maxReleasesPer30Days).arg(d->requestLogMaxRows > 0 ? QString("%1 rows").arg(d->requestLogMaxRows) : QString("off")) : QString());
	m_folder->setText(m_online->scriptsRoot().isEmpty() ? "built into the tool, extracted to " + QDir::toNativeSeparators(m_online->builtInFolder())
														: "your folder: " + QDir::toNativeSeparators(m_online->scriptsRoot()));
	const bool busy = m_online->busy() || m_online->statusRunning();
	m_lastBackup->setText(d && !d->lastServerBackup.isEmpty() ? QString(d->lastServerBackup).replace('T', ' ') + " UTC" : QString("never"));
	for (QPushButton* b : {m_refreshBtn, m_loginBtn, m_testBtn, m_setupBtn, m_settingsBtn, m_deleteBtn, m_backupBtn, m_restoreBtn})
		b->setEnabled(online && !busy);
	if (m_online->connectionTestRunning())
		m_testBtn->setEnabled(false);
	m_dashBtn->setEnabled(online);
	m_folderBtn->setEnabled(!m_online->busy());
	m_cancelBtn->setVisible(m_online->cancelable());
}

bool ServerPage::jobBlocked()
{
	if (!m_online->busy())
		return false;
	QMessageBox::information(this, "Server call running", "A server call is running; wait for it to finish.");
	return true;
}

void ServerPage::afterFailure(const QString& title, const QString& message, bool subdomainHint)
{
	setResult(message, true);
	QString text = message;
	// Only a deployment that never worked can be waiting for the workers.dev subdomain; never point to the batch file here:
	// running it against a live instance would replace its keys.
	if (subdomainHint)
		text += "\n\nIf the log mentions a workers.dev subdomain: register a workers.dev subdomain in the Cloudflare dashboard (Workers & Pages), then click Deploy again.";
	PageUtil::messagePlain(this, QMessageBox::Warning, title, text);
}

void ServerPage::login()
{
	if (jobBlocked())
		return;
	startLog("Cloudflare login: a browser window opens. Finish the login there, or press Cancel.");
	QPointer<ServerPage> self(this);
	m_online->runServer(this, OnlineAdmin::ServerAction::login, 0, -1, -1, [self](const ScriptResult& r) {
		if (!self)
			return;
		if (r.error == ServerError::canceled)
		{
			self->setResult("Login canceled.", false);
			return;
		}
		if (!r.ok())
		{
			self->afterFailure("Login failed", self->m_online->friendlyMessage(r));
			return;
		}
		self->m_online->acceptStatus(r);
		self->setResult(self->m_online->loggedIn() ? "Logged in." : "Still not logged in.", !self->m_online->loggedIn());
	});
}

void ServerPage::deploy(bool changeSettings)
{
	if (jobBlocked() || !m_session->isOpen())
		return;
	ProjectDocument& doc = m_session->document();
	int lease = doc.leaseDays, releases = doc.maxReleasesPer30Days, logRows = doc.requestLogMaxRows;
	const QString name = m_online->instance();
	const QJsonObject st = m_online->statusDoc();
	const bool firstDeploy = doc.serverDeployedAt.isEmpty();
	const bool lastDeploymentKnown = !st.value("lastDeployment").toString().isEmpty();
	bool existsAlready = false;
	if (firstDeploy)
	{
		if (!st.contains("instanceConfig"))
		{
			QMessageBox::information(this, "Read the status first",
									 "Before this project deploys for the first time, the tool checks whether an instance named \"" + name + "\" already exists. "
									 "Click \"Refresh status\" (and log in if needed), then try again.");
			return;
		}
		existsAlready = st.value("instanceConfig").toBool() || lastDeploymentKnown;
	}
	if (changeSettings)
	{
		ServerSettingsDialog dlg(name, lease, releases, logRows, this);
		if (dlg.exec() != QDialog::Accepted)
			return;
		lease = dlg.leaseDays();
		releases = dlg.maxReleases();
		logRows = dlg.logMaxRows();
	}
	if (existsAlready)
	{
		// This project has never deployed, but the instance exists: its keys would be replaced by this project's.
		QMessageBox box(QMessageBox::Warning, "Instance already exists",
						"An instance named \"" + name + "\" already exists in your Cloudflare account.\n\nDeploying from this project REPLACES its signing key and "
						"application key with the keys of this project. If this project does not hold the keys that instance was set up with, every customer of that "
						"instance loses access: their licenses no longer verify.\n\nIf this is the same application, import its keys folder instead of deploying.",
						QMessageBox::NoButton, this);
		box.setTextFormat(Qt::PlainText);
		QPushButton* go = box.addButton("Replace the keys and deploy", QMessageBox::DestructiveRole);
		box.addButton(QMessageBox::Cancel);
		box.setDefaultButton(QMessageBox::Cancel);
		box.exec();
		if (box.clickedButton() != go)
			return;
	}
	else if (!changeSettings)
	{
		QMessageBox box(QMessageBox::Question, "Set up / deploy again",
						"Instance: " + name + "\n\nDeploys the license server to your Cloudflare account: the Worker and the database \"" + name + "\" are created or updated "
						"with the keys of this project. This is safe to repeat.\n\nLease length " + QString::number(lease) + " days, " +
						QString::number(releases) + " seat releases per 30 days, request log " + (logRows > 0 ? QString::number(logRows) + " rows" : QString("off")) + " (the values of this project).",
						QMessageBox::NoButton, this);
		box.setTextFormat(Qt::PlainText);
		QPushButton* ok = box.addButton("Deploy", QMessageBox::AcceptRole);
		box.addButton(QMessageBox::Cancel);
		box.setDefaultButton(QMessageBox::Cancel);
		box.exec();
		if (box.clickedButton() != ok)
			return;
	}
	const bool neverDeployed = firstDeploy && !lastDeploymentKnown;
	startLog("Deploying " + name + "...");
	QPointer<ServerPage> self(this);
	m_online->runServer(this, OnlineAdmin::ServerAction::setup, lease, releases, logRows, [self, lease, releases, logRows, name, neverDeployed](const ScriptResult& r) {
		if (!self)
			return;
		if (!r.ok())
		{
			self->afterFailure("Deployment failed", self->m_online->friendlyMessage(r) +
												   "\n\nThe state of the server is not known. Refresh the status and look at the log.", neverDeployed);
			return;
		}
		ProjectDocument& doc = self->m_session->document();
		const QString url = r.doc.value("url").toString().trimmed();
		if (url.startsWith("https://") && url.size() <= 300)
			doc.serverUrl = url;
		doc.serverInstance = name;   // the project remembers which instance it deployed
		doc.leaseDays = lease;
		doc.maxReleasesPer30Days = releases;
		doc.requestLogMaxRows = logRows;
		doc.serverDeployedAt = currentIsoUtc();
		doc.serverProtocol = 2;   // the deployed scripts know PC lists (LM-53)
		self->m_session->markChanged();
		self->setResult(url.startsWith("https://") ? "Deployed. The server URL was stored in the project." : "Deployed, but the script returned no URL: the URL of the project is unchanged.", false);
		self->m_online->checkStatus(self, false);
	});
}

void ServerPage::chooseScriptsFolder()
{
	if (jobBlocked())
		return;
	ScriptsFolderDialog dlg(m_online->scriptsRoot(), this);
	const int rc = dlg.exec();
	if (rc == QDialog::Accepted)
		m_online->setScriptsOverride(QFileInfo(dlg.path()).canonicalFilePath());   // absolute and resolved: never depends on the working directory
	else if (rc == ScriptsFolderDialog::UseBuiltIn)
		m_online->setScriptsOverride(QString());
	else
		return;
	refresh();
	m_online->checkStatus(this, false);
}

void ServerPage::deleteServer()
{
	if (jobBlocked() || !m_session->isOpen())
		return;
	const QString name = m_online->instance();
	DeleteServerDialog dlg(name, this);
	if (dlg.exec() != QDialog::Accepted)
		return;
	startLog("Deleting " + name + "...");
	QPointer<ServerPage> self(this);
	m_online->runServer(this, OnlineAdmin::ServerAction::remove, 0, -1, -1, [self](const ScriptResult& r) {
		if (!self)
			return;
		if (!r.ok())
		{
			self->afterFailure("Delete failed", self->m_online->friendlyMessage(r) + "\n\nRefresh the status to see what is left.");
			return;
		}
		ProjectDocument& doc = self->m_session->document();
		doc.serverUrl.clear();   // the address is gone with the Worker; the licenses stay as local records
		doc.serverDeployedAt.clear();
		doc.serverProtocol = 1;
		self->m_session->markChanged();
		self->m_online->forgetServer();   // every online record is local only now
		self->setResult("Deleted. Local license records stay and show as \"local only\"; the keys stay in the project.", false);
		self->m_online->checkStatus(self, false);
	});
}

void ServerPage::backupServer()
{
	if (jobBlocked() || !m_session->isOpen())
		return;
	const QString name = m_online->instance();
	const QFileInfo project(m_session->path());
	const QString suggestion = project.absolutePath() + "/" + name + "-" + QDate::currentDate().toString("yyyy-MM-dd") + ".lmserverbackup";
	const QString dest = QFileDialog::getSaveFileName(this, "Download server backup", suggestion, "Server backup (*.lmserverbackup)");
	if (dest.isEmpty())
		return;
	if (isInsideGitWorkingTree(dest) &&
		QMessageBox::warning(this, "Git working tree", "The backup would be written inside a git working tree. Do not commit backups to a repository.\n\nWrite it here anyway?",
							 QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
		return;
	// The plain SQL only ever exists in this private temp folder; the folder is removed when the job is over, whatever the outcome.
	auto tmp = std::make_shared<QTemporaryDir>();
	if (!tmp->isValid())
	{
		afterFailure("Backup failed", "No private temporary folder could be created.");
		return;
	}
	const QString dump = tmp->filePath("dump.sql");
	startLog("Downloading the backup of " + name + "...");
	QPointer<ServerPage> self(this);
	m_online->runBackup(this, false, name, dump, false, [self, tmp, dump, dest, name](const ScriptResult& r) {
		if (!self)
			return;
		if (!r.ok())
		{
			self->afterFailure("Backup failed", self->m_online->friendlyMessage(r));
			return;
		}
		QByteArray plain, sealed;
		QFile f(dump);
		const bool read = f.open(QIODevice::ReadOnly) && (plain = f.readAll(), true);
		f.close();
		QFile::remove(dump);
		const ProjectStore::Error e = read ? self->m_session->encryptBlob(ProjectStore::serverBackupMagic(), ProjectStore::serverBackupPlain(self->m_session->document(), name, plain), sealed) : ProjectStore::Error::ioError;
		wipeBytes(plain);
		QSaveFile out(dest);   // atomic: an older backup at this path survives a failure
		if (e != ProjectStore::Error::none || !out.open(QIODevice::WriteOnly) || out.write(sealed) != sealed.size() || !out.commit())
		{
			self->afterFailure("Backup failed", "The backup could not be written to " + QDir::toNativeSeparators(dest) + ".");
			return;
		}
		self->m_session->document().lastServerBackup = currentIsoUtc();
		self->m_session->markChanged();
		self->setResult("Server backup written to " + QDir::toNativeSeparators(dest) + " (encrypted with the project password).", false);
	});
}

void ServerPage::restoreServer()
{
	if (jobBlocked() || !m_session->isOpen())
		return;
	const QString file = QFileDialog::getOpenFileName(this, "Restore server backup", QFileInfo(m_session->path()).absolutePath(), "Server backup (*.lmserverbackup)");
	if (file.isEmpty())
		return;
	QFile f(file);
	if (!f.open(QIODevice::ReadOnly) || f.size() > 256LL * 1024 * 1024)
	{
		PageUtil::messagePlain(this, QMessageBox::Warning, "Restore failed", "The file could not be read.");
		return;
	}
	const QByteArray bytes = f.readAll();
	f.close();
	PasswordPromptDialog prompt("Restore server backup", "Project password (the one the backup was made with):", this);
	if (prompt.exec() != QDialog::Accepted)
		return;
	QString password = prompt.password();
	QByteArray sealedPlain;
	const ProjectStore::Error e = ProjectStore::decryptBlob(ProjectStore::serverBackupMagic(), bytes, password, sealedPlain);
	wipeString(password);
	prompt.clearPassword();
	QJsonObject header;
	QByteArray plain;
	if (e == ProjectStore::Error::none && !ProjectStore::splitServerBackup(sealedPlain, header, plain))
	{
		wipeBytes(sealedPlain);
		PageUtil::messagePlain(this, QMessageBox::Warning, "Restore failed", "This backup has no header (it was not made by this version of the tool) and is refused.");
		return;
	}
	wipeBytes(sealedPlain);
	if (e != ProjectStore::Error::none)
	{
		PageUtil::messagePlain(this, QMessageBox::Warning, "Restore failed", ProjectStore::errorText(e));
		return;
	}
	const ProjectDocument& open = m_session->document();
	if (header.value("project").toString() != open.id)
	{
		QMessageBox other(QMessageBox::Warning, "Backup of another project",
						  "This backup belongs to the project \"" + header.value("projectName").toString() + "\" (" + header.value("project").toString() + "), but the open project is \"" +
						  open.name + "\" (" + open.id + ").\n\nRestoring it into an instance of this project mixes up licenses of two applications.", QMessageBox::NoButton, this);
		other.setTextFormat(Qt::PlainText);
		QPushButton* anyway = other.addButton("Restore anyway", QMessageBox::DestructiveRole);
		other.addButton(QMessageBox::Cancel);
		other.setDefaultButton(QMessageBox::Cancel);
		other.exec();
		if (other.clickedButton() != anyway)
		{
			wipeBytes(plain);
			return;
		}
	}
	bool ok = false;
	const QString instance = QInputDialog::getText(this, "Restore server backup", "Target instance (Worker name):", QLineEdit::Normal, m_online->instance(), &ok).trimmed();
	if (!ok)
	{
		wipeBytes(plain);
		return;
	}
	static const QRegularExpression valid(QRegularExpression::anchoredPattern("[a-z0-9][a-z0-9-]{0,53}"));
	if (!valid.match(instance).hasMatch())
	{
		wipeBytes(plain);
		PageUtil::messagePlain(this, QMessageBox::Warning, "Restore failed", "Not an instance name: lowercase letters, digits and dashes.");
		return;
	}
	QMessageBox box(QMessageBox::Question, "Restore server backup",
					"Restore the backup of the instance \"" + header.value("instance").toString() + "\" (made " + header.value("created").toString().replace('T', ' ') +
					" UTC) into the instance \"" + instance + "\" in your Cloudflare account?\n\nThe instance must already be deployed (same project, same keys). "
					"If it holds data, you are asked again before anything is replaced.", QMessageBox::NoButton, this);
	box.setTextFormat(Qt::PlainText);
	QPushButton* go = box.addButton("Restore", QMessageBox::AcceptRole);
	box.addButton(QMessageBox::Cancel);
	box.setDefaultButton(QMessageBox::Cancel);
	box.exec();
	if (box.clickedButton() != go)
	{
		wipeBytes(plain);
		return;
	}
	auto tmp = std::make_shared<QTemporaryDir>();
	const QString dump = tmp->filePath("restore.sql");
	QFile out(dump);
	const bool written = tmp->isValid() && out.open(QIODevice::WriteOnly) && out.write(plain) == plain.size();
	out.close();
	wipeBytes(plain);
	if (!written)
	{
		afterFailure("Restore failed", "The decrypted backup could not be written to a private temporary folder.");
		return;
	}
	runRestore(instance, dump, file, tmp);
}

void ServerPage::runRestore(const QString& instance, const QString& dump, const QString& backupFile, std::shared_ptr<QTemporaryDir> tmp, const QString& safetyFile)
{
	startLog(safetyFile.isEmpty() ? "Restoring into " + instance + "..." : "Saving a safety backup of " + instance + ", then restoring into it...");
	QPointer<ServerPage> self(this);
	const bool replace = !safetyFile.isEmpty();
	const QString safetyNote = replace ? "\n\nThe safety backup of the previous data is " + QDir::toNativeSeparators(safetyFile) + " (if it exists)." : QString();
	auto done = [self, instance, dump, backupFile, tmp, safetyFile, replace, safetyNote](const ScriptResult& r) {
		if (!self)
			return;
		if (r.error == ServerError::notEmpty && !replace)
		{
			QMessageBox box(QMessageBox::Warning, "Replace the data of the instance?",
							"The instance \"" + instance + "\" already holds data:\n" + r.message + "\n\nReplace ALL its licenses, activations and releases with the backup? "
							"Before that the tool saves the current data as an encrypted safety backup next to the chosen file.", QMessageBox::NoButton, self);
			box.setTextFormat(Qt::PlainText);
			QPushButton* go = box.addButton("Replace", QMessageBox::DestructiveRole);
			box.addButton(QMessageBox::Cancel);
			box.setDefaultButton(QMessageBox::Cancel);
			box.exec();
			const QString safety = QFileInfo(backupFile).absolutePath() + "/" + instance + "-before-restore-" + QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss") + ".lmserverbackup";
			if (box.clickedButton() == go && isInsideGitWorkingTree(safety) &&
				QMessageBox::warning(self, "Git working tree", "The safety backup would be written inside a git working tree. Do not commit backups to a repository.\n\nWrite it here anyway?",
									 QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
				self->setResult("Restore canceled; nothing was changed.", false);
			else if (box.clickedButton() == go)
				self->runRestore(instance, dump, backupFile, tmp, safety);
			else
				self->setResult("Restore canceled; nothing was changed.", false);
			return;
		}
		if (!r.ok())
		{
			self->afterFailure("Restore failed", self->m_online->friendlyMessage(r) + "\n\nThe state of the instance is not known. Refresh the online view and look at the log." + safetyNote);
			return;
		}
		self->setResult("Restored into " + instance + "." + (replace ? " Safety backup of the previous data: " + QDir::toNativeSeparators(safetyFile) : QString()), false);
		self->m_online->refresh(self);
	};
	if (replace)
		m_online->runSafeReplace(this, instance, dump, safetyFile, tmp, done);
	else
		m_online->runBackup(this, true, instance, dump, false, done);
}

void ServerPage::connectionTest()
{
	m_online->startConnectionTest(this);
}

void ServerPage::openDashboard()
{
	const QString name = m_online->instance();
	QUrl url("https://dash.cloudflare.com/");
	if (!name.isEmpty())
		url = QUrl("https://dash.cloudflare.com/?to=/:account/workers/services/view/" + name + "/production");
	QDesktopServices::openUrl(url);
}

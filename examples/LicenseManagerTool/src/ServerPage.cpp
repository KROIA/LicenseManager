#include "ServerPage.h"

#include "OnlineAdmin.h"
#include "OnlineDialogs.h"
#include "PageUtil.h"
#include "ConnectionTest.h"
#include "ProjectOps.h"
#include "Session.h"

#include <QDesktopServices>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QStyle>
#include <QThread>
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
	form->addRow("Scripts folder", m_folder);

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
	QHBoxLayout* row1 = new QHBoxLayout;
	for (QPushButton* b : {m_refreshBtn, m_loginBtn, m_testBtn, m_dashBtn, m_cancelBtn})
		row1->addWidget(b);
	row1->addStretch(1);
	QHBoxLayout* row2 = new QHBoxLayout;
	for (QPushButton* b : {m_setupBtn, m_settingsBtn, m_deleteBtn})
		row2->addWidget(b);
	row2->addStretch(1);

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
	connect(m_online, &OnlineAdmin::progress, this, [this](const QString& line) { m_log->appendPlainText(line); });
	connect(m_online, &OnlineAdmin::statusChanged, this, &ServerPage::refresh);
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
	m_settings->setText(d ? QString("%1 days / %2 releases per 30 days").arg(d->leaseDays).arg(d->maxReleasesPer30Days) : QString());
	m_folder->setText(m_online->scriptsRoot().isEmpty() ? QString("not confirmed yet (asked at the first use)") : m_online->scriptsRoot());
	const bool busy = m_online->busy() || m_online->statusRunning();
	for (QPushButton* b : {m_refreshBtn, m_loginBtn, m_testBtn, m_setupBtn, m_settingsBtn, m_deleteBtn})
		b->setEnabled(online && !busy);
	if (m_testRunning)
		m_testBtn->setEnabled(false);
	m_dashBtn->setEnabled(online);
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
	m_online->runServer(this, OnlineAdmin::ServerAction::login, 0, -1, [self](const ScriptResult& r) {
		if (!self)
			return;
		if (r.error == ServerError::canceled)
		{
			self->setResult("Login canceled.", false);
			return;
		}
		if (!r.ok())
		{
			self->afterFailure("Login failed", r.message.isEmpty() ? serverErrorName(r.error) : r.message);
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
	int lease = doc.leaseDays, releases = doc.maxReleasesPer30Days;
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
		ServerSettingsDialog dlg(name, lease, releases, this);
		if (dlg.exec() != QDialog::Accepted)
			return;
		lease = dlg.leaseDays();
		releases = dlg.maxReleases();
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
						QString::number(releases) + " seat releases per 30 days (the values of this project).",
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
	m_online->runServer(this, OnlineAdmin::ServerAction::setup, lease, releases, [self, lease, releases, name, neverDeployed](const ScriptResult& r) {
		if (!self)
			return;
		if (!r.ok())
		{
			self->afterFailure("Deployment failed", (r.message.isEmpty() ? serverErrorName(r.error) : r.message) +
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
		doc.serverDeployedAt = currentIsoUtc();
		self->m_session->markChanged();
		self->setResult(url.startsWith("https://") ? "Deployed. The server URL was stored in the project." : "Deployed, but the script returned no URL: the URL of the project is unchanged.", false);
		self->m_online->checkStatus(self, false);
	});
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
	m_online->runServer(this, OnlineAdmin::ServerAction::remove, 0, -1, [self](const ScriptResult& r) {
		if (!self)
			return;
		if (!r.ok())
		{
			self->afterFailure("Delete failed", (r.message.isEmpty() ? serverErrorName(r.error) : r.message) + "\n\nRefresh the status to see what is left.");
			return;
		}
		ProjectDocument& doc = self->m_session->document();
		doc.serverUrl.clear();   // the address is gone with the Worker; the licenses stay as local records
		doc.serverDeployedAt.clear();
		self->m_session->markChanged();
		self->m_online->forgetServer();   // every online record is local only now
		self->setResult("Deleted. Local license records stay and show as \"local only\"; the keys stay in the project.", false);
		self->m_online->checkStatus(self, false);
	});
}

void ServerPage::connectionTest()
{
	if (!m_session->isOpen())
		return;
	const ProjectDocument& doc = m_session->document();
	if (doc.serverUrl.isEmpty())
	{
		QMessageBox::information(this, "Connection test", "The project has no server URL yet. Deploy the server first.");
		return;
	}
	if (m_testRunning)
		return;
	// The WinHTTP client blocks: it runs in its own thread, which owns nothing of the page and ends on its own. The answer
	// is shown only when the page and the project are still the same.
	const QString url = doc.serverUrl, pub = doc.serverKey.publicPem;
	auto result = std::make_shared<ConnectionResult>();
	const int epoch = m_epoch;
	setResult("Testing...", false);
	QThread* t = QThread::create([result, url, pub]() { *result = runConnectionTest(url, pub); });
	connect(t, &QThread::finished, t, &QObject::deleteLater);
	m_testRunning = true;
	QPointer<ServerPage> self(this);
	connect(t, &QThread::finished, this, [self, result, epoch]() {
		if (!self)
			return;
		self->m_testRunning = false;
		if (epoch == self->m_epoch)
			self->setResult(result->text, !result->ok);
		self->refresh();
	});
	t->start();
	refresh();
}

void ServerPage::openDashboard()
{
	const QString name = m_online->instance();
	QUrl url("https://dash.cloudflare.com/");
	if (!name.isEmpty())
		url = QUrl("https://dash.cloudflare.com/?to=/:account/workers/services/view/" + name + "/production");
	QDesktopServices::openUrl(url);
}

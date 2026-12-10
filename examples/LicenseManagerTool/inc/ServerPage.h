#pragma once
// Server page (spec 9.3, 10): login state, set up / deploy again, settings, delete, connection test, log.

#include <QFrame>
#include <memory>

class OnlineAdmin;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class Session;

class ServerPage : public QFrame
{
	Q_OBJECT
public:
	ServerPage(Session* session, OnlineAdmin* online, QWidget* parent = nullptr);
	~ServerPage() override;
	// Screenshot mode: sample log lines and the last result text; nothing is sent.
	void showSample(const QStringList& logLines, const QString& result, bool error);

private:
	void refresh();
	void setResult(const QString& text, bool error);
	void startLog(const QString& heading);
	void login();
	void deploy(bool changeSettings);
	void deleteServer();
	void backupServer();
	void restoreServer();
	void runRestore(const QString& instance, const QString& dumpFile, const QString& backupFile, std::shared_ptr<class QTemporaryDir> tmp, const QString& safetyFile = QString());
	void chooseScriptsFolder();
	void connectionTest();
	void openDashboard();
	bool jobBlocked();
	void afterFailure(const QString& title, const QString& message, bool subdomainHint = false);

	Session* m_session;
	OnlineAdmin* m_online;
	QLabel *m_login, *m_instance, *m_config, *m_database, *m_deployment, *m_url, *m_deployed, *m_settings, *m_folder, *m_result, *m_modeNote, *m_lastBackup;
	QPushButton *m_cancelBtn, *m_refreshBtn, *m_loginBtn, *m_setupBtn, *m_settingsBtn, *m_deleteBtn, *m_testBtn, *m_dashBtn, *m_folderBtn, *m_backupBtn, *m_restoreBtn;
	QPlainTextEdit* m_log;
	int m_epoch = 0;
};

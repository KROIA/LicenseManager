#pragma once
// The tool's link to the server scripts (spec 9): embedded scripts (or an advanced override folder), tools install, login status, the last
// snapshot and one running license job at a time. No page logic; pages ask it to run calls.

#include "OnlineOps.h"
#include "RequestLog.h"
#include "ServerAdmin.h"

#include <QJsonObject>
#include <QObject>
#include <functional>
#include <memory>

class Session;
struct Preferences;
class QLockFile;
class QTemporaryDir;
class QWidget;

class OnlineAdmin : public QObject
{
	Q_OBJECT
public:
	using Done = std::function<void(const LicenseTool::ScriptResult&)>;

	OnlineAdmin(Session* session, Preferences* prefs, QObject* parent = nullptr);
	~OnlineAdmin() override;

	// scripts/license.mjs, scripts/setup.mjs, scripts/backup.mjs and package.json exist in the folder.
	static bool validScriptsFolder(const QString& dir);

	// Screenshot mode: no server call is ever made; the given view is shown.
	void setCanned(const LicenseTool::ServerSnapshot& snapshot, const QString& statusText);

	bool busy() const { return m_busy; }
	bool hasSnapshot() const { return m_hasSnapshot; }
	const LicenseTool::ServerSnapshot& snapshot() const { return m_snapshot; }
	// "Cloudflare: ..." for the top bar and a tooltip.
	QString statusText() const { return m_statusText; }
	QString statusDetail() const { return m_statusDetail; }
	bool loggedIn() const { return m_loggedIn; }
	QString lastLog() const { return m_log; }
	QString instance() const;
	// The advanced override folder ("" = the embedded scripts) and the folder that runs the jobs.
	QString scriptsRoot() const;
	QString builtInFolder() const { return m_admin.serverDir(); }   // where the embedded scripts are extracted
	// The user text of a failed result: the tool's own wording for "not set up" and "not logged in", plus the
	// script's own message as "Details:" when it differs.
	QString friendlyMessage(const LicenseTool::ScriptResult& r) const;
	// Sets (confirmed by the caller) or clears the override and saves it.
	void setScriptsOverride(const QString& dir);

	// A new or closed project: forgets snapshot and status; for an online project with the tools installed
	// the login status is read.
	void projectChanged();
	// True when node and the Cloudflare tools are there. Otherwise a message is shown, or the installation of the tools is
	// offered (once; the yes is remembered) and started: the caller does nothing, the status is read when it is done.
	bool ensureReady(QWidget* parent);
	// Reads the login status (interactive: may offer the tools installation first).
	void checkStatus(QWidget* parent, bool interactive);
	// Reads a snapshot. False when nothing was started.
	bool refresh(QWidget* parent);
	// Login, deployment and deletion of the server instance (spec 9.3, 10). Same rules as run(): one job at a time, the
	// result is dropped when the project changed meanwhile. Set up and delete cannot be canceled. The keys of a set up come
	// from the open project; without them nothing starts (a message is shown). Progress lines arrive through progress().
	enum class ServerAction { login, setup, remove };
	bool runServer(QWidget* parent, ServerAction action, int leaseDays, int maxReleases, int logMaxRows, Done done);
	// Server backup (spec: moving the server): export writes the plain SQL dump of `instance` to `file`, import reads it into
	// `instance` (refused with ServerError::notEmpty when the target has data and replace is false). The caller owns and deletes
	// the plain file. Same rules as runServer(); an import cannot be canceled.
	bool runBackup(QWidget* parent, bool restore, const QString& instance, const QString& file, bool replace, Done done);
	// Restore that replaces the data of `instance`: first exports the instance, encrypts it with the project key into safetyFile
	// (the plain dump lives in tmp only), and only then imports dumpFile with --replace. When the safety backup fails nothing is
	// replaced and done() gets the failure. tmp must outlive the call (the caller's temp folder).
	bool runSafeReplace(QWidget* parent, const QString& instance, const QString& dumpFile, const QString& safetyFile, std::shared_ptr<QTemporaryDir> tmp, Done done);
	// Takes a result of runStatus / runLogin as the current login state (chip and status panel).
	void acceptStatus(const LicenseTool::ScriptResult& r);
	// The last successful status document ({} when none).
	QJsonObject statusDoc() const { return m_statusDoc; }
	bool statusKnown() const { return !m_statusDoc.isEmpty(); }
	bool statusRunning() const { return m_statusRunning; }
	// A login or a status read runs and can be stopped (set up and delete cannot).
	bool cancelable() const { return (m_busy && !m_nonCancelable) || m_statusRunning; }
	void cancelCurrent();
	// After the server was deleted: the view is an empty server and every online record is local only.
	void forgetServer();
	// Screenshot mode: a status document for the panel.
	void setCannedStatus(const QJsonObject& doc) { m_statusDoc = doc; }
	// The connection test (spec 10): the one implementation of the Server page, the overview and the diagnostics. One
	// request in a thread of its own; the result belongs to the project that was open when it started.
	struct ConnectionRecord
	{
		bool done = false, ok = false;
		QString text;   // what the test found
		QString at;     // UTC time of the answer
	};
	bool startConnectionTest(QWidget* parent);
	bool connectionTestRunning() const { return m_testRunning; }
	ConnectionRecord lastConnectionTest() const { return m_lastTest; }
	void setCannedConnection(const ConnectionRecord& r) { m_lastTest = r; }
	// The request log (LM-62): the offline copy of the project, read when the project opens, and the download that follows
	// (log-fetch, save, then log-clear; quiet on any failure). logStatus() is one line for the Request log page.
	const LicenseTool::RequestLog& requestLog() const { return m_reqLog; }
	QString logStatus() const { return m_logStatus; }
	qint64 logLost() const { return m_logLost; }
	bool logSyncRunning() const { return m_logSyncing; }
	// Downloads the log again (the Refresh button of the Log analysis page). False when no download started.
	bool downloadLogAgain();
	// Screenshot mode: the page shows these rows.
	void setCannedLog(const QList<LicenseTool::LogRow>& rows);
	// Runs a call; done() gets every result, also failures. False when nothing was started (busy, refused, not ready).
	bool run(QWidget* parent, const LicenseTool::OnlineCall& call, Done done);

signals:
	void busyChanged();
	void statusChanged();
	void snapshotChanged();
	void logChanged();
	void notice(const QString& text, bool error);
	void connectionTestChanged();
	void progress(const QString& line);   // stderr of the running login / set up / delete / install job
	void requestLogChanged();
	void openServerPageRequested();       // a message offered to go to the Server page

private:
	QString friendlyText(const LicenseTool::ScriptResult& r) const;
	void setBusy(bool busy);
	void applyPrefs();
	void offerInstall(QWidget* parent);
	void lateAdd(const LicenseTool::ScriptResult& r);
	void startLogSync();
	void fetchLog(quint64 gen);
	void stopLogSync(const QString& status);
	void track(quint64 job, std::function<void(const LicenseTool::ScriptResult&)> late, Done done);

	Session* m_session;
	Preferences* m_prefs;
	LicenseTool::ServerAdmin m_admin;
	LicenseTool::ServerSnapshot m_snapshot;
	// Results of jobs started in an earlier project (generation) are dropped, never applied to the open one.
	quint64 m_generation = 0, m_jobId = 0, m_statusJob = 0;
	bool m_nonCancelable = false;   // an `add` runs: it cannot be stopped and its answer holds the license id
	bool m_hasSnapshot = false, m_busy = false, m_canned = false, m_loggedIn = false, m_statusRunning = false;
	QString m_statusText, m_statusDetail, m_log;
	QJsonObject m_statusDoc;
	ConnectionRecord m_lastTest;
	bool m_testRunning = false;
	LicenseTool::RequestLog m_reqLog;
	QString m_logStatus;
	qint64 m_logLost = 0;
	bool m_logSyncing = false, m_logSaved = false;
	std::unique_ptr<QLockFile> m_logLock;   // held while this window downloads the log
};

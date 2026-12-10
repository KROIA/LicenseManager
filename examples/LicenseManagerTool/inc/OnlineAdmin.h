#pragma once
// The tool's link to the server scripts (spec 9): confirmed scripts folder, login status, the last
// snapshot and one running license job at a time. No page logic; pages ask it to run calls.

#include "OnlineOps.h"
#include "ServerAdmin.h"

#include <QObject>
#include <functional>

class Session;
struct Preferences;
class QWidget;

class OnlineAdmin : public QObject
{
	Q_OBJECT
public:
	using Done = std::function<void(const LicenseTool::ScriptResult&)>;

	OnlineAdmin(Session* session, Preferences* prefs, QObject* parent = nullptr);
	~OnlineAdmin() override;

	// scripts/license.mjs, scripts/setup.mjs and package.json exist in the folder.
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
	QString scriptsRoot() const { return m_admin.scriptsRoot(); }

	// A new or closed project: forgets snapshot and status; for an online project with a confirmed
	// folder the login status is read.
	void projectChanged();
	// Asks the user to confirm the scripts folder when none is confirmed. False: not confirmed (canceled) or node is missing.
	bool ensureReady(QWidget* parent);
	// Reads the login status (asks for the folder first when interactive).
	void checkStatus(QWidget* parent, bool interactive);
	// Reads a snapshot. False when nothing was started.
	bool refresh(QWidget* parent);
	// Runs a call; done() gets every result, also failures. False when nothing was started (busy, refused, not ready).
	bool run(QWidget* parent, const LicenseTool::OnlineCall& call, Done done);

signals:
	void busyChanged();
	void statusChanged();
	void snapshotChanged();
	void logChanged();
	void notice(const QString& text, bool error);

private:
	void setBusy(bool busy);
	void lateAdd(const LicenseTool::ScriptResult& r);

	Session* m_session;
	Preferences* m_prefs;
	LicenseTool::ServerAdmin m_admin;
	LicenseTool::ServerSnapshot m_snapshot;
	// Results of jobs started in an earlier project (generation) are dropped, never applied to the open one.
	quint64 m_generation = 0, m_jobId = 0, m_statusJob = 0;
	bool m_nonCancelable = false;   // an `add` runs: it cannot be stopped and its answer holds the license id
	bool m_hasSnapshot = false, m_busy = false, m_canned = false, m_loggedIn = false, m_statusRunning = false;
	QString m_statusText, m_statusDetail, m_log;
};

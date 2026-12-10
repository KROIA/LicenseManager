#pragma once
// Server administration through the Node scripts of server/cloudflare (spec 4, 9.1, 9.3, 15).
// Runs `node <root>/scripts/license.mjs <command> --instance NAME --json ...` and
// `node <root>/scripts/setup.mjs --status --json [--name NAME]` with QProcess: a program and an
// argument list, never a shell. Exactly one JSON document is read from stdout; stderr is only
// captured (bounded) for a log. Stdout is never logged or shown (the result of `add` carries the
// license id). The tool passes licenses by --hash and refuses --id. Qt Core only.

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QStringList>

class QProcess;
class QTimer;

namespace LicenseTool
{
	enum class ServerError
	{
		none,
		notFound,         // script: not_found
		badArgument,      // script: bad_argument, or refused by the tool before starting
		notLoggedIn,
		unknownInstance,
		wranglerFailed,   // script: wrangler_failed (also unknown codes)
		nodeMissing,
		scriptsMissing,
		scriptsNotConfirmed,   // a scripts folder was found automatically but is not confirmed (setScriptsRoot)
		startFailed,      // the process did not start or crashed
		timeout,
		canceled,
		badOutput,        // stdout is not exactly one JSON document of the contract
		outputTooLarge
	};
	QString serverErrorName(ServerError e);

	struct ScriptResult
	{
		ServerError error = ServerError::none;
		QString message;         // bounded text, safe to show
		QJsonObject doc;         // the whole success document; for `add` it holds the license id: never log it
		QString failedId;        // failure document of `add` that carries id and hash (the license may exist)
		QString failedHash;
		QString log;             // stderr, the last 64 KiB
		QString startedAt;       // UTC "yyyy-MM-ddTHH:mm:ss" when the job was started (use as the read time of a snapshot)
		bool mayExist = false;   // `add` ended without a usable answer after the process started: the license may exist on the server
		bool ok() const { return error == ServerError::none; }
	};

	class ServerAdmin : public QObject
	{
		Q_OBJECT
	public:
		static const int kMaxMessage = 2000;
		static const int kMaxLog = 64 * 1024;
		static const int kMaxOutput = 32 * 1024 * 1024;

		explicit ServerAdmin(QObject* parent = nullptr);
		~ServerAdmin() override;

		// The folder `server/cloudflare`. Setting it is the confirmation: without it nothing is run (an
		// automatically found folder, autoScriptsRoot(), has to be confirmed by the user first).
		void setScriptsRoot(const QString& dir) { m_scriptsRoot = dir; }
		QString scriptsRoot() const { return m_scriptsRoot; }
		// "" = node from PATH.
		void setNodePath(const QString& path) { m_nodePath = path; }
		void setTimeoutMs(int ms) { m_timeoutMs = ms; }   // per call, default 300000 (the script's worst case is about 240 s)

		// Folder `server/cloudflare`, searched from startDir upwards (at most 4 levels) and accepted only where
		// scripts/license.mjs and package.json exist; "" if none. No search of the current directory.
		static QString findScriptsRoot(const QString& startDir);
		// findScriptsRoot(application folder): a candidate for the UI to show and ask the user to confirm.
		QString autoScriptsRoot() const;
		// Estimated length of the command line of the given arguments (quotes count twice).
		static int commandLineLength(const QStringList& args);
		// "" and a message when not found.
		QString resolveNode(QString* error = nullptr) const;
		QString resolveScriptsRoot(QString* error = nullptr) const;

		// Command of license.mjs (add, list, snapshot, activations, revoke, unrevoke, seats, validity, data,
		// free, delete) and its options without --instance/--json (those are added). Options must not
		// contain --id. Returns a job id; finished() follows (never before this function returns).
		// An `add` cannot be canceled and is not killed when the object is destroyed (its answer carries the new license id).
		quint64 runLicense(const QString& command, const QString& instance, const QStringList& options);
		// setup.mjs --status --json [--name NAME]
		quint64 runStatus(const QString& instance = QString());
		// Kills the process; finished() then reports canceled (unless it had already answered). Returns false for an
		// unknown job and for `add`.
		bool cancel(quint64 job);
		void cancelAll();

		// Same calls, waiting in a local event loop (tests, scripts).
		ScriptResult runLicenseSync(const QString& command, const QString& instance, const QStringList& options);
		ScriptResult runStatusSync(const QString& instance = QString());

		// Pure: one JSON document (an object with a bool "ok") of the contract -> result. exitCode is the
		// process exit code; success needs 0, failure documents need non-zero. killed: the process was killed or
		// crashed, so the exit code says nothing and a complete document is taken as it is.
		static ScriptResult parseOutput(const QByteArray& stdoutBytes, int exitCode, bool killed = false);

	signals:
		void finished(quint64 job, const LicenseTool::ScriptResult& result);

	private:
		struct Job
		{
			QProcess* proc = nullptr;
			QTimer* timer = nullptr;
			QByteArray out, err;
			bool canceled = false, timedOut = false, tooLarge = false;
			bool isAdd = false;
			QString startedAt;
			void* jobHandle = nullptr;   // Windows job object that kills the child's tree (not used for `add`)
		};
		quint64 start(const QString& script, const QStringList& args, bool isAdd = false);
		static void killJob(Job* j);
		static void freeJob(Job* j);
		quint64 failEarly(ServerError e, const QString& message);
		void complete(quint64 id);
		ScriptResult waitFor(quint64 job);

		QString m_scriptsRoot, m_nodePath;
		int m_timeoutMs = 300000;
		quint64 m_next = 1;
		QHash<quint64, Job*> m_jobs;
	};
}

Q_DECLARE_METATYPE(LicenseTool::ScriptResult)

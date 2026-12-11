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
		notEmpty,         // script backup.mjs import: the target database holds data and --replace was not given
		schemaMismatch,   // script backup.mjs: the backup does not match this server version's tables
		wranglerFailed,   // script: wrangler_failed (also unknown codes)
		nodeMissing,
		scriptsMissing,
		toolsMissing,     // <root>/node_modules/wrangler is not installed or outdated: runInstall() fetches it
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

		// Optional override (a developer's own `server/cloudflare`); the caller has confirmed it. "" = the scripts embedded
		// in the exe, extracted to serverDir() and verified before every job.
		void setScriptsRoot(const QString& dir) { m_scriptsRoot = dir; }
		QString scriptsRoot() const { return m_scriptsRoot; }
		// Where the embedded scripts are extracted (default defaultServerDir()). The folder is stable (no version in the
		// path): the scripts keep their state inside it (instances/, .wrangler/, node_modules/), only the embedded files
		// are replaced when they differ.
		void setServerDir(const QString& dir) { m_serverDir = dir; }
		QString serverDir() const { return m_serverDir; }
		static QString defaultServerDir();   // GenericDataLocation (%LOCALAPPDATA%)/LicenseManagerTool/server
		// Copies every file of `source` (":/server" or a folder) into `dest`; a file that is missing or differs in size
		// or SHA-256 is rewritten, other files in dest are left alone. False + error when a file cannot be written.
		static bool extractServer(const QString& dest, QString* error, const QString& source = ":/server");
		// The folder that runs the jobs: the override or serverDir() after extraction. "" and a message on failure.
		QString effectiveRoot(QString* error = nullptr) const;
		// wrangler.js exists in <root>/node_modules AND node_modules/.lm-lock.sha256 holds the SHA-256 of package-lock.json
		// (the marker is written after a successful runInstall(); a changed lock file means "reinstall").
		bool toolsInstalled() const;
		// `node wrangler.js --version` succeeds in <root>: the check after runInstall() before the ready marker is written.
		bool wranglerRuns(const QString& root, QString* output = nullptr) const;
		static bool toolsReady(const QString& root);
		// "" = automatic: the configured path, <application folder>/node/node.exe, node on the PATH.
		void setNodePath(const QString& path) { m_nodePath = path; }
		void setAppDir(const QString& dir) { m_appDir = dir; }   // tests only: where <dir>/node/node.exe is looked up (default: the exe folder)
		void setTimeoutMs(int ms) { m_timeoutMs = ms; }   // per call, default 300000 (the script's worst case is about 240 s)
		// Set up and delete: the scripts have their own timeouts, so this is only a safety net (default 45 minutes). When it
		// fires the whole process tree (node and wrangler) is killed. Log in has its own limit of 15 minutes.
		void setLongTimeoutMs(int ms) { m_longTimeoutMs = ms; }

		// Folder `server/cloudflare`, searched from startDir upwards (at most 4 levels) and accepted only where
		// scripts/license.mjs and package.json exist; "" if none. No search of the current directory.
		static QString findScriptsRoot(const QString& startDir);
		// Estimated length of the command line of the given arguments (quotes count twice).
		static int commandLineLength(const QStringList& args);
		// npm.cmd next to the node found by resolveNode(); "" and a message when not found.
		QString resolveNpm(QString* error = nullptr) const;
		static QStringList installArguments() { return { "ci", "--omit=dev", "--no-audit", "--no-fund" }; }
		// "" and a message when not found.
		QString resolveNode(QString* error = nullptr) const;
		QString resolveScriptsRoot(QString* error = nullptr) const;

		// Command of license.mjs (add, list, snapshot, activations, revoke, unrevoke, seats, validity, data,
		// free, delete, allow, log-fetch, log-clear) and its options without --instance/--json (those are added). Options must not
		// contain --id. Returns a job id; finished() follows (never before this function returns).
		// An `add` cannot be canceled and is not killed when the object is destroyed (its answer carries the new license id).
		quint64 runLicense(const QString& command, const QString& instance, const QStringList& options);
		// setup.mjs --status --json [--name NAME]
		quint64 runStatus(const QString& instance = QString());
		// setup.mjs --login --json [--name NAME]: the Cloudflare login (a browser window opens), then the status document.
		quint64 runLogin(const QString& instance = QString());
		// setup.mjs --name N --yes --no-test-license --keys-env --json [--lease-days D] [--max-releases M]
		// [--log-max-rows R] (LM-62). leaseDays <= 0 / maxReleases < 0 / logMaxRows < 0 keep the configured value. The keys go only into the child's environment
		// (LM_SIGNING_KEY_PEM, LM_APP_KEY_HEX), never into the arguments, the log, the result or progress(); a key
		// that is not well formed is refused before anything starts. Cannot be canceled once started (like add) and
		// is not killed when the object is destroyed before a bounded wait. Result: { name, url, databaseId }.
		quint64 runSetup(const QString& instance, int leaseDays, int maxReleases, const QString& signingKeyPem, const QString& appKeyHex, int logMaxRows = -1);
		// setup.mjs --delete --name N --yes --json. Not cancelable. Result: { name, worker, database }.
		quint64 runDelete(const QString& instance);
		// backup.mjs export --instance N --out FILE --json: the plain SQL dump of the license database is written to `file`
		// (the caller owns it and deletes it). Read only. Result: { instance, rows: { licenses, activations, releases } }.
		quint64 runBackupExport(const QString& instance, const QString& file);
		// backup.mjs import --instance N --in FILE [--replace] --json. Without replace the script refuses a target that holds
		// data (ServerError::notEmpty, rows in the document: failure documents only carry `message`, so it names the counts).
		// Not cancelable. Result: { instance, replaced, rows }.
		quint64 runBackupImport(const QString& instance, const QString& file, bool replace);
		// `npm ci --no-audit --no-fund` in the root (installs the packages of package-lock.json, wrangler among them). The
		// output goes to progress(); result: { ok } or an error. Cancelable, 30 minutes at most.
		quint64 runInstall();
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
		// One line of the script's stderr as it arrives (for a log pane): control characters and colour codes removed,
		// at most 500 characters, key material removed. Never stdout.
		void progress(quint64 job, const QString& line);

	private:
		struct Job
		{
			QProcess* proc = nullptr;
			QTimer* timer = nullptr;
			QByteArray out, err;
			bool canceled = false, timedOut = false, tooLarge = false;
			bool isAdd = false;
			bool nonCancelable = false;   // add, set up, delete: no cancel, no job object, bounded wait in the destructor
			bool treeKill = false;        // kill node and its children (taskkill /T) instead of node alone
			bool rawOutput = false;       // not a script: success is exit code 0, the document is not parsed
			bool dropping = false;        // the rest of a stderr line that was too long is skipped up to the next line break
			QHash<QString, QString> secretEnv;   // owned copies of the secrets of this job, wiped when it ends
			QByteArray errPending;        // stderr after the last line break
			QStringList redact;           // secret strings that never appear in progress or the log
			QString startedAt;
			QString installRoot;          // runInstall(): the folder whose node_modules gets the lock marker
			void* jobHandle = nullptr;   // Windows job object that kills the child's tree (not used for `add`)
		};
		struct StartOptions
		{
			bool isAdd = false;
			bool nonCancelable = false;
			bool noJobObject = false;           // login: the browser it opens must not die with the job
			bool treeKill = false;
			int timeoutMs = 0;                  // 0 = m_timeoutMs
			QString installRoot;                // runInstall(): writes the lock marker there on success
			QString program;                    // not empty: run this program (npm) instead of node <script>; output is not parsed
			QHash<QString, QString> env;        // secrets for this child only
		};
		quint64 start(const QString& script, const QStringList& args, const StartOptions& options = StartOptions());
		QString cleanLine(QString line, const QStringList& redact) const;
		static void wipeSecrets(Job* j);
		static void killJob(Job* j);
		static void freeJob(Job* j);
		quint64 failEarly(ServerError e, const QString& message);
		void complete(quint64 id);
		ScriptResult waitFor(quint64 job);

		QString m_scriptsRoot, m_nodePath, m_appDir, m_serverDir = defaultServerDir();
		int m_timeoutMs = 300000, m_longTimeoutMs = 900000;
		quint64 m_next = 1;
		QHash<quint64, Job*> m_jobs;
	};
}

Q_DECLARE_METATYPE(LicenseTool::ScriptResult)

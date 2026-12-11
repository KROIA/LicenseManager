#include "ServerAdmin.h"

#include "ProjectModel.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QEventLoop>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTimer>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace LicenseTool
{
	namespace
	{
		const char* kLicenseScript = "license.mjs";
		const char* kSetupScript = "setup.mjs";
		const char* kBackupScript = "backup.mjs";

		QString sanitize(const QString& text)
		{
			QString t = text;
			for (QChar& c : t)
				if (c.unicode() < 0x20 || c.unicode() == 0x7f)
					c = ' ';
			if (t.size() > ServerAdmin::kMaxMessage)
				t = t.left(ServerAdmin::kMaxMessage - 3) + "...";
			return t;
		}

		bool isHex64(const QString& s)
		{
			static const QRegularExpression re(QRegularExpression::anchoredPattern("[0-9a-f]{64}"));
			return re.match(s).hasMatch();
		}

		bool validInstance(const QString& name)
		{
			static const QRegularExpression re(QRegularExpression::anchoredPattern("[a-z0-9][a-z0-9-]{0,53}"));
			return re.match(name).hasMatch();
		}

		bool commandAllowed(const QString& c)
		{
			static const QStringList all = { "add", "list", "snapshot", "activations", "revoke", "unrevoke",
											 "seats", "validity", "data", "free", "delete", "allow", "log-fetch", "log-clear" };
			return all.contains(c);
		}

		// Options the tool sets itself or must never pass (a license id would appear in the process arguments).
		bool optionRefused(const QString& o)
		{
			static const QStringList names = { "--id", "--instance", "--json", "--db", "--remote", "--persist-to", "--dry-run" };
			for (const QString& n : names)
				if (o == n || o.startsWith(n + "="))
					return true;
			return false;
		}

		// Cuts a log at the first line break after the cut so that no half line (and no half key) remains.
		void trimLog(QByteArray& log)
		{
			if (log.size() <= ServerAdmin::kMaxLog)
				return;
			log = log.right(ServerAdmin::kMaxLog);
			const int nl = log.indexOf('\n');
			if (nl >= 0)
				log.remove(0, nl + 1);
		}

		QString redactText(QString t, const QStringList& redact)
		{
			for (const QString& s : redact)
				if (!s.isEmpty())
					t.replace(s, "[removed]");
			return t;
		}

		QJsonValue redactJson(const QJsonValue& v, const QStringList& redact)
		{
			if (v.isString())
				return redactText(v.toString(), redact);
			if (v.isArray())
			{
				QJsonArray out;
				for (const QJsonValue& x : v.toArray())
					out.append(redactJson(x, redact));
				return out;
			}
			if (v.isObject())
			{
				QJsonObject out;
				const QJsonObject o = v.toObject();
				for (auto it = o.begin(); it != o.end(); ++it)
					out.insert(it.key(), it.key() == "url" ? it.value() : redactJson(it.value(), redact));   // the URL is shown to the user and stored
				return out;
			}
			return v;
		}

		QString nowUtc()
		{
			return QDateTime::currentDateTimeUtc().toString("yyyy-MM-ddTHH:mm:ss");
		}

		const int kMaxCommandLine = 32000;   // CreateProcess allows 32767 characters

		// An add that ended without a usable answer after the process had started
		const char* kMayExistHint = " The license may exist on the server: refresh the online view and look for a server-only row.";

#ifdef Q_OS_WIN
		void* makeKillJob(qint64 pid)
		{
			HANDLE job = CreateJobObjectW(nullptr, nullptr);
			if (!job)
				return nullptr;
			JOBOBJECT_EXTENDED_LIMIT_INFORMATION info;
			ZeroMemory(&info, sizeof(info));
			info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
			HANDLE h = pid ? OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE, DWORD(pid)) : nullptr;
			if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, &info, sizeof(info)) || !h || !AssignProcessToJobObject(job, h))
			{
				if (h)
					CloseHandle(h);
				CloseHandle(job);
				return nullptr;   // best effort: then only the node process is killed
			}
			CloseHandle(h);
			return job;
		}
#endif

		ServerError mapCode(const QString& code)
		{
			if (code == "not_found") return ServerError::notFound;
			if (code == "bad_argument") return ServerError::badArgument;
			if (code == "not_logged_in") return ServerError::notLoggedIn;
			if (code == "unknown_instance") return ServerError::unknownInstance;
			if (code == "not_empty") return ServerError::notEmpty;
			if (code == "schema_mismatch") return ServerError::schemaMismatch;
			return ServerError::wranglerFailed;
		}
	}

	QString serverErrorName(ServerError e)
	{
		switch (e)
		{
			case ServerError::none: return "none";
			case ServerError::notFound: return "not_found";
			case ServerError::badArgument: return "bad_argument";
			case ServerError::notLoggedIn: return "not_logged_in";
			case ServerError::unknownInstance: return "unknown_instance";
			case ServerError::notEmpty: return "not_empty";
			case ServerError::schemaMismatch: return "schema_mismatch";
			case ServerError::wranglerFailed: return "wrangler_failed";
			case ServerError::nodeMissing: return "node_missing";
			case ServerError::scriptsMissing: return "scripts_missing";
			case ServerError::toolsMissing: return "tools_missing";
			case ServerError::startFailed: return "start_failed";
			case ServerError::timeout: return "timeout";
			case ServerError::canceled: return "canceled";
			case ServerError::badOutput: return "bad_output";
			case ServerError::outputTooLarge: return "output_too_large";
		}
		return "unknown";
	}

	ServerAdmin::ServerAdmin(QObject* parent)
		: QObject(parent)
	{
		qRegisterMetaType<LicenseTool::ScriptResult>("LicenseTool::ScriptResult");
	}

	ServerAdmin::~ServerAdmin()
	{
		for (quint64 id : m_jobs.keys())
		{
			Job* j = m_jobs.value(id);
			if (j->nonCancelable)
			{
				// its answer carries the new license id or the result of a deployment: wait (bounded) and still deliver it
				if (!j->proc->waitForFinished(30000))
				{
					killJob(j);
					j->proc->waitForFinished(2000);
				}
				if (m_jobs.contains(id))   // finished() may have completed it already
					complete(id);
				continue;
			}
			j->proc->disconnect();
			killJob(j);
			j->proc->waitForFinished(2000);
			freeJob(j);
			wipeSecrets(j);
			delete j->proc;
			delete j->timer;
			delete j;
		}
		m_jobs.clear();
	}

	void ServerAdmin::killJob(Job* j)
	{
#ifdef Q_OS_WIN
		if (j->jobHandle)
			TerminateJobObject(static_cast<HANDLE>(j->jobHandle), 1);
		else if (j->treeKill && j->proc->processId() != 0)
		{
			// Absolute path: a bare name would be searched in the application and current folder first.
			const QString taskkill = QProcessEnvironment::systemEnvironment().value("SystemRoot", "C:\\Windows") + "\\System32\\taskkill.exe";
			if (QFileInfo(taskkill).isFile())   // else only node is killed below
				QProcess::startDetached(taskkill, { "/T", "/F", "/PID", QString::number(j->proc->processId()) });   // node and wrangler, not a browser it opened earlier
		}
#endif
		j->proc->kill();
	}

	void ServerAdmin::wipeSecrets(Job* j)
	{
		for (QString& s : j->redact)
			wipeString(s);
		j->redact.clear();
		for (auto it = j->secretEnv.begin(); it != j->secretEnv.end(); ++it)
			wipeString(it.value());
		j->secretEnv.clear();
	}

	void ServerAdmin::freeJob(Job* j)
	{
#ifdef Q_OS_WIN
		if (j->jobHandle)
			CloseHandle(static_cast<HANDLE>(j->jobHandle));
#endif
		j->jobHandle = nullptr;
	}

	QString ServerAdmin::findScriptsRoot(const QString& startDir)
	{
		if (startDir.isEmpty())
			return QString();
		QDir dir(startDir);
		for (int i = 0; i <= 4; ++i)
		{
			const QString root = dir.filePath("server/cloudflare");
			if (QFileInfo::exists(root + "/scripts/license.mjs") && QFileInfo::exists(root + "/package.json"))
				return QDir::cleanPath(root);
			if (!dir.cdUp())
				break;
		}
		return QString();
	}

	int ServerAdmin::commandLineLength(const QStringList& args)
	{
		int n = 0;
		for (const QString& a : args)
			n += a.size() + a.count('"') + 3;   // separator, surrounding quotes, one escape per quote
		return n;
	}

	QString ServerAdmin::resolveNode(QString* error) const
	{
		QString node;
		if (!m_nodePath.isEmpty())
			node = QFileInfo(m_nodePath).isFile() ? m_nodePath : QString();
		else
		{
			const QString bundled = (m_appDir.isEmpty() ? QCoreApplication::applicationDirPath() : m_appDir) + "/node/node.exe";   // installer layout
			node = QFileInfo(bundled).isFile() ? bundled : QStandardPaths::findExecutable("node");
		}
#ifdef Q_OS_WIN
		if (!node.endsWith(".exe", Qt::CaseInsensitive))   // no node.cmd / node.bat shims (they would run through cmd.exe)
			node.clear();
#endif
		if (node.isEmpty() && error)
			*error = m_nodePath.isEmpty() ? "Node.js was not found. Install the LTS version from https://nodejs.org or use the installer of the License Management Tool, which includes it."
										  : "The configured Node.js program does not exist: " + m_nodePath;
		return node;
	}

	QString ServerAdmin::resolveNpm(QString* error) const
	{
		const QString node = resolveNode(error);
		if (node.isEmpty())
			return QString();
#ifdef Q_OS_WIN
		const QString npm = QFileInfo(node).absolutePath() + "/npm.cmd";
#else
		const QString npm = QFileInfo(node).absolutePath() + "/npm";
#endif
		if (!QFileInfo(npm).isFile())
		{
			if (error)
				*error = "npm was not found next to Node.js (" + npm + ").";
			return QString();
		}
		return npm;
	}

	QString ServerAdmin::defaultServerDir()
	{
		return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/LicenseManagerTool/server";
	}

	bool ServerAdmin::extractServer(const QString& dest, QString* error, const QString& source)
	{
		auto fail = [error](const QString& m) { if (error) *error = m; return false; };
		const QString src = QDir::cleanPath(source);
		QDirIterator it(src, QDir::Files, QDirIterator::Subdirectories);
		int count = 0;
		while (it.hasNext())
		{
			const QString path = it.next();
			++count;
			QFile in(path);
			if (!in.open(QIODevice::ReadOnly))
				return fail("Cannot read the embedded server file " + path);
			const QByteArray data = in.readAll();
			const QString target = dest + "/" + path.mid(src.size() + 1);
			QFile cur(target);
			if (cur.exists() && cur.size() == data.size() && cur.open(QIODevice::ReadOnly))
			{
				if (QCryptographicHash::hash(cur.readAll(), QCryptographicHash::Sha256) == QCryptographicHash::hash(data, QCryptographicHash::Sha256))
					continue;
				cur.close();
			}
			if (!QDir().mkpath(QFileInfo(target).absolutePath()))
				return fail("Cannot create the folder of " + target);
			QSaveFile out(target);
			if (!out.open(QIODevice::WriteOnly) || out.write(data) != data.size() || !out.commit())
				return fail("Cannot write " + target);
		}
		return count > 0 || fail("The tool contains no embedded server scripts.");
	}

	QString ServerAdmin::effectiveRoot(QString* error) const
	{
		if (!m_scriptsRoot.isEmpty())
		{
			const QString root = m_scriptsRoot;
			if (!QFileInfo::exists(root + "/scripts/license.mjs") || !QFileInfo::exists(root + "/scripts/setup.mjs"))
			{
				if (error)
					*error = "The scripts folder does not contain scripts/license.mjs and scripts/setup.mjs: " + root;
				return QString();
			}
			return QDir::cleanPath(root);
		}
		QString err;
		if (!extractServer(m_serverDir, &err))
		{
			if (error)
				*error = err;
			return QString();
		}
		return QDir::cleanPath(m_serverDir);
	}

	QString ServerAdmin::resolveScriptsRoot(QString* error) const
	{
		return effectiveRoot(error);
	}

	static QByteArray lockHash(const QString& root)
	{
		QFile f(root + "/package-lock.json");
		if (!f.open(QIODevice::ReadOnly))
			return QByteArray();
		return QCryptographicHash::hash(f.readAll(), QCryptographicHash::Sha256).toHex();
	}

	bool ServerAdmin::toolsReady(const QString& root)
	{
		if (root.isEmpty() || !QFileInfo::exists(root + "/node_modules/wrangler/bin/wrangler.js"))
			return false;
		QFile m(root + "/node_modules/.lm-lock.sha256");
		const QByteArray want = lockHash(root);
		return !want.isEmpty() && m.open(QIODevice::ReadOnly) && m.readAll().trimmed() == want;
	}

	bool ServerAdmin::wranglerRuns(const QString& root, QString* output) const
	{
		const QString node = resolveNode(output);
		if (node.isEmpty())
			return false;
		QProcess p;
		p.setWorkingDirectory(root);
		p.setProcessChannelMode(QProcess::MergedChannels);
#ifdef Q_OS_WIN
		p.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* a) { a->flags |= CREATE_NO_WINDOW; });
#endif
		QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
		env.remove("NODE_OPTIONS");   // same environment as the jobs
		env.remove("NODE_PATH");
		p.setProcessEnvironment(env);
		p.start(node, { root + "/node_modules/wrangler/bin/wrangler.js", "--version" });
		p.closeWriteChannel();
		const bool finished = p.waitForFinished(60000);
		const bool ok = finished && p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0;
		if (!ok)
		{
			p.kill();
			if (output)
			{
				// never empty: an empty reason made the failure of the install impossible to diagnose
				const QString text = QString::fromUtf8(p.readAll()).trimmed().left(500);
				*output = !text.isEmpty() ? text : !finished ? QString("no answer within 60 seconds (%1)").arg(p.errorString())
														 : QString("exit code %1").arg(p.exitCode());
			}
		}
		return ok;
	}

	bool ServerAdmin::toolsInstalled() const
	{
		return toolsReady(effectiveRoot());
	}

	quint64 ServerAdmin::failEarly(ServerError e, const QString& message)
	{
		const quint64 id = m_next++;
		ScriptResult r;
		r.error = e;
		r.message = sanitize(message);
		r.startedAt = nowUtc();
		QTimer::singleShot(0, this, [this, id, r]() { emit finished(id, r); });
		return id;
	}

	quint64 ServerAdmin::runLicense(const QString& command, const QString& instance, const QStringList& options)
	{
		if (!commandAllowed(command))
			return failEarly(ServerError::badArgument, "Unknown command: " + command);
		if (!validInstance(instance))
			return failEarly(ServerError::badArgument, "Bad instance name");
		for (const QString& o : options)
			if (optionRefused(o))
				return failEarly(ServerError::badArgument, "Option not allowed: " + o.section('=', 0, 0).left(24));
		QStringList args = { command, "--instance", instance, "--json" };
		args += options;
		StartOptions o;
		o.isAdd = o.nonCancelable = command == "add";
		return start(kLicenseScript, args, o);
	}

	quint64 ServerAdmin::runStatus(const QString& instance)
	{
		if (!instance.isEmpty() && !validInstance(instance))
			return failEarly(ServerError::badArgument, "Bad instance name");
		QStringList args = { "--status", "--json" };
		if (!instance.isEmpty())
			args << "--name" << instance;
		return start(kSetupScript, args);
	}

	quint64 ServerAdmin::runLogin(const QString& instance)
	{
		if (!instance.isEmpty() && !validInstance(instance))
			return failEarly(ServerError::badArgument, "Bad instance name");
		QStringList args = { "--login", "--json" };
		if (!instance.isEmpty())
			args << "--name" << instance;
		StartOptions o;
		o.timeoutMs = 15 * 60 * 1000;   // wrangler waits at most 10 minutes for the browser
		o.noJobObject = true;
		o.treeKill = true;
		return start(kSetupScript, args, o);
	}

	quint64 ServerAdmin::runSetup(const QString& instance, int leaseDays, int maxReleases, const QString& signingKeyPem, const QString& appKeyHex, int logMaxRows)
	{
		if (!validInstance(instance))
			return failEarly(ServerError::badArgument, "Bad instance name");
		if (leaseDays > 365 || maxReleases > 100)
			return failEarly(ServerError::badArgument, "Lease days 1-365 and releases 0-100");
		// Shape only; the messages never contain the values.
		static const QRegularExpression pem(QRegularExpression::anchoredPattern("-----BEGIN [A-Z ]*PRIVATE KEY-----[\\s\\S]*-----END [A-Z ]*PRIVATE KEY-----\\s*"));
		if (!pem.match(signingKeyPem).hasMatch())
			return failEarly(ServerError::badArgument, "The project has no usable signing key");
		if (!isHex64(appKeyHex))
			return failEarly(ServerError::badArgument, "The project has no usable application key");
		QStringList args = { "--name", instance, "--yes", "--no-test-license", "--keys-env", "--json" };
		if (leaseDays > 0)
			args << "--lease-days" << QString::number(leaseDays);
		if (maxReleases >= 0)
			args << "--max-releases" << QString::number(maxReleases);
		if (logMaxRows >= 0)
			args << "--log-max-rows" << QString::number(logMaxRows);
		StartOptions o;
		o.nonCancelable = true;
		o.timeoutMs = m_longTimeoutMs;
		o.treeKill = true;
		// Own copies (never shared with the project's strings), wiped as soon as the job has taken them over.
		o.env.insert("LM_SIGNING_KEY_PEM", QString(signingKeyPem.constData(), signingKeyPem.size()));
		o.env.insert("LM_APP_KEY_HEX", QString(appKeyHex.constData(), appKeyHex.size()));
		const quint64 id = start(kSetupScript, args, o);
		for (auto it = o.env.begin(); it != o.env.end(); ++it)
			wipeString(it.value());
		return id;
	}

	quint64 ServerAdmin::runDelete(const QString& instance)
	{
		if (!validInstance(instance))
			return failEarly(ServerError::badArgument, "Bad instance name");
		StartOptions o;
		o.nonCancelable = true;
		o.treeKill = true;
		o.timeoutMs = m_longTimeoutMs;
		return start(kSetupScript, { "--delete", "--name", instance, "--yes", "--json" }, o);
	}

	quint64 ServerAdmin::runBackupExport(const QString& instance, const QString& file)
	{
		if (!validInstance(instance))
			return failEarly(ServerError::badArgument, "Bad instance name");
		StartOptions o;
		o.timeoutMs = m_longTimeoutMs;
		o.treeKill = true;
		return start(kBackupScript, { "export", "--instance", instance, "--out", QDir::toNativeSeparators(file), "--json" }, o);
	}

	quint64 ServerAdmin::runBackupImport(const QString& instance, const QString& file, bool replace)
	{
		if (!validInstance(instance))
			return failEarly(ServerError::badArgument, "Bad instance name");
		QStringList args = { "import", "--instance", instance, "--in", QDir::toNativeSeparators(file), "--json" };
		if (replace)
			args << "--replace";
		StartOptions o;
		o.nonCancelable = true;   // a half-finished import must not be killed
		o.timeoutMs = m_longTimeoutMs;
		o.treeKill = true;
		return start(kBackupScript, args, o);
	}

	quint64 ServerAdmin::runInstall()
	{
		QString err;
		const QString npm = resolveNpm(&err);
		if (npm.isEmpty())
			return failEarly(ServerError::nodeMissing, err);
		StartOptions o;
		o.program = npm;
		o.installRoot = effectiveRoot();
		o.timeoutMs = 30 * 60 * 1000;
		return start(QString(), installArguments(), o);
	}

	QString ServerAdmin::cleanLine(QString line, const QStringList& redact) const
	{
		static const QRegularExpression ansi("\\x1b\\[[0-9;?]*[A-Za-z]");
		line.remove(ansi);
		for (const QString& s : redact)
			if (!s.isEmpty())
				line.replace(s, "[removed]");
		for (QChar& c : line)
			if (c.unicode() < 0x20 || c.unicode() == 0x7f)
				c = ' ';
		return line.size() > 500 ? line.left(497) + "..." : line;
	}

	quint64 ServerAdmin::start(const QString& script, const QStringList& args, const StartOptions& options)
	{
		QString err;
		const QString node = resolveNode(&err);
		if (node.isEmpty())
			return failEarly(ServerError::nodeMissing, err);
		const QString root = effectiveRoot(&err);
		if (root.isEmpty())
			return failEarly(ServerError::scriptsMissing, err);
		if (options.program.isEmpty() && !toolsReady(root))
			return failEarly(ServerError::toolsMissing, "The Cloudflare tools (wrangler) are not installed or outdated in " + root + ".");
		const QStringList command = options.program.isEmpty() ? QStringList{ node, root + "/scripts/" + script } : QStringList{ options.program };
		if (commandLineLength(command + args) > kMaxCommandLine)
			return failEarly(ServerError::badArgument, "The command line would be too long (the Windows limit is about 32,000 characters). Use fewer or shorter properties.");

		const quint64 id = m_next++;
		Job* job = new Job;
		job->isAdd = options.isAdd;
		job->nonCancelable = options.nonCancelable;
		job->treeKill = options.treeKill;
		job->rawOutput = !options.program.isEmpty();
		job->installRoot = options.installRoot;
		// every line of the key and the application key: nothing of them may reach a log pane even if a script echoed it
		for (auto it = options.env.begin(); it != options.env.end(); ++it)
		{
			const QString v = it.value().trimmed();
			job->secretEnv.insert(it.key(), QString(it.value().constData(), it.value().size()));   // the value exactly as given
			job->redact << QString(v.constData(), v.size());
			for (const QString& l : v.split('\n'))
			{
				const QString t = l.trimmed();
				if (t.size() >= 16 && !t.startsWith("-----"))
					job->redact << QString(t.constData(), t.size());
			}
		}
		job->startedAt = nowUtc();
		job->proc = new QProcess(this);
		job->timer = new QTimer(this);
		job->timer->setSingleShot(true);
		m_jobs.insert(id, job);

		QProcess* p = job->proc;
		p->setWorkingDirectory(root);
		// The tool's secrets never reach the child; the scripts get them only where the contract says so (stage 6).
		QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
		env.remove("LM_SIGNING_KEY_PEM");
		env.remove("LM_APP_KEY_HEX");
		env.remove("NODE_OPTIONS");   // nothing of the user's environment may inject code into node or npm
		env.remove("NODE_PATH");
		for (auto it = job->secretEnv.begin(); it != job->secretEnv.end(); ++it)
			env.insert(it.key(), it.value());   // only the setup job: the contract of section 10 (the process keeps its own copy)
		if (job->rawOutput)   // npm.cmd and the install scripts of packages find node through the PATH
			env.insert("PATH", QDir::toNativeSeparators(QFileInfo(node).absolutePath()) + QDir::listSeparator() + env.value("PATH"));
		p->setProcessEnvironment(env);
#ifdef Q_OS_WIN
		p->setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* a) { a->flags |= CREATE_NO_WINDOW; });
#endif
		connect(p, &QProcess::readyReadStandardOutput, this, [this, id]() {
			auto it = m_jobs.find(id);
			if (it == m_jobs.end())
				return;
			Job* j = it.value();
			j->out += j->proc->readAllStandardOutput();
			if (j->out.size() > kMaxOutput && !j->tooLarge)
			{
				j->tooLarge = true;
				j->out.clear();
				killJob(j);
			}
		});
		connect(p, &QProcess::readyReadStandardError, this, [this, id]() {
			auto it = m_jobs.find(id);
			if (it == m_jobs.end())
				return;
			Job* j = it.value();
			const QByteArray chunk = j->proc->readAllStandardError();
			j->err += chunk;
			trimLog(j->err);
			j->errPending += chunk;
			int nl;
			while ((nl = j->errPending.indexOf('\n')) >= 0)
			{
				const QByteArray raw = j->errPending.left(nl);
				j->errPending.remove(0, nl + 1);
				if (j->dropping)   // the end of a line that was too long
				{
					j->dropping = false;
					continue;
				}
				const QString line = cleanLine(QString::fromUtf8(raw), j->redact);   // redacted before it is shortened
				if (!line.trimmed().isEmpty())
					emit progress(id, line);
			}
			if (j->errPending.size() > 4096)   // a line without end: not shown, never cut in the middle of a possible key
			{
				if (!j->dropping)
					emit progress(id, "[a very long line is not shown]");
				j->dropping = true;
				j->errPending.clear();
			}
		});
		connect(p, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this, [this, id](int, QProcess::ExitStatus) { complete(id); });
		connect(p, &QProcess::errorOccurred, this, [this, id](QProcess::ProcessError e) {
			if (e == QProcess::FailedToStart)
				QTimer::singleShot(0, this, [this, id]() { complete(id); });   // finished() does not follow; not inside start()
		});
		connect(job->timer, &QTimer::timeout, this, [this, id]() {
			auto it = m_jobs.find(id);
			if (it == m_jobs.end())
				return;
			it.value()->timedOut = true;
			killJob(it.value());
		});

		if (job->rawOutput)
			p->start(options.program, args);
		else
			p->start(node, QStringList{ root + "/scripts/" + script } + args);
		p->closeWriteChannel();   // nothing can be answered on stdin
#ifdef Q_OS_WIN
		if (!options.nonCancelable && !options.noJobObject && p->state() != QProcess::NotRunning)
			job->jobHandle = makeKillJob(p->processId());
#endif
		job->timer->start(options.timeoutMs > 0 ? options.timeoutMs : m_timeoutMs);
		return id;
	}

	bool ServerAdmin::cancel(quint64 id)
	{
		auto it = m_jobs.find(id);
		if (it == m_jobs.end() || it.value()->nonCancelable)
			return false;
		it.value()->canceled = true;
		killJob(it.value());
		return true;
	}

	void ServerAdmin::cancelAll()
	{
		for (quint64 id : m_jobs.keys())
			cancel(id);
	}

	void ServerAdmin::complete(quint64 id)
	{
		auto it = m_jobs.find(id);
		if (it == m_jobs.end())
			return;
		Job* j = it.value();
		m_jobs.erase(it);

		j->out += j->proc->readAllStandardOutput();
		const QByteArray rest = j->proc->readAllStandardError();
		j->err += rest;
		j->errPending += rest;
		for (const QByteArray& raw : j->errPending.split('\n'))   // the lines not yet reported, the last one without a line break
		{
			if (j->dropping)
			{
				j->dropping = false;
				continue;
			}
			const QString line = cleanLine(QString::fromUtf8(raw), j->redact);
			if (!line.trimmed().isEmpty())
				emit progress(id, line);
		}
		j->errPending.clear();
		trimLog(j->err);

		ScriptResult r;
		const bool failedToStart = j->proc->error() == QProcess::FailedToStart;
		const bool killed = j->canceled || j->timedOut || j->proc->exitStatus() != QProcess::NormalExit;
		if (j->tooLarge || j->out.size() > kMaxOutput)
		{
			r.error = ServerError::outputTooLarge;
			r.message = "The script output is too large";
		}
		else if (failedToStart)
		{
			r.error = ServerError::startFailed;
			r.message = "The script process did not start";
		}
		else if (j->rawOutput)
		{
			if (j->canceled)
			{
				r.error = ServerError::canceled;
				r.message = "Canceled";
			}
			else if (j->timedOut)
			{
				r.error = ServerError::timeout;
				r.message = "The installation did not finish in time";
			}
			else if (j->proc->exitStatus() != QProcess::NormalExit || j->proc->exitCode() != 0)
			{
				r.error = ServerError::wranglerFailed;
				r.message = sanitize("npm failed (exit code " + QString::number(j->proc->exitCode()) + "). See the log.");
			}
			else if (!j->installRoot.isEmpty() && !wranglerRuns(j->installRoot, &r.message))
			{
				r.error = ServerError::wranglerFailed;   // npm exited 0 but the tools do not work: no ready marker
				r.message = sanitize("The Cloudflare tools were installed but wrangler does not run: " + r.message);
			}
			else
			{
				r.doc = QJsonObject{ { "ok", true } };
				if (!j->installRoot.isEmpty())   // the marker toolsReady() compares with package-lock.json
				{
					QDir().mkpath(j->installRoot + "/node_modules");
					QFile m(j->installRoot + "/node_modules/.lm-lock.sha256");
					if (m.open(QIODevice::WriteOnly | QIODevice::Truncate))
						m.write(lockHash(j->installRoot));
				}
			}
		}
		else
		{
			// A complete document wins over cancel, timeout and a crash: it may carry the id of a new license.
			r = parseOutput(j->out, j->proc->exitCode(), killed);
			if (r.error == ServerError::badOutput)
			{
				if (j->canceled)
				{
					r.error = ServerError::canceled;
					r.message = "Canceled";
				}
				else if (j->timedOut)
				{
					r.error = ServerError::timeout;
					r.message = "The script did not finish in time";
				}
				else if (j->proc->exitStatus() != QProcess::NormalExit)
				{
					r.error = ServerError::startFailed;
					r.message = "The script process crashed";
				}
			}
		}
		if (j->isAdd && !failedToStart && r.error != ServerError::none &&
			(r.error == ServerError::canceled || r.error == ServerError::timeout || r.error == ServerError::badOutput ||
			 r.error == ServerError::startFailed || r.error == ServerError::outputTooLarge))
		{
			r.mayExist = true;
			r.message = sanitize(r.message + kMayExistHint);
		}
		r.startedAt = j->startedAt;
		r.log = QString::fromUtf8(j->err);
		r.log = redactText(r.log, j->redact);
		if (!j->redact.isEmpty())
		{
			r.message = redactText(r.message, j->redact);
			r.doc = redactJson(r.doc, j->redact).toObject();
		}
		wipeSecrets(j);

		freeJob(j);
		j->proc->deleteLater();
		j->timer->stop();
		j->timer->deleteLater();
		delete j;
		emit finished(id, r);
	}

	ScriptResult ServerAdmin::parseOutput(const QByteArray& bytes, int exitCode, bool killed)
	{
		ScriptResult r;
		r.error = ServerError::badOutput;
		r.message = "The script did not return exactly one JSON document";
		QJsonParseError pe;
		const QJsonDocument d = QJsonDocument::fromJson(bytes.trimmed(), &pe);
		if (pe.error != QJsonParseError::NoError || !d.isObject() || !d.object().value("ok").isBool())
			return r;
		const QJsonObject o = d.object();
		if (o.value("ok").toBool())
		{
			if (exitCode != 0 && !killed)
			{
				r.message = "The script reported success with a failing exit code";
				return r;
			}
			r.error = ServerError::none;
			r.message.clear();
			r.doc = o;
			return r;
		}
		if (exitCode == 0 && !killed)
		{
			r.message = "The script reported a failure with exit code 0";
			return r;
		}
		r.error = mapCode(o.value("error").toString());
		r.message = sanitize(o.value("message").toString());
		const QString id = o.value("id").toString(), hash = o.value("hash").toString();
		static const QRegularExpression idRe(QRegularExpression::anchoredPattern("[A-Za-z0-9_-]{1,128}"));
		if (idRe.match(id).hasMatch() && isHex64(hash))
		{
			r.failedId = id;
			r.failedHash = hash;
		}
		return r;
	}

	ScriptResult ServerAdmin::waitFor(quint64 job)
	{
		ScriptResult result;
		QEventLoop loop;
		const QMetaObject::Connection c = connect(this, &ServerAdmin::finished, &loop, [&](quint64 j, const ScriptResult& r) {
			if (j == job)
			{
				result = r;
				loop.quit();
			}
		});
		loop.exec();   // finished() is always emitted from the event loop, never before start() returned
		disconnect(c);
		return result;
	}

	ScriptResult ServerAdmin::runLicenseSync(const QString& command, const QString& instance, const QStringList& options)
	{
		return waitFor(runLicense(command, instance, options));
	}

	ScriptResult ServerAdmin::runStatusSync(const QString& instance)
	{
		return waitFor(runStatus(instance));
	}
}

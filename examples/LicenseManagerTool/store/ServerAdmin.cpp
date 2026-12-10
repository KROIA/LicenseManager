#include "ServerAdmin.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QEventLoop>
#include <QFileInfo>
#include <QJsonDocument>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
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
											 "seats", "validity", "data", "free", "delete" };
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
			case ServerError::wranglerFailed: return "wrangler_failed";
			case ServerError::nodeMissing: return "node_missing";
			case ServerError::scriptsMissing: return "scripts_missing";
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
			if (j->isAdd)
			{
				// its answer carries the new license id: wait (bounded) and still deliver it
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
#endif
		j->proc->kill();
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

	QString ServerAdmin::autoScriptsRoot() const
	{
		return findScriptsRoot(QCoreApplication::applicationDirPath());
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
			node = QStandardPaths::findExecutable("node");
		if (node.isEmpty() && error)
			*error = m_nodePath.isEmpty() ? "Node.js was not found on the PATH. Install Node.js (LTS) to use the online functions."
										  : "The configured Node.js program does not exist: " + m_nodePath;
		return node;
	}

	QString ServerAdmin::resolveScriptsRoot(QString* error) const
	{
		const QString root = m_scriptsRoot;
		if (root.isEmpty() || !QFileInfo::exists(root + "/scripts/license.mjs") || !QFileInfo::exists(root + "/scripts/setup.mjs"))
		{
			if (error)
				*error = root.isEmpty() ? "The server scripts folder (server/cloudflare) is not set. Set it in the settings."
										: "The scripts folder does not contain scripts/license.mjs and scripts/setup.mjs: " + root;
			return QString();
		}
		return QDir::cleanPath(root);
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
		return start(kLicenseScript, args, command == "add");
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

	quint64 ServerAdmin::start(const QString& script, const QStringList& args, bool isAdd)
	{
		QString err;
		const QString node = resolveNode(&err);
		if (node.isEmpty())
			return failEarly(ServerError::nodeMissing, err);
		const QString root = resolveScriptsRoot(&err);
		if (root.isEmpty())
		{
			const bool candidate = m_scriptsRoot.isEmpty() && !autoScriptsRoot().isEmpty();
			return failEarly(candidate ? ServerError::scriptsNotConfirmed : ServerError::scriptsMissing,
							 candidate ? "The scripts folder " + autoScriptsRoot() + " was found but is not confirmed. Confirm it in the settings." : err);
		}
		if (commandLineLength(QStringList{ node, root + "/scripts/" + script } + args) > kMaxCommandLine)
			return failEarly(ServerError::badArgument, "The command line would be too long (the Windows limit is about 32,000 characters). Use fewer or shorter properties.");

		const quint64 id = m_next++;
		Job* job = new Job;
		job->isAdd = isAdd;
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
			j->err += j->proc->readAllStandardError();
			if (j->err.size() > kMaxLog)
				j->err = j->err.right(kMaxLog);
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

		p->start(node, QStringList{ root + "/scripts/" + script } + args);
		p->closeWriteChannel();   // nothing can be answered on stdin
#ifdef Q_OS_WIN
		if (!isAdd && p->state() != QProcess::NotRunning)
			job->jobHandle = makeKillJob(p->processId());
#endif
		job->timer->start(m_timeoutMs);
		return id;
	}

	bool ServerAdmin::cancel(quint64 id)
	{
		auto it = m_jobs.find(id);
		if (it == m_jobs.end() || it.value()->isAdd)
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
		j->err += j->proc->readAllStandardError();
		if (j->err.size() > kMaxLog)
			j->err = j->err.right(kMaxLog);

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

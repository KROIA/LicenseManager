#pragma once

#include "UnitTest.h"
#include "ConnectionTest.h"
#include "OnlineOps.h"
#include "ProjectOps.h"
#include "ProjectStore.h"
#include "ServerAdmin.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDate>
#include <QProcess>
#include <QRegularExpression>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <iostream>
#include <memory>

/*
    ServerAdmin against a fake script (a small .mjs written into a temp folder) and, only when
    LM_LIVE_INSTANCE is set, against that real instance. The normal run needs node but no network.
*/

class TST_ServerAdmin : public UnitTest::Test
{
	TEST_CLASS(TST_ServerAdmin)
public:
	TST_ServerAdmin()
		: Test("TST_ServerAdmin")
	{
		ADD_TEST(TST_ServerAdmin::parseOutput);
		ADD_TEST(TST_ServerAdmin::argumentsAndEnvironment);
		ADD_TEST(TST_ServerAdmin::errorsAndBadOutput);
		ADD_TEST(TST_ServerAdmin::limitsTimeoutCancel);
		ADD_TEST(TST_ServerAdmin::refusedBeforeStart);
		ADD_TEST(TST_ServerAdmin::missingNodeAndScripts);
		ADD_TEST(TST_ServerAdmin::findScriptsRoot);
		ADD_TEST(TST_ServerAdmin::addThroughFakeScript);
		ADD_TEST(TST_ServerAdmin::addIsNotLost);
		ADD_TEST(TST_ServerAdmin::extractAndTamper);
		ADD_TEST(TST_ServerAdmin::toolsMissing);
		ADD_TEST(TST_ServerAdmin::runInstallCommand);
		ADD_TEST(TST_ServerAdmin::realNpmInstall);
		ADD_TEST(TST_ServerAdmin::nodeResolutionOrder);
		ADD_TEST(TST_ServerAdmin::commandLineLimit);
		ADD_TEST(TST_ServerAdmin::allowCommand);
		ADD_TEST(TST_ServerAdmin::buildersMatchTheScript);
		ADD_TEST(TST_ServerAdmin::setupLoginDelete);
		ADD_TEST(TST_ServerAdmin::backupJobs);
		ADD_TEST(TST_ServerAdmin::connectionTestRules);
		ADD_TEST(TST_ServerAdmin::liveInstance);
	}

private:
	using SA = LicenseTool::ServerAdmin;
	using SE = LicenseTool::ServerError;
	using Result = LicenseTool::ScriptResult;

	static const char* kId() { return "ABCDEFGHJKLMNPQRSTUVWXYZ2"; }

	static const char* fakeLicense()
	{
		return R"JS(
import { createHash } from 'node:crypto';
const a = process.argv.slice(2);
const inst = a[a.indexOf('--instance') + 1];
const out = (o) => console.log(JSON.stringify(o));
const id = 'ABCDEFGHJKLMNPQRSTUVWXYZ2';
const hash = createHash('sha256').update(id).digest('hex');
switch (inst) {
  case 'echo': out({ ok: true, args: a, cwd: process.cwd(), pem: process.env.LM_SIGNING_KEY_PEM ?? null, hex: process.env.LM_APP_KEY_HEX ?? null, hasPath: !!process.env.PATH }); break;
  case 'notfound': out({ ok: false, error: 'not_found', message: 'license not found' }); process.exitCode = 1; break;
  case 'notlogged': out({ ok: false, error: 'not_logged_in', message: 'log in' }); process.exitCode = 1; break;
  case 'unknowninst': out({ ok: false, error: 'unknown_instance', message: 'no such instance' }); process.exitCode = 1; break;
  case 'badarg': out({ ok: false, error: 'bad_argument', message: 'bad' }); process.exitCode = 1; break;
  case 'weirdcode': out({ ok: false, error: 'something_new', message: 'x' }); process.exitCode = 1; break;
  case 'longmsg': out({ ok: false, error: 'wrangler_failed', message: 'x'.repeat(5000) + '\n\u0001\u001b[31m' }); process.exitCode = 1; break;
  case 'garbage': console.log('hello'); break;
  case 'empty': break;
  case 'multi': out({ ok: true }); out({ ok: true }); break;
  case 'trailing': console.log(JSON.stringify({ ok: true }) + ' x'); break;
  case 'array': console.log('[{"ok":true}]'); break;
  case 'okexit1': out({ ok: true }); process.exitCode = 1; break;
  case 'failexit0': out({ ok: false, error: 'wrangler_failed', message: 'x' }); break;
  case 'huge': { const chunk = 'x'.repeat(1 << 20); let n = 0; const w = () => { while (n < 40) { n++; if (!process.stdout.write(chunk)) { process.stdout.once('drain', w); return; } } }; w(); break; }
  case 'hang': setInterval(() => {}, 1000); break;
  case 'stderr': process.stderr.write('e'.repeat(200000)); process.stderr.write('THE END'); out({ ok: true }); break;
  case 'addok': out({ ok: true, id, hash }); break;
  case 'addfail': out({ ok: false, error: 'wrangler_failed', message: 'timed out', id, hash }); process.exitCode = 1; break;
  case 'addfailbad': out({ ok: false, error: 'wrangler_failed', message: 'timed out', id, hash: 'f'.repeat(64) }); process.exitCode = 1; break;
  case 'addslow': setTimeout(() => out({ ok: true, id, hash }), 700); break;
  case 'addhang': out({ ok: true, id, hash }); setInterval(() => {}, 1000); break;
  case 'addsilent': setInterval(() => {}, 1000); break;
  case 'addrefused': out({ ok: false, error: 'bad_argument', message: 'no' }); process.exitCode = 1; break;
  default: out({ ok: false, error: 'bad_argument', message: 'unknown test instance ' + inst }); process.exitCode = 1;
}
)JS";
	}

	static const char* fakeSetup()
	{
		return R"JS(
const a = process.argv.slice(2);
const has = (f) => a.includes(f);
const name = a[a.indexOf('--name') + 1];
const pem = process.env.LM_SIGNING_KEY_PEM ?? '', hex = process.env.LM_APP_KEY_HEX ?? '';
const echo = { args: a, pemLen: pem.length, pemHead: pem.slice(0, 11), hexLen: hex.length, hexHead: hex.slice(0, 4) };
const out = (o) => console.log(JSON.stringify(o));
process.stderr.write('step one\n\u001b[32mstep two\u001b[0m\npartial');
if (name === 'leak') process.stderr.write('\nthe key is ' + process.env.LM_APP_KEY_HEX + ' end\n');
if (name === 'hang') setInterval(() => {}, 1000);
else if (name === 'split') { process.stderr.write('half ' + hex.slice(0, 30)); setTimeout(() => { process.stderr.write(hex.slice(30) + ' done\n'); out({ ok: true, name, url: 'https://x.workers.dev', databaseId: 'd' }); }, 300); }
else if (name === 'longline') { process.stderr.write('y'.repeat(10000) + hex + '\n'); process.stderr.write('after\n'); out({ ok: true, name, url: 'https://x.workers.dev', databaseId: 'd' }); }
else if (name === 'leakmsg') { out({ ok: false, error: 'wrangler_failed', message: 'bad key ' + hex, extra: { list: [hex] } }); process.exitCode = 1; }
else if (name === 'leakdoc') out({ ok: true, name, url: 'https://x.workers.dev/' + hex.slice(0, 4), databaseId: 'k=' + hex, nested: { v: hex } });
else if (name === 'setupfail') { out({ ok: false, error: 'wrangler_failed', message: 'workers.dev subdomain needed' }); process.exitCode = 1; }
else if (has('--delete')) out({ ok: true, name, worker: true, database: true, args: a });
else if (has('--status') || has('--login')) out({ ok: true, args: a, loggedIn: false, account: null });
else out({ ok: true, name, url: 'https://' + name + '.fake.workers.dev', databaseId: 'db-1', ...echo });
)JS";
	}

	struct Fake
	{
		QTemporaryDir tmp;
		QString root;
		Fake()
		{
			// a path with a space: arguments and the working directory must survive it
			root = tmp.path() + "/my scripts";
			QDir().mkpath(root + "/scripts");
			write(root + "/scripts/license.mjs", fakeLicense());
			write(root + "/scripts/setup.mjs", fakeSetup());
			QDir().mkpath(root + "/node_modules/wrangler/bin");   // the tools check of every job
			write(root + "/node_modules/wrangler/bin/wrangler.js", "");
			write(root + "/package-lock.json", "{}");
			write(root + "/node_modules/.lm-lock.sha256", "44136fa355b3678a1146ad16f7e8649e94fb4fc21fe77e8310c060f61caaff8a");   // SHA-256 of "{}"
		}
		static void write(const QString& path, const char* text)
		{
			QFile f(path);
			f.open(QIODevice::WriteOnly);
			f.write(text);
		}
	};

	static bool haveNode()
	{
		if (!QStandardPaths::findExecutable("node").isEmpty())
			return true;
		std::cout << "TST_ServerAdmin: node was not found on the PATH, the fake script tests are SKIPPED\n";
		return false;
	}

	static Result run(Fake& f, const QString& instance, const QString& command = "list", const QStringList& options = QStringList(), int timeoutMs = 20000)
	{
		SA a;
		a.setScriptsRoot(f.root);
		a.setTimeoutMs(timeoutMs);
		return a.runLicenseSync(command, instance, options);
	}

	TEST_FUNCTION(parseOutput)
	{
		TEST_START;
		auto p = [](const char* s, int code) { return SA::parseOutput(QByteArray(s), code); };
		Result r = p("{\"ok\":true,\"x\":1}\r\n", 0);
		TEST_ASSERT(r.ok() && r.doc.value("x").toInt() == 1);
		TEST_ASSERT(p("{\"ok\":true}", 1).error == SE::badOutput);
		TEST_ASSERT(p("{\"ok\":false,\"error\":\"not_found\",\"message\":\"m\"}", 1).error == SE::notFound);
		TEST_ASSERT(p("{\"ok\":false,\"error\":\"not_found\",\"message\":\"m\"}", 0).error == SE::badOutput);
		TEST_ASSERT(p("", 0).error == SE::badOutput && p("  \n", 0).error == SE::badOutput);
		TEST_ASSERT(p("{\"ok\":true}{\"ok\":true}", 0).error == SE::badOutput);
		TEST_ASSERT(p("{\"ok\":true}\n{\"ok\":true}\n", 0).error == SE::badOutput);
		TEST_ASSERT(p("{\"ok\":\"yes\"}", 0).error == SE::badOutput);
		TEST_ASSERT(p("{\"x\":1}", 0).error == SE::badOutput);
		TEST_ASSERT(p("[{\"ok\":true}]", 0).error == SE::badOutput);
		TEST_ASSERT(p("{\"ok\":true", 0).error == SE::badOutput);
		const char* codes[][2] = { { "bad_argument", "b" }, { "not_logged_in", "l" }, { "unknown_instance", "u" }, { "wrangler_failed", "w" }, { "zzz", "z" } };
		const SE expected[] = { SE::badArgument, SE::notLoggedIn, SE::unknownInstance, SE::wranglerFailed, SE::wranglerFailed };
		for (int i = 0; i < 5; ++i)
		{
			Result e = p((std::string("{\"ok\":false,\"error\":\"") + codes[i][0] + "\",\"message\":\"" + codes[i][1] + "\"}").c_str(), 1);
			TEST_ASSERT(e.error == expected[i] && e.message == codes[i][1] && e.failedId.isEmpty());
		}
		// failure document of add: id and hash only when both are well formed
		const std::string good = "{\"ok\":false,\"error\":\"wrangler_failed\",\"message\":\"m\",\"id\":\"ABC\",\"hash\":\"" + std::string(64, 'a') + "\"}";
		Result f = p(good.c_str(), 1);
		TEST_ASSERT(f.failedId == "ABC" && f.failedHash == QString(64, 'a'));
		const std::string bad = "{\"ok\":false,\"error\":\"wrangler_failed\",\"message\":\"m\",\"id\":\"ABC\",\"hash\":\"zz\"}";
		TEST_ASSERT(p(bad.c_str(), 1).failedId.isEmpty());
		// message: bounded, control characters removed
		const std::string longMsg = "{\"ok\":false,\"error\":\"wrangler_failed\",\"message\":\"" + std::string(5000, 'x') + "\\n\\u0001\"}";
		Result l = p(longMsg.c_str(), 1);
		TEST_ASSERT(l.message.size() == SA::kMaxMessage && l.message.endsWith("..."));
		Result c = p("{\"ok\":false,\"error\":\"wrangler_failed\",\"message\":\"a\\nb\\u0001c\"}", 1);
		TEST_ASSERT(c.message == "a b c");
	}

	TEST_FUNCTION(argumentsAndEnvironment)
	{
		TEST_START;
		if (!haveNode())
			return;
		Fake f;
		qputenv("LM_SIGNING_KEY_PEM", "tool-secret-pem");
		qputenv("LM_APP_KEY_HEX", "tool-secret-key");
		const QString data = "{\"a\":\"b c\",\"q\":\"x\\\"y\"}";
		Result r = run(f, "echo", "data", { "--hash", QString(64, 'a'), "--merge", data, "--until", "" });
		qunsetenv("LM_SIGNING_KEY_PEM");
		qunsetenv("LM_APP_KEY_HEX");
		TEST_ASSERT_M(r.ok(), r.message.toStdString());
		if (!r.ok())
			return;
		QStringList args;
		for (const QJsonValue& v : r.doc.value("args").toArray())
			args << v.toString();
		const QStringList want = { "data", "--instance", "echo", "--json", "--hash", QString(64, 'a'), "--merge", data, "--until", "" };
		TEST_ASSERT(args == want);
		TEST_ASSERT(QDir(r.doc.value("cwd").toString()).canonicalPath() == QDir(f.root).canonicalPath());
		TEST_ASSERT(r.doc.value("pem").isNull() && r.doc.value("hex").isNull());
		TEST_ASSERT(r.doc.value("hasPath").toBool());

		SA a;
		a.setScriptsRoot(f.root);
		Result s = a.runStatusSync("my-inst");
		QStringList sa;
		for (const QJsonValue& v : s.doc.value("args").toArray())
			sa << v.toString();
		TEST_ASSERT(s.ok() && sa == QStringList({ "--status", "--json", "--name", "my-inst" }));
		Result s2 = a.runStatusSync();
		sa.clear();
		for (const QJsonValue& v : s2.doc.value("args").toArray())
			sa << v.toString();
		TEST_ASSERT(s2.ok() && sa == QStringList({ "--status", "--json" }) && !s2.doc.value("loggedIn").toBool(true));
	}

	TEST_FUNCTION(errorsAndBadOutput)
	{
		TEST_START;
		if (!haveNode())
			return;
		Fake f;
		TEST_ASSERT(run(f, "notfound").error == SE::notFound);
		TEST_ASSERT(run(f, "notlogged").error == SE::notLoggedIn);
		TEST_ASSERT(run(f, "unknowninst").error == SE::unknownInstance);
		TEST_ASSERT(run(f, "badarg").error == SE::badArgument);
		TEST_ASSERT(run(f, "weirdcode").error == SE::wranglerFailed);
		Result l = run(f, "longmsg");
		TEST_ASSERT(l.error == SE::wranglerFailed && l.message.size() == SA::kMaxMessage);
		for (QChar c : l.message)
			TEST_ASSERT(c.unicode() >= 0x20);
		for (const char* bad : { "garbage", "empty", "multi", "trailing", "array", "okexit1", "failexit0" })
			TEST_ASSERT_M(run(f, bad).error == SE::badOutput, bad);
		Result s = run(f, "stderr");
		TEST_ASSERT(s.ok() && s.log.size() <= SA::kMaxLog && s.log.endsWith("THE END"));
	}

	TEST_FUNCTION(limitsTimeoutCancel)
	{
		TEST_START;
		if (!haveNode())
			return;
		Fake f;
		Result h = run(f, "huge");
		TEST_ASSERT(h.error == SE::outputTooLarge && h.doc.isEmpty());
		Result t = run(f, "hang", "list", {}, 1000);
		TEST_ASSERT(t.error == SE::timeout);

		SA a;
		a.setScriptsRoot(f.root);
		a.setTimeoutMs(30000);
		const quint64 id = a.runLicense("list", "hang", {});
		Result r;
		QEventLoop loop;
		QObject::connect(&a, &SA::finished, &loop, [&](quint64 j, const Result& x) {
			if (j == id)
			{
				r = x;
				loop.quit();
			}
		});
		QTimer::singleShot(400, &a, [&]() { a.cancel(id); });
		loop.exec();
		TEST_ASSERT(r.error == SE::canceled);
		// two jobs at once, each with its own answer
		const quint64 j1 = a.runLicense("list", "notfound", {}), j2 = a.runLicense("list", "addok", {});
		QHash<quint64, Result> got;
		QEventLoop loop2;
		QObject::connect(&a, &SA::finished, &loop2, [&](quint64 j, const Result& x) {
			got.insert(j, x);
			if (got.size() == 2)
				loop2.quit();
		});
		loop2.exec();
		TEST_ASSERT(got.value(j1).error == SE::notFound && got.value(j2).ok());
	}

	TEST_FUNCTION(refusedBeforeStart)
	{
		TEST_START;
		Fake f;
		SA a;
		a.setScriptsRoot(f.root);
		const QString h(64, 'a');
		// nothing is started: the answer does not depend on node
		TEST_ASSERT(a.runLicenseSync("revoke", "ok-name", { "--id", "ABCDE-FGHJK" }).error == SE::badArgument);
		TEST_ASSERT(a.runLicenseSync("revoke", "ok-name", { "--id=ABC" }).error == SE::badArgument);
		TEST_ASSERT(a.runLicenseSync("revoke", "ok-name", { "--persist-to", "x" }).error == SE::badArgument);
		TEST_ASSERT(a.runLicenseSync("revoke", "ok-name", { "--instance", "other" }).error == SE::badArgument);
		TEST_ASSERT(a.runLicenseSync("rm -rf", "ok-name", { "--hash", h }).error == SE::badArgument);
		TEST_ASSERT(a.runLicenseSync("list", "Bad Name", {}).error == SE::badArgument);
		TEST_ASSERT(a.runLicenseSync("list", "-x", {}).error == SE::badArgument);
		TEST_ASSERT(a.runLicenseSync("list", "", {}).error == SE::badArgument);
		TEST_ASSERT(a.runStatusSync("a b").error == SE::badArgument);
		// only the option name is echoed, never a value that follows '='
		Result e = a.runLicenseSync("revoke", "ok-name", { "--id=SECRETSECRETSECRETSECRET1" });
		TEST_ASSERT(e.error == SE::badArgument && e.message.contains("--id") && !e.message.contains("SECRET"));
	}

	TEST_FUNCTION(missingNodeAndScripts)
	{
		TEST_START;
		Fake f;
		SA a;
		a.setScriptsRoot(f.root);
		a.setNodePath(f.tmp.path() + "/no-such-node.exe");
		quint64 id = 0;
		bool got = false;
		Result r;
		QObject::connect(&a, &SA::finished, &a, [&](quint64 j, const Result& x) {
			if (j == id)
			{
				got = true;
				r = x;
			}
		});
		id = a.runLicense("list", "echo", {});
		TEST_ASSERT(!got);   // finished() never comes before the call returned
		QEventLoop l;
		QTimer::singleShot(0, &l, &QEventLoop::quit);
		l.exec();
		TEST_ASSERT(got && r.error == SE::nodeMissing && !r.message.isEmpty());

		if (!haveNode())
			return;
		QTemporaryDir empty;
		SA b;
		b.setScriptsRoot(empty.path());
		Result s = b.runLicenseSync("list", "echo", {});
		TEST_ASSERT(s.error == SE::scriptsMissing && s.message.contains(QDir::cleanPath(empty.path())));
		SA c;
		c.setScriptsRoot(f.root + "/does-not-exist");
		TEST_ASSERT(c.runStatusSync().error == SE::scriptsMissing);
	}

	TEST_FUNCTION(findScriptsRoot)
	{
		TEST_START;
		QTemporaryDir t;
		QDir().mkpath(t.path() + "/server/cloudflare/scripts");
		QDir().mkpath(t.path() + "/a/b/c/d/e/f");
		Fake::write(t.path() + "/server/cloudflare/scripts/license.mjs", "");
		// no package.json beside the scripts: not accepted
		TEST_ASSERT(SA::findScriptsRoot(t.path() + "/a/b").isEmpty());
		Fake::write(t.path() + "/server/cloudflare/package.json", "{}");
		const QString want = QDir::cleanPath(t.path() + "/server/cloudflare");
		TEST_ASSERT(SA::findScriptsRoot(t.path()) == want);
		TEST_ASSERT(SA::findScriptsRoot(t.path() + "/a") == want);
		TEST_ASSERT(SA::findScriptsRoot(t.path() + "/a/b/c") == want);   // 3 levels up
		TEST_ASSERT(SA::findScriptsRoot(t.path() + "/a/b/c/d") == want);   // 4 levels up
		TEST_ASSERT(SA::findScriptsRoot(t.path() + "/a/b/c/d/e").isEmpty());   // 5: too far
		TEST_ASSERT(SA::findScriptsRoot("").isEmpty());
	}

	static QByteArray readAll(const QString& path)
	{
		QFile f(path);
		return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("<missing>");
	}

	// the embedded copy (here a folder standing in for ":/server") is verified and restored; other files stay
	TEST_FUNCTION(extractAndTamper)
	{
		TEST_START;
		QTemporaryDir t;
		const QString src = t.path() + "/embedded", dst = t.path() + "/out/server";
		QDir().mkpath(src + "/scripts");
		QDir().mkpath(src + "/src");
		Fake::write(src + "/scripts/a.mjs", "console.log(1);");
		Fake::write(src + "/src/x.js", "export const x = 1;");
		Fake::write(src + "/package.json", "{}");
		QString err;
		TEST_ASSERT_M(SA::extractServer(dst, &err, src), err.toStdString());
		TEST_ASSERT(readAll(dst + "/scripts/a.mjs") == "console.log(1);" && readAll(dst + "/src/x.js") == "export const x = 1;");
		// state of the scripts inside the folder survives
		QDir().mkpath(dst + "/instances/app");
		Fake::write(dst + "/instances/app/wrangler.toml", "keep");
		QDir().mkpath(dst + "/node_modules/wrangler");
		Fake::write(dst + "/node_modules/wrangler/x", "keep");
		// same size, other content / other size / missing
		Fake::write(dst + "/scripts/a.mjs", "console.log(2);");
		Fake::write(dst + "/src/x.js", "tampered and longer");
		QFile::remove(dst + "/package.json");
		TEST_ASSERT_M(SA::extractServer(dst, &err, src), err.toStdString());
		TEST_ASSERT(readAll(dst + "/scripts/a.mjs") == "console.log(1);");
		TEST_ASSERT(readAll(dst + "/src/x.js") == "export const x = 1;");
		TEST_ASSERT(readAll(dst + "/package.json") == "{}");
		TEST_ASSERT(readAll(dst + "/instances/app/wrangler.toml") == "keep" && readAll(dst + "/node_modules/wrangler/x") == "keep");
		// nothing embedded: an error, not an empty success
		TEST_ASSERT(!SA::extractServer(t.path() + "/o2", &err, t.path() + "/none") && !err.isEmpty());
		// the default folder is stable: no version or hash in the path
		TEST_ASSERT(SA::defaultServerDir().endsWith("/LicenseManagerTool/server"));
		// without an override the jobs use the extracted folder; this test exe has no resource, so that fails clearly
		SA a;
		a.setServerDir(t.path() + "/job");
		QString e2;
		TEST_ASSERT(a.effectiveRoot(&e2).isEmpty() && !e2.isEmpty());
		a.setScriptsRoot(dst);   // an override that is not a scripts folder
		TEST_ASSERT(a.effectiveRoot(&e2).isEmpty());
	}

	TEST_FUNCTION(toolsMissing)
	{
		TEST_START;
		if (!haveNode())
			return;
		Fake f;
		SA a;
		a.setScriptsRoot(f.root);
		TEST_ASSERT(a.toolsInstalled() && a.runLicenseSync("list", "echo", {}).ok());
		QFile::remove(f.root + "/node_modules/wrangler/bin/wrangler.js");
		TEST_ASSERT(!a.toolsInstalled());
		TEST_ASSERT(a.runLicenseSync("list", "echo", {}).error == SE::toolsMissing);
		TEST_ASSERT(a.runStatusSync().error == SE::toolsMissing);
		TEST_ASSERT(SA::installArguments() == QStringList({ "ci", "--omit=dev", "--no-audit", "--no-fund" }));
		// a changed lock file (tool update) or a missing marker means "reinstall"
		Fake::write(f.root + "/node_modules/wrangler/bin/wrangler.js", "");
		TEST_ASSERT(a.toolsInstalled());
		Fake::write(f.root + "/package-lock.json", "{ }");
		TEST_ASSERT(!a.toolsInstalled() && a.runStatusSync().error == SE::toolsMissing);
		Fake::write(f.root + "/package-lock.json", "{}");
		QFile::remove(f.root + "/node_modules/.lm-lock.sha256");
		TEST_ASSERT(!a.toolsInstalled());
		TEST_ASSERT(SE::toolsMissing != SE::scriptsMissing && serverErrorName(SE::toolsMissing) == "tools_missing");
	}

	static Result runInstallSync(SA& a)
	{
		Result r;
		QEventLoop l;
		const quint64 id = a.runInstall();
		QObject::connect(&a, &SA::finished, &l, [&](quint64 j, const Result& x) {
			if (j == id)
			{
				r = x;
				l.quit();
			}
		});
		l.exec();
		return r;
	}

	// npm ci --no-audit --no-fund in the root, npm.cmd next to the node that is used (a fake one here)
	TEST_FUNCTION(runInstallCommand)
	{
		TEST_START;
#ifdef Q_OS_WIN
		Fake f;   // no wrangler needed: the install is what creates it
		QFile::remove(f.root + "/node_modules/wrangler/bin/wrangler.js");
		const QString bin = f.tmp.path() + "/bin dir";
		QDir().mkpath(bin);
		Fake::write(bin + "/node.exe", "not run");
		SA a;
		a.setScriptsRoot(f.root);
		a.setNodePath(bin + "/node.exe");
		QString err;
		TEST_ASSERT(a.resolveNpm(&err).isEmpty() && !err.isEmpty());   // no npm.cmd yet
		Result bad = runInstallSync(a);
		TEST_ASSERT(bad.error == SE::nodeMissing);
		Fake::write(bin + "/npm.cmd", "@echo %* > \"%~dp0args.txt\"\r\n@cd > \"%~dp0cwd.txt\"\r\n@echo progress line 1>&2\r\n@exit /b 0\r\n");
		TEST_ASSERT(QDir::cleanPath(a.resolveNpm()) == QDir::cleanPath(bin + "/npm.cmd"));
		QFile::remove(f.root + "/node_modules/.lm-lock.sha256");
		QStringList lines;
		QObject::connect(&a, &SA::progress, &a, [&](quint64, const QString& l) { lines << l; });
		Result r = runInstallSync(a);   // npm exits 0 but there is no wrangler: not ready, no marker
		TEST_ASSERT(r.error == SE::wranglerFailed);
		TEST_ASSERT(QString(readAll(bin + "/args.txt")).trimmed() == "ci --omit=dev --no-audit --no-fund");
		Fake::write(bin + "/npm.cmd", "@exit /b 0\r\n");
		if (haveNode())   // the ready check runs `node wrangler.js --version`: needs a node that runs
		{
			QFile::remove(bin + "/node.exe");
			QFile::copy(QStandardPaths::findExecutable("node"), bin + "/node.exe");
			Fake::write(f.root + "/node_modules/wrangler/bin/wrangler.js", "console.log('4.0.0');");
			TEST_ASSERT_M(runInstallSync(a).ok(), "install with a working wrangler");
			TEST_ASSERT(QString(readAll(f.root + "/node_modules/.lm-lock.sha256")).trimmed().size() == 64 && SA::toolsReady(f.root));
			QFile::remove(f.root + "/node_modules/.lm-lock.sha256");
			Fake::write(f.root + "/node_modules/wrangler/bin/wrangler.js", "console.error('boom'); process.exit(2);");
			Result broken = runInstallSync(a);   // wrangler does not run: error with its output, no marker
			TEST_ASSERT(broken.error == SE::wranglerFailed && broken.message.contains("boom"));
			TEST_ASSERT(!QFileInfo::exists(f.root + "/node_modules/.lm-lock.sha256"));
		}
		Fake::write(f.root + "/node_modules/wrangler/bin/wrangler.js", "");
		TEST_ASSERT(QDir::cleanPath(QString(readAll(bin + "/cwd.txt")).trimmed()) == QDir::cleanPath(f.root));
		TEST_ASSERT(lines.join("|").contains("progress line"));
		Fake::write(bin + "/npm.cmd", "@exit /b 3\r\n");
		Result fail = runInstallSync(a);
		TEST_ASSERT(!fail.ok() && fail.message.contains("exit code 3"));
#endif
	}

	// The real bundled node + npm (LM_REAL_NODE_DIR = folder with node.exe and npm.cmd; LM_REAL_SERVER_DIR = server/cloudflare
	// with package.json and package-lock.json). Needs the network. Runs the install twice: fresh and over a complete node_modules.
	TEST_FUNCTION(realNpmInstall)
	{
		TEST_START;
		const QString nodeDir = qEnvironmentVariable("LM_REAL_NODE_DIR");
		const QString src = qEnvironmentVariable("LM_REAL_SERVER_DIR");
		if (nodeDir.isEmpty() || src.isEmpty())
		{
			std::cout << "TST_ServerAdmin::realNpmInstall SKIPPED (set LM_REAL_NODE_DIR and LM_REAL_SERVER_DIR)\n";
			return;
		}
		QTemporaryDir t;
		const QString root = t.path() + "/server";
		QDir().mkpath(root + "/scripts");
		for (const char* f : { "package.json", "package-lock.json", "scripts/license.mjs", "scripts/setup.mjs" })
			QFile::copy(src + "/" + f, root + "/" + f);
		SA a;
		a.setScriptsRoot(root);
		a.setNodePath(nodeDir + "/node.exe");
		QStringList lines;
		QObject::connect(&a, &SA::progress, &a, [&](quint64, const QString& l) { lines << l; });
		for (int round = 0; round < 2; ++round)
		{
			Result r = runInstallSync(a);
			std::cout << "round " << round << " error=" << serverErrorName(r.error).toStdString() << " message=" << r.message.toStdString() << "\n";
			TEST_ASSERT_M(r.ok(), r.message.toStdString());
			TEST_ASSERT(SA::toolsReady(root));
		}
	}

	TEST_FUNCTION(nodeResolutionOrder)
	{
		TEST_START;
		QTemporaryDir t;
		const QString mine = t.path() + "/mynode.exe";
		Fake::write(mine, "x");
		SA a;
		QString err;
		a.setNodePath(t.path() + "/missing.exe");
		TEST_ASSERT(a.resolveNode(&err).isEmpty() && err.contains("missing.exe"));   // a configured path wins, also when it is wrong
		a.setNodePath(mine);
		TEST_ASSERT(a.resolveNode() == mine);
#ifdef Q_OS_WIN
		Fake::write(t.path() + "/node.cmd", "x");   // shims are refused (cmd.exe would parse the arguments)
		a.setNodePath(t.path() + "/node.cmd");
		TEST_ASSERT(a.resolveNode(&err).isEmpty());
		a.setNodePath(mine);
#endif
		// <application folder>/node/node.exe before the PATH (an injected folder: nothing is written next to the real exe)
		const QString bundledDir = t.path() + "/app/node";
		QDir().mkpath(bundledDir);
		Fake::write(bundledDir + "/node.exe", "x");
		SA b;
		b.setAppDir(t.path() + "/app");
		TEST_ASSERT(QDir::cleanPath(b.resolveNode()) == QDir::cleanPath(bundledDir + "/node.exe"));
		b.setNodePath(mine);
		TEST_ASSERT(b.resolveNode() == mine);   // configured still first
		SA c;
		c.setAppDir(t.path() + "/none");
		const QString onPath = QStandardPaths::findExecutable("node");
		TEST_ASSERT(c.resolveNode(&err) == onPath);
		TEST_ASSERT(!onPath.isEmpty() || err.contains("https://nodejs.org"));
	}

	TEST_FUNCTION(commandLineLimit)
	{
		TEST_START;
		Fake f;
		SA a;
		a.setScriptsRoot(f.root);
		Result r = a.runLicenseSync("data", "echo", { "--all", "--merge", QString(40000, 'x') });
		TEST_ASSERT(r.error == SE::badArgument && r.message.contains("too long"));
		TEST_ASSERT(SA::commandLineLength({ "ab", "c\"d" }) == (2 + 3) + (3 + 1 + 3));
	}

	// LM-53: `allow` is a license command, and a list of 250 PCs fits the command line
	TEST_FUNCTION(allowCommand)
	{
		TEST_START;
		Fake f;
		SA a;
		a.setScriptsRoot(f.root);
		QStringList ids;
		for (int k = 0; k < 250; ++k)
			ids << QString("%1").arg(k + 1, 64, 16, QChar('0'));
		const QStringList opts = { "--hash", QString(64, 'a'), "--set", ids.join(",") };
		TEST_ASSERT(SA::commandLineLength(opts) < 30000);
		Result r = a.runLicenseSync("allow", "echo", opts);
		TEST_ASSERT(r.error != SE::badArgument || !r.message.contains("Unknown command"));
		TEST_ASSERT(!r.message.contains("too long"));
		// not a license command that does not exist
		TEST_ASSERT(a.runLicenseSync("allowx", "echo", opts).error == SE::badArgument);
	}

	// the id of an add is never lost: no cancel, a document wins over a kill, the destructor waits
	TEST_FUNCTION(addIsNotLost)
	{
		TEST_START;
		if (!haveNode())
			return;
		Fake f;
		const QString want = QString::fromLatin1(QCryptographicHash::hash(QByteArray(kId()), QCryptographicHash::Sha256).toHex());
		{
			SA a;
			a.setScriptsRoot(f.root);
			const quint64 id = a.runLicense("add", "addslow", { "--seats", "1" });
			TEST_ASSERT(!a.cancel(id));   // refused
			Result r;
			QEventLoop loop;
			QObject::connect(&a, &SA::finished, &loop, [&](quint64 j, const Result& x) {
				if (j == id)
				{
					r = x;
					loop.quit();
				}
			});
			loop.exec();
			TEST_ASSERT(r.ok() && r.doc.value("hash").toString() == want && !r.startedAt.isEmpty() && !r.mayExist);
			// cancel of something that is not an add still works
			const quint64 h = a.runLicense("list", "hang", {});
			TEST_ASSERT(a.cancel(h) && !a.cancel(9999));
			QEventLoop l2;
			Result c;
			QObject::connect(&a, &SA::finished, &l2, [&](quint64 j, const Result& x) {
				if (j == h)
				{
					c = x;
					l2.quit();
				}
			});
			l2.exec();
			TEST_ASSERT(c.error == SE::canceled && !c.mayExist);
		}
		// timeout after the document was printed: the document wins over the kill
		{
			SA a;
			a.setScriptsRoot(f.root);
			a.setTimeoutMs(1500);
			Result r = a.runLicenseSync("add", "addhang", { "--seats", "1" });
			TEST_ASSERT(r.ok() && r.doc.value("hash").toString() == want);
		}
		// timeout without any answer: the UI is told the license may exist
		{
			SA a;
			a.setScriptsRoot(f.root);
			a.setTimeoutMs(800);
			Result r = a.runLicenseSync("add", "addsilent", { "--seats", "1" });
			TEST_ASSERT(r.error == SE::timeout && r.mayExist && r.message.contains("server-only row"));
			Result g = a.runLicenseSync("add", "garbage", { "--seats", "1" });
			TEST_ASSERT(g.error == SE::badOutput && g.mayExist);
			Result l = a.runLicenseSync("list", "garbage", {});
			TEST_ASSERT(l.error == SE::badOutput && !l.mayExist);
			Result n = a.runLicenseSync("add", "addrefused", { "--seats", "1" });
			TEST_ASSERT(n.error == SE::badArgument && !n.mayExist);
		}
		// destroying the object while an add runs: the answer is still delivered
		{
			std::unique_ptr<SA> a(new SA);
			a->setScriptsRoot(f.root);
			Result got;
			bool seen = false;
			a->runLicense("add", "addslow", { "--seats", "1" });
			QObject::connect(a.get(), &SA::finished, [&](quint64, const Result& x) {
				got = x;
				seen = true;
			});
			a.reset();
			TEST_ASSERT(seen && got.ok() && got.doc.value("hash").toString() == want);
		}
	}

	// The option lists of the builders go through the real parse() and plan() of license.mjs (no wrangler).
	TEST_FUNCTION(buildersMatchTheScript)
	{
		TEST_START;
		using namespace LicenseTool;
		if (!haveNode())
			return;
		const QString root = SA::findScriptsRoot(QCoreApplication::applicationDirPath());
		if (root.isEmpty())
		{
			std::cout << "TST_ServerAdmin::buildersMatchTheScript SKIPPED (server/cloudflare not found)\n";
			return;
		}
		ProjectDocument d;
		for (const char* k : { "note", "other" })
		{
			Property p;
			p.key = k;
			addProperty(d, p);
		}
		OnlineIssue full;
		full.seats = 3;
		full.validFrom = "2030-01-01";
		full.validUntil = "2031-06-30";
		full.values["note"] = "a \"b\" 'c' \\ d";
		LicenseRecord rec;
		rec.hash = QString(64, 'a');
		rec.kind = "online";
		rec.seats = 2;
		rec.validUntil = "2031-06-30T23:59:59";
		rec.values["note"] = "x";
		const QString h(64, 'a');
		QList<OnlineCall> calls = { callSnapshot(), callActivations(h), callAdd(d, OnlineIssue()), callAdd(d, full), callRestore(rec),
									callBlock(h, true), callBlock(h, false), callSeats(h, 5), callValidity(h, "", "2030-01-01"),
									callValidity(h, "2030-01-01", ""), callData(d, h, { { "note", "z" } }, { "other" }), callData(d, "", {}, { "note", "other" }),
									callData(d, "", { { "note", "z" } }, {}), callFree(h, ""), callFree(h, QString(64, 'b')), callDelete(h) };
		QJsonArray list;
		for (const OnlineCall& c : calls)
		{
			TEST_ASSERT_M(c.ok, c.command.toStdString() + ": " + c.error.toStdString());
			QJsonArray argv;
			argv.append(c.command);
			argv.append("--instance");
			argv.append("contract-test");
			argv.append("--json");
			for (const QString& o : c.options)
				argv.append(o);
			list.append(argv);
		}
		QTemporaryDir t;
		Fake::write(t.path() + "/cases.json", QJsonDocument(list).toJson());
		Fake::write(t.path() + "/check.mjs", R"JS(
import { readFileSync } from 'node:fs';
import { pathToFileURL } from 'node:url';
const mod = await import(pathToFileURL(process.argv[2]).href);
const cases = JSON.parse(readFileSync(process.argv[3], 'utf8'));
const out = [];
for (const argv of cases) {
  try {
    const p = mod.parse(argv);
    const plan = mod.plan(p.positionals[0], p.values);
    out.push({ command: argv[0], ok: typeof plan.sql === 'string' && plan.sql.length > 0 && p.positionals.length === 1 });
  } catch (e) { out.push({ command: argv[0], ok: false, error: String(e.message) }); }
}
console.log(JSON.stringify(out));
)JS");
		QProcess proc;
		proc.setWorkingDirectory(root);
		proc.start(QStandardPaths::findExecutable("node"), { t.path() + "/check.mjs", root + "/scripts/license.mjs", t.path() + "/cases.json" });
		TEST_ASSERT(proc.waitForFinished(30000) && proc.exitCode() == 0);
		const QJsonArray res = QJsonDocument::fromJson(proc.readAllStandardOutput()).array();
		TEST_ASSERT_M(res.size() == calls.size(), proc.readAllStandardError().toStdString());
		for (const QJsonValue& v : res)
			TEST_ASSERT_M(v.toObject().value("ok").toBool(), (v.toObject().value("command").toString() + ": " + v.toObject().value("error").toString()).toStdString());
	}

	// ServerAdmin + OnlineOps: add through the fake script, id stored only in the document
	TEST_FUNCTION(addThroughFakeScript)
	{
		TEST_START;
		if (!haveNode())
			return;
		using namespace LicenseTool;
		Fake f;
		SA a;
		a.setScriptsRoot(f.root);
		ProjectDocument doc = ProjectDocument();
		OnlineIssue issue;
		issue.seats = 2;
		issue.validUntil = "2099-01-31";
		OnlineCall call = callAdd(doc, issue);
		TEST_ASSERT(call.ok);
		// instance name selects the fake behaviour
		Result ok = a.runLicenseSync(call.command, "addok", call.options);
		AddOutcome o = applyAdd(doc, issue, ok);
		TEST_ASSERT(o.ok && doc.licenses.size() == 1 && doc.licenses[0].licenseId == kId() && doc.licenses[0].onServer);
		TEST_ASSERT(ok.log.isEmpty() || !ok.log.contains(kId()));
		// a failed add that carries id and hash becomes pending, a later snapshot decides
		ProjectDocument d2 = ProjectDocument();
		Result fail = a.runLicenseSync(call.command, "addfail", call.options);
		TEST_ASSERT(fail.error == SE::wranglerFailed && !fail.failedId.isEmpty());
		AddOutcome p = applyAdd(d2, issue, fail);
		TEST_ASSERT(!p.ok && p.pending && d2.licenses.size() == 1 && d2.licenses[0].pending && !d2.licenses[0].onServer);
		// a failure without id changes nothing
		ProjectDocument d3 = ProjectDocument();
		AddOutcome n = applyAdd(d3, issue, a.runLicenseSync(call.command, "addrefused", call.options));
		TEST_ASSERT(!n.ok && !n.pending && d3.licenses.isEmpty());
		// id and hash that do not belong together are not stored
		AddOutcome b = applyAdd(d3, issue, a.runLicenseSync(call.command, "addfailbad", call.options));
		TEST_ASSERT(!b.ok && !b.pending && d3.licenses.isEmpty());
	}

	// ---- Live test: only with LM_LIVE_INSTANCE (run by the PM, needs a Cloudflare login) ------------------

	struct LiveCleanup
	{
		SA* admin = nullptr;
		QString instance, hash;
		~LiveCleanup()
		{
			if (!hash.isEmpty())
				admin->runLicenseSync("delete", instance, { "--hash", hash });   // also after a failed step; not_found is fine
		}
	};

	static Result wait(SA& a, quint64 id, QStringList* lines = nullptr)
	{
		Result r;
		QEventLoop loop;
		QObject::connect(&a, &SA::progress, &loop, [&](quint64 j, const QString& l) {
			if (j == id && lines)
				lines->append(l);
		});
		QObject::connect(&a, &SA::finished, &loop, [&](quint64 j, const Result& x) {
			if (j == id)
			{
				r = x;
				loop.quit();
			}
		});
		loop.exec();
		return r;
	}

	static QStringList argsOf(const Result& r)
	{
		QStringList out;
		for (const QJsonValue& v : r.doc.value("args").toArray())
			out << v.toString();
		return out;
	}

	// backup.mjs export / import through a fake script: arguments, refusal codes, no cancel of an import
	TEST_FUNCTION(backupJobs)
	{
		TEST_START;
		if (!haveNode())
			return;
		Fake f;
		Fake::write(f.root + "/scripts/backup.mjs", R"JS(
const a = process.argv.slice(2);
const inst = a[a.indexOf('--instance') + 1];
const out = (o) => console.log(JSON.stringify(o));
if (inst === 'full' && !a.includes('--replace')) { out({ ok: false, error: 'not_empty', message: 'the target database is not empty (licenses: 2)', rows: { licenses: 2 } }); process.exitCode = 1; }
else if (inst === 'oldschema') { out({ ok: false, error: 'schema_mismatch', message: 'columns differ' }); process.exitCode = 1; }
else out({ ok: true, args: a, instance: inst, rows: { licenses: 1, activations: 0, releases: 0 } });
)JS");
		SA a;
		a.setScriptsRoot(f.root);
		Result e = wait(a, a.runBackupExport("my-app", f.root + "/dump.sql"));
		TEST_ASSERT_M(e.ok(), e.message.toStdString());
		const QStringList wantExport = { "export", "--instance", "my-app", "--out", QDir::toNativeSeparators(f.root + "/dump.sql"), "--json" };
		TEST_ASSERT(argsOf(e) == wantExport);
		quint64 id = a.runBackupImport("my-app", f.root + "/dump.sql", false);
		TEST_ASSERT(!a.cancel(id));   // a half-finished import must not be killed
		Result i = wait(a, id);
		TEST_ASSERT(i.ok() && argsOf(i) == QStringList({ "import", "--instance", "my-app", "--in", QDir::toNativeSeparators(f.root + "/dump.sql"), "--json" }));
		TEST_ASSERT(argsOf(wait(a, a.runBackupImport("my-app", "x.sql", true))).contains("--replace"));
		TEST_ASSERT(wait(a, a.runBackupImport("full", "x.sql", false)).error == SE::notEmpty);
		Result r = wait(a, a.runBackupImport("full", "x.sql", true));
		TEST_ASSERT(r.ok());
		TEST_ASSERT(wait(a, a.runBackupImport("oldschema", "x.sql", false)).error == SE::schemaMismatch);
		TEST_ASSERT(wait(a, a.runBackupExport("a b", "x.sql")).error == SE::badArgument);
		TEST_ASSERT(wait(a, a.runBackupImport("-x;", "x.sql", false)).error == SE::badArgument);
		TEST_ASSERT(LicenseTool::serverErrorName(SE::notEmpty) == "not_empty" && LicenseTool::serverErrorName(SE::schemaMismatch) == "schema_mismatch");
	}

	TEST_FUNCTION(setupLoginDelete)
	{
		TEST_START;
		if (!haveNode())
			return;
		Fake f;
		SA a;
		a.setScriptsRoot(f.root);
		const QString pem = "-----BEGIN PRIVATE KEY-----\nMC4CAQAwBQYDK2VwBCIEIFAKEKEYFAKEKEYFAKEKEYFAKEKEYFAKEKEY\n-----END PRIVATE KEY-----\n";
		const QString hex(64, 'a');
		QStringList lines;
		quint64 id = a.runSetup("my-app", 30, 5, pem, hex);
		TEST_ASSERT(!a.cancel(id));   // not cancelable once started
		Result r = wait(a, id, &lines);
		TEST_ASSERT_M(r.ok(), r.message.toStdString());
		const QStringList want = { "--name", "my-app", "--yes", "--no-test-license", "--keys-env", "--json", "--lease-days", "30", "--max-releases", "5" };
		TEST_ASSERT(argsOf(r) == want);
		for (const QString& arg : argsOf(r))
			TEST_ASSERT(!arg.contains("PRIVATE") && arg != hex);   // the keys are not in the arguments
		TEST_ASSERT(r.doc.value("pemLen").toInt() == pem.size() && r.doc.value("pemHead").toString() == "-----BEGIN " &&
					r.doc.value("hexLen").toInt() == 64);   // the child got them in its environment
		TEST_ASSERT(r.doc.value("url").toString() == "https://my-app.fake.workers.dev" && r.doc.value("databaseId").toString() == "db-1");
		TEST_ASSERT(lines == QStringList({ "step one", "step two", "partial" }));   // colour codes removed, last line without line break kept
		TEST_ASSERT(r.log.contains("step one"));
		// keep the configured values
		TEST_ASSERT(argsOf(wait(a, a.runSetup("my-app", 0, -1, pem, hex))) == QStringList({ "--name", "my-app", "--yes", "--no-test-license", "--keys-env", "--json" }));
		// the request log cap (LM-62): 0 = off is passed, -1 keeps the configured value
		TEST_ASSERT(argsOf(wait(a, a.runSetup("my-app", 0, -1, pem, hex, 0))) == QStringList({ "--name", "my-app", "--yes", "--no-test-license", "--keys-env", "--json", "--log-max-rows", "0" }));
		// a script that echoed the key: removed from the progress lines and the log
		lines.clear();
		Result leak = wait(a, a.runSetup("leak", -1, -1, pem, hex), &lines);
		TEST_ASSERT(leak.ok() && !leak.log.contains(hex) && leak.log.contains("[removed]"));
		for (const QString& l : lines)
			TEST_ASSERT(!l.contains(hex));
		// a key split across two stderr chunks is still removed from the progress lines and the log
		lines.clear();
		Result split = wait(a, a.runSetup("split", -1, -1, pem, hex), &lines);
		TEST_ASSERT(split.ok() && !split.log.contains(hex) && !split.log.contains(hex.left(30)));
		for (const QString& l : lines)
			TEST_ASSERT(!l.contains(hex) && !l.contains(hex.left(30)));
		TEST_ASSERT(lines.join("\n").contains("[removed]"));
		// an over-long line is not shown at all (no cut in the middle), the next line is
		lines.clear();
		Result longLine = wait(a, a.runSetup("longline", -1, -1, pem, hex), &lines);
		TEST_ASSERT(longLine.ok() && !longLine.log.contains(hex));
		for (const QString& l : lines)
			TEST_ASSERT(!l.contains(hex) && !l.contains("aaaa") && l.size() <= 500);
		TEST_ASSERT(lines.contains("after"));
		// the message and the document values are cleaned too, the URL stays
		Result lm = wait(a, a.runSetup("leakmsg", -1, -1, pem, hex));
		TEST_ASSERT(lm.error == SE::wranglerFailed && !lm.message.contains(hex) && lm.message.contains("[removed]"));
		Result ld = wait(a, a.runSetup("leakdoc", -1, -1, pem, hex));
		TEST_ASSERT(ld.ok() && !QJsonDocument(ld.doc).toJson().contains(hex.toUtf8()) && ld.doc.value("url").toString().startsWith("https://x.workers.dev/"));
		TEST_ASSERT(ld.doc.value("databaseId").toString() == "k=[removed]");
		// a login can be canceled (its tree is killed), set up cannot
		{
			const quint64 lid = a.runLogin("hang");
			QTimer::singleShot(400, &a, [&a, lid]() { a.cancel(lid); });
			TEST_ASSERT(wait(a, lid).error == SE::canceled);
		}
		// refused before anything starts, without echoing the values
		Result bad = wait(a, a.runSetup("my-app", -1, -1, "not a key SECRETVALUE", hex));
		TEST_ASSERT(bad.error == SE::badArgument && !bad.message.contains("SECRETVALUE"));
		TEST_ASSERT(wait(a, a.runSetup("my-app", -1, -1, pem, "abc")).error == SE::badArgument);
		TEST_ASSERT(wait(a, a.runSetup("my-app", 400, -1, pem, hex)).error == SE::badArgument);
		TEST_ASSERT(wait(a, a.runSetup("my-app", -1, 101, pem, hex)).error == SE::badArgument);
		TEST_ASSERT(wait(a, a.runSetup("Bad Name", -1, -1, pem, hex)).error == SE::badArgument);
		Result fail = wait(a, a.runSetup("setupfail", -1, -1, pem, hex));
		TEST_ASSERT(fail.error == SE::wranglerFailed && fail.message.contains("subdomain"));
		// delete and login
		Result del = wait(a, a.runDelete("my-app"));
		TEST_ASSERT(del.ok() && argsOf(del) == QStringList({ "--delete", "--name", "my-app", "--yes", "--json" }));
		TEST_ASSERT(wait(a, a.runDelete("a b")).error == SE::badArgument);
		Result login = wait(a, a.runLogin("my-app"));
		TEST_ASSERT(login.ok() && argsOf(login) == QStringList({ "--login", "--json", "--name", "my-app" }));
		TEST_ASSERT(argsOf(wait(a, a.runLogin())) == QStringList({ "--login", "--json" }));
		// the child of any other job never gets the tool's key variables
		qputenv("LM_SIGNING_KEY_PEM", "tool-secret-pem");
		Result other = run(f, "echo");
		qunsetenv("LM_SIGNING_KEY_PEM");
		TEST_ASSERT(other.ok() && other.doc.value("pem").isNull());
	}

	TEST_FUNCTION(connectionTestRules)
	{
		TEST_START;
		using R = LicenseManager::LicenseServer::Result;
		using namespace LicenseTool;
		ConnectionResult ok = interpretLeaseResult(R::unknownLicense, 123);
		TEST_ASSERT(ok.ok && ok.milliseconds == 123 && ok.text.contains("123 ms") && ok.text.contains("unknown_license"));
		for (R bad : { R::unreachable, R::badRequest, R::ok, R::revoked, R::badResponse })
			TEST_ASSERT(!interpretLeaseResult(bad, 5).ok);
		const QString id = randomUnknownLicenseId();
		TEST_ASSERT(id.size() == 25 && QRegularExpression("^[23456789ABCDEFGHJKLMNPQRSTUVWXYZ]{25}$").match(id).hasMatch());
		TEST_ASSERT(randomUnknownLicenseId() != id);
		// a URL that is not https is refused by the client before anything is sent
		TEST_ASSERT(!runConnectionTest("http://example.invalid", "x", 1000).ok);
	}

	TEST_FUNCTION(liveInstance)
	{
		TEST_START;
		using namespace LicenseTool;
		const QString inst = qEnvironmentVariable("LM_LIVE_INSTANCE");
		if (inst.isEmpty())
		{
			std::cout << "TST_ServerAdmin::liveInstance SKIPPED (set LM_LIVE_INSTANCE to run it against a test instance)\n";
			return;
		}
		SA admin;
		admin.setScriptsRoot(SA::findScriptsRoot(QCoreApplication::applicationDirPath()));   // explicit: the live test confirms the folder
		Result st = admin.runStatusSync(inst);
		TEST_ASSERT_M(st.ok(), st.message.toStdString());
		TEST_ASSERT(st.doc.value("loggedIn").toBool() && st.doc.value("instanceConfig").toBool());
		if (!st.ok() || !st.doc.value("loggedIn").toBool())
			return;

		ProjectDocument doc = ProjectDocument();
		for (const char* k : { "test.flag", "test.other" })
		{
			Property pr;
			pr.key = k;
			addProperty(doc, pr);
		}
		LiveCleanup cleanup;
		cleanup.admin = &admin;
		cleanup.instance = inst;

		OnlineIssue issue;
		issue.seats = 2;
		issue.validUntil = QDate::currentDate().addMonths(1).toString(Qt::ISODate);
		issue.values["test.flag"] = "1";
		OnlineCall add = callAdd(doc, issue);
		TEST_ASSERT(add.ok);
		Result ar = admin.runLicenseSync(add.command, inst, add.options);
		AddOutcome ao = applyAdd(doc, issue, ar);
		{
			static const QRegularExpression hex(QRegularExpression::anchoredPattern("[0-9a-f]{64}"));
			const QString hh = ar.ok() ? ar.doc.value("hash").toString() : ar.failedHash;
			cleanup.hash = hex.match(hh).hasMatch() ? hh : QString();   // also set for a failed add that may have created it
		}
		TEST_ASSERT_M(ao.ok, ar.message.toStdString());
		if (!ao.ok)
			return;
		const QString hash = ao.hash;

		auto snap = [&](ServerSnapshot& s) {
			Result r = admin.runLicenseSync("snapshot", inst, {});
			QString err;
			return r.ok() && parseSnapshot(r.doc, s, &err, r.startedAt);
		};
		QStringList errs;   // lambdas cannot use the assert macros (they return from the test function)
		auto step = [&](const OnlineCall& c) {
			Result r = c.ok ? admin.runLicenseSync(c.command, inst, c.options) : Result();
			if (!c.ok || !r.ok())
				errs << c.command + ": " + c.error + r.message;
			return r;
		};
		ServerSnapshot s;
		TEST_ASSERT(snap(s));
		int i = s.indexOf(hash);
		TEST_ASSERT(i >= 0);
		if (i < 0)
			return;
		TEST_ASSERT(s.licenses[i].seats == 2 && s.licenses[i].data.value("test.flag") == "1" && !s.licenses[i].revoked);
		TEST_ASSERT(s.licenses[i].validUntil == issue.validUntil + "T23:59:59");
		TEST_ASSERT(applySnapshot(doc, s).linked >= 1);

		step(callSeats(hash, 3));
		applySeats(doc, hash, 3);
		step(callValidity(hash, "", QDate::currentDate().addMonths(2).toString(Qt::ISODate)));
		step(callData(doc, hash, { { "test.flag", "0" }, { "test.other", "x" } }, {}));
		step(callData(doc, hash, {}, { "test.other" }));
		step(callBlock(hash, true));
		applyBlock(doc, hash, true);
		TEST_ASSERT(snap(s) && s.indexOf(hash) >= 0);
		i = s.indexOf(hash);
		if (i >= 0)
		{
			TEST_ASSERT(s.licenses[i].seats == 3 && s.licenses[i].revoked);
			TEST_ASSERT(s.licenses[i].data.value("test.flag") == "0" && !s.licenses[i].data.contains("test.other"));
			TEST_ASSERT(s.licenses[i].validUntil.startsWith(QDate::currentDate().addMonths(2).toString(Qt::ISODate)));
		}
		step(callBlock(hash, false));
		TEST_ASSERT_M(errs.isEmpty(), errs.join("; ").toStdString());
		Result act = step(callActivations(hash));
		ServerSnapshot as;
		QString err;
		TEST_ASSERT(parseActivations(act.doc, as, &err, act.startedAt) && as.activations.isEmpty());
		Result fr = step(callFree(hash, QString()));
		TEST_ASSERT(fr.doc.value("freed").toInt(-1) == 0);
		Result del = step(callDelete(hash));
		TEST_ASSERT(del.doc.value("deleted").toInt() == 1);
		if (del.ok())
			cleanup.hash.clear();   // otherwise the guard tries again
		TEST_ASSERT_M(errs.isEmpty(), errs.join("; ").toStdString());
		TEST_ASSERT(snap(s) && s.indexOf(hash) < 0);
		Result gone = admin.runLicenseSync("revoke", inst, { "--hash", hash });
		TEST_ASSERT(gone.error == SE::notFound);
	}
};

TEST_INSTANTIATE(TST_ServerAdmin);

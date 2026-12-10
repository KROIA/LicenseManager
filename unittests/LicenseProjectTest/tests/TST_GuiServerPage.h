#pragma once

#include "TST_GuiSupport.h"
#include "OnlineAdmin.h"
#include "ServerPage.h"
#include "ProjectStore.h"

#include <QEventLoop>
#include <QFile>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include "AppSettingsImpl.h"

/*
    GUI test of the Server page's backup controls: present for an online project, off for an offline one,
    and the "Last server backup" line follows the document. The jobs themselves are tested through ServerAdmin.
*/

class TST_GuiServerPage : public UnitTest::Test
{
	TEST_CLASS(TST_GuiServerPage)
public:
	TST_GuiServerPage()
		: Test("TST_GuiServerPage")
	{
		ADD_TEST(TST_GuiServerPage::backupControls);
		ADD_TEST(TST_GuiServerPage::safetyExportBeforeReplace);
		ADD_TEST(TST_GuiServerPage::deploySetsProtocol2);
	}

private:
	// Fake backup.mjs: appends one line per call to calls.log; the export of "noexport" fails, the export writes a dump.
	static void write(const QString& path, const QByteArray& text)
	{
		QDir().mkpath(QFileInfo(path).absolutePath());
		QFile f(path);
		f.open(QIODevice::WriteOnly);
		f.write(text);
	}

	TEST_FUNCTION(safetyExportBeforeReplace)
	{
		TEST_START;
		using namespace GuiTest;
		if (QStandardPaths::findExecutable("node").isEmpty())
			return;   // like the ServerAdmin fake script tests
		QTemporaryDir root;
		write(root.filePath("scripts/backup.mjs"), R"JS(
import { appendFileSync, writeFileSync } from 'node:fs';
import { dirname, join } from 'node:path';
const a = process.argv.slice(2);
const inst = a[a.indexOf('--instance') + 1];
appendFileSync(join(dirname(process.argv[1]), 'calls.log'), a[0] + (a.includes('--replace') ? ' replace' : '') + ' ' + inst + '\n');
if (a[0] === 'export' && inst === 'noexport') { console.log(JSON.stringify({ ok: false, error: 'wrangler_failed', message: 'cannot export' })); process.exitCode = 1; }
else { if (a[0] === 'export') writeFileSync(a[a.indexOf('--out') + 1], 'INSERT INTO "releases" ("license_hash","released_at") VALUES(\'h\',\'r\');'); console.log(JSON.stringify({ ok: true, rows: {} })); }
)JS");
		write(root.filePath("node_modules/wrangler/bin/wrangler.js"), "");
		write(root.filePath("package-lock.json"), "{}");
		write(root.filePath("node_modules/.lm-lock.sha256"), "44136fa355b3678a1146ad16f7e8649e94fb4fc21fe77e8310c060f61caaff8a");
		write(root.filePath("scripts/license.mjs"), "");
		write(root.filePath("scripts/setup.mjs"), "");
		Project p(baseDoc(true));
		TEST_ASSERT(p.ok);
		Preferences prefs;
		prefs.persistent = false;
		prefs.scriptsRoot = root.path();
		OnlineAdmin admin(&p.session, &prefs);
		QTemporaryDir out;
		const QString dump = out.filePath("dump.sql");
		write(dump, "INSERT INTO \"releases\" (\"license_hash\",\"released_at\") VALUES('x','y');");
		std::shared_ptr<QTemporaryDir> tmp;   // the temp folder OnlineAdmin works in
		auto runIt = [&](const QString& inst, const QString& safety) {
			LicenseTool::ScriptResult res;
			tmp = std::make_shared<QTemporaryDir>();
			QEventLoop loop;
			const bool started = admin.runSafeReplace(nullptr, inst, dump, safety, tmp, [&](const LicenseTool::ScriptResult& r) { res = r; loop.quit(); });
			if (started)
				loop.exec();
			return res;
		};
		auto calls = [&]() { QFile f(root.filePath("scripts/calls.log")); return f.open(QIODevice::ReadOnly) ? QString(f.readAll()).split('\n', Qt::SkipEmptyParts) : QStringList(); };

		const QString safety = out.filePath("my-app-before-restore-x.lmserverbackup");
		LicenseTool::ScriptResult ok = runIt("my-app", safety);
		TEST_ASSERT_M(ok.ok(), ok.message.toStdString());
		TEST_ASSERT(calls() == QStringList({ "export my-app", "import replace my-app" }));   // the export comes first
		QFile sf(safety);
		TEST_ASSERT(sf.open(QIODevice::ReadOnly));
		QByteArray plain;
		TEST_ASSERT(LicenseTool::ProjectStore::decryptBlob(LicenseTool::ProjectStore::serverBackupMagic(), sf.readAll(), "gui-test-password", plain) == LicenseTool::ProjectStore::Error::none);
		QJsonObject header;
		QByteArray sql;
		TEST_ASSERT(LicenseTool::ProjectStore::splitServerBackup(plain, header, sql) && sql.contains("INSERT INTO"));
		TEST_ASSERT(header.value("project").toString() == p.doc().id && header.value("instance").toString() == "my-app");
		TEST_ASSERT(QDir(out.path()).entryList(QDir::Files).size() == 2);   // dump and the safety file
		TEST_ASSERT(tmp->isValid() && !QFile::exists(tmp->filePath("safety.sql")));   // no plain SQL left in the working folder

		// a failed safety export: no import
		QFile::remove(root.filePath("scripts/calls.log"));
		LicenseTool::ScriptResult bad = runIt("noexport", out.filePath("never.lmserverbackup"));
		TEST_ASSERT(!bad.ok() && bad.message.contains("nothing was replaced"));
		TEST_ASSERT(calls() == QStringList({ "export noexport" }) && !QFile::exists(out.filePath("never.lmserverbackup")));
	}

	// LM-53: a successful deploy marks the project's server as protocol 2 (it knows PC lists)
	TEST_FUNCTION(deploySetsProtocol2)
	{
		TEST_START;
		using namespace GuiTest;
		if (QStandardPaths::findExecutable("node").isEmpty())
			return;
		QTemporaryDir root;
		write(root.filePath("scripts/setup.mjs"), "console.log(JSON.stringify({ ok: true, url: 'https://t.example.workers.dev' }));\n");
		write(root.filePath("scripts/backup.mjs"), "");
		write(root.filePath("scripts/license.mjs"), "");
		write(root.filePath("package.json"), "{}");
		write(root.filePath("node_modules/wrangler/bin/wrangler.js"), "");
		write(root.filePath("package-lock.json"), "{}");
		write(root.filePath("node_modules/.lm-lock.sha256"), "44136fa355b3678a1146ad16f7e8649e94fb4fc21fe77e8310c060f61caaff8a");
		Doc d = baseDoc(true);
		d.serverDeployedAt = "2026-01-01T00:00:00";   // not the first deploy: no status needed first
		Project p(d);
		TEST_ASSERT(p.ok && p.doc().serverProtocol == 1);
		Preferences prefs;
		prefs.persistent = false;
		prefs.scriptsRoot = root.path();
		OnlineAdmin admin(&p.session, &prefs);
		ServerPage page(&p.session, &admin);
		TEST_ASSERT(present(page));
		QPushButton* setup = nullptr;
		for (QPushButton* b : page.findChildren<QPushButton*>())
			if (b->text().startsWith("Set up"))
				setup = b;
		TEST_ASSERT(setup);
		QString title, boxText;
		answerNextMessageBox(&title, &boxText, "Deploy");
		TEST_ASSERT(G::click(setup));
		QEventLoop loop;
		QTimer poll, limit;
		QObject::connect(&poll, &QTimer::timeout, [&]() { if (p.doc().serverProtocol == 2) loop.quit(); });
		QObject::connect(&limit, &QTimer::timeout, &loop, &QEventLoop::quit);
		poll.start(100);
		limit.start(20000);
		loop.exec();
		TEST_ASSERT_M(p.doc().serverProtocol == 2, ("the deploy did not finish: " + boxText).toStdString());
		TEST_ASSERT(p.doc().serverUrl == "https://t.example.workers.dev");
		(void)title;
	}

	TEST_FUNCTION(backupControls)
	{
		TEST_START;
		using namespace GuiTest;
		for (bool online : { true, false })
		{
			Project p(baseDoc(online));
			TEST_ASSERT(p.ok);
			Preferences prefs;
			prefs.persistent = false;   // never read or write the user's settings
			OnlineAdmin admin(&p.session, &prefs);
			ServerPage page(&p.session, &admin);
			TEST_ASSERT(present(page));
			QPushButton* backup = get<QPushButton>(&page, "serverBackup");
			QPushButton* restore = get<QPushButton>(&page, "serverRestore");
			TEST_ASSERT(backup && restore && backup->text() == "Download server backup..." && restore->text() == "Restore server backup...");
			TEST_ASSERT(backup->isEnabled() == online && restore->isEnabled() == online);
			TEST_ASSERT(text(&page, "serverLastBackup") == "never");
			p.doc().lastServerBackup = "2026-12-10T10:30:00";
			p.session.markChanged();
			TEST_ASSERT(text(&page, "serverLastBackup") == "2026-12-10 10:30:00 UTC");
		}
	}
};

TEST_INSTANTIATE(TST_GuiServerPage);

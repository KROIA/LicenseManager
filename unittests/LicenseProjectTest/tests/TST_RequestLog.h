#pragma once

#include "UnitTest.h"
#include "ProjectModel.h"
#include "ProjectStore.h"
#include "RequestLog.h"
#include "Session.h"
#include <QFile>
#include <QJsonDocument>
#include <QTemporaryDir>

/* Request log of the server (LM-62): gap detection, clear only after a successful save, the stored file, the project field. */

class TST_RequestLog : public UnitTest::Test
{
	TEST_CLASS(TST_RequestLog)
public:
	TST_RequestLog()
		: Test("TST_RequestLog")
	{
		ADD_TEST(TST_RequestLog::gaps);
		ADD_TEST(TST_RequestLog::clearOnlyAfterSave);
		ADD_TEST(TST_RequestLog::serverReset);
		ADD_TEST(TST_RequestLog::rotateAndPassword);
		ADD_TEST(TST_RequestLog::storedFile);
		ADD_TEST(TST_RequestLog::projectField);
		ADD_TEST(TST_RequestLog::summary);
	}

private:
	using Log = LicenseTool::RequestLog;
	using Row = LicenseTool::LogRow;

	static QList<Row> rows(int from, int to)
	{
		QList<Row> out;
		for (int i = from; i <= to; ++i)
			out.append({ i, "2026-12-11T10:00:00", QString(64, 'a'), QString(64, 'b'), "lease", "ok" });
		return out;
	}

	TEST_FUNCTION(gaps)
	{
		TEST_START;
		TEST_ASSERT(Log::lostBefore(0, 1) == 0);      // first download, nothing trimmed
		TEST_ASSERT(Log::lostBefore(0, 5) == 4);      // first download, the cap dropped ids 1..4
		TEST_ASSERT(Log::lostBefore(10, 11) == 0);    // seamless
		TEST_ASSERT(Log::lostBefore(10, 15) == 4);
		TEST_ASSERT(Log::lostBefore(10, 8) == 0);     // a reset server never counts negative
		Log log;
		TEST_ASSERT(log.append(rows(5, 6), [](const Log&) { return true; }).lost == 0);   // nothing stored before: no warning (fresh copy)
		log.clear();
		TEST_ASSERT(log.append(rows(1, 3), [](const Log&) { return true; }).lost == 0);
		Log::Batch b = log.append(rows(8, 9), [](const Log&) { return true; });
		TEST_ASSERT(b.saved && b.lost == 4 && b.clearUpto == 9 && log.lastId() == 9);
	}

	TEST_FUNCTION(clearOnlyAfterSave)
	{
		TEST_START;
		Log log;
		int saves = 0;
		Log::Batch failed = log.append(rows(1, 3), [&saves](const Log&) { ++saves; return false; });
		TEST_ASSERT(saves == 1 && !failed.saved && failed.clearUpto == 0);   // no clear call without a saved log
		TEST_ASSERT(log.rows().isEmpty() && log.lastId() == 0);               // rolled back: the next download fetches the same rows again
		Log::Batch ok = log.append(rows(1, 3), [](const Log& l) { return l.rows().size() == 3; });
		TEST_ASSERT(ok.saved && ok.clearUpto == 3);
		// rows already stored are not added twice, and nothing to save means nothing to clear
		int saves2 = 0;
		Log::Batch again = log.append(rows(2, 3), [&saves2](const Log&) { ++saves2; return true; });
		TEST_ASSERT(saves2 == 0 && !again.saved && again.clearUpto == 0 && log.rows().size() == 3);
	}

	TEST_FUNCTION(serverReset)
	{
		TEST_START;
		Log log;
		log.append(rows(1, 500), [](const Log&) { return true; });
		TEST_ASSERT(log.lastServerId() == 500 && log.offset() == 0);
		log.resetServer();   // the server restarted its ids: the next server id 1 is local 501
		TEST_ASSERT(log.lastServerId() == 0 && log.offset() == 500);
		QList<Row> fresh = rows(1, 3);
		for (Row& r : fresh)
			r.id += log.offset();
		Log::Batch b = log.append(fresh, [](const Log&) { return true; });
		TEST_ASSERT(b.saved && b.lost == 0 && log.lastId() == 503 && log.lastServerId() == 3);
		// the offset survives the file
		Log back;
		TEST_ASSERT(back.fromPlain(log.toPlain()) && back.offset() == 500 && back.lastServerId() == 3);
	}

	TEST_FUNCTION(rotateAndPassword)
	{
		TEST_START;
		using Store = LicenseTool::ProjectStore;
		QTemporaryDir dir;
		const QString path = dir.filePath("p.lmproj");
		Session s;
		TEST_ASSERT(s.create(path, Store::newDocument("log-test", true, false), "a long password!") == Store::Error::none);
		Log log;
		QList<Row> many = rows(1, Log::kRotateRows + 5);
		TEST_ASSERT(log.append(many, [&s](Log& l) { return s.saveRequestLog(l); }).saved);
		TEST_ASSERT(QFile::exists(path + ".1.lmlog") && QFile::exists(path + ".lmlog") && log.archived() == Log::kRotateRows + 5);   // past the limit: archived
		TEST_ASSERT(log.append(rows(Log::kRotateRows + 6, Log::kRotateRows + 8), [&s](Log& l) { return s.saveRequestLog(l); }).saved);
		Log back;
		TEST_ASSERT(s.loadRequestLog(back) && back.rows().size() == Log::kRotateRows + 8 && back.archived() == Log::kRotateRows + 5 && back.lastId() == Log::kRotateRows + 8);
		// a crash between the archive and the current file leaves rows in both: they are not read twice
		QFile::copy(path + ".1.lmlog", path + ".2.lmlog");
		TEST_ASSERT(s.loadRequestLog(back) && back.rows().size() == Log::kRotateRows + 8);
		QFile::remove(path + ".2.lmlog");
		// a password change seals every log file again; the log reads with the new key
		TEST_ASSERT(s.changePassword("a long password!", "another long password") == Store::Error::none);
		TEST_ASSERT(!QFile::exists(path + ".lmlog.new") && !QFile::exists(path + ".1.lmlog.new"));
		Log after;
		TEST_ASSERT(s.loadRequestLog(after) && after.rows().size() == Log::kRotateRows + 8);
		s.close();
		Session s2;
		TEST_ASSERT(s2.open(path, "another long password") == Store::Error::none && s2.loadRequestLog(after) && after.lastId() == Log::kRotateRows + 8);
		// a damaged file is not an empty log: loading fails, so the caller never overwrites it
		QFile f(path + ".lmlog");
		TEST_ASSERT(f.open(QIODevice::WriteOnly) && f.write("garbage") > 0);
		f.close();
		TEST_ASSERT(!s2.loadRequestLog(after));
	}

	TEST_FUNCTION(storedFile)
	{
		TEST_START;
		using Store = LicenseTool::ProjectStore;
		QTemporaryDir dir;
		Store s;
		TEST_ASSERT(s.create(dir.filePath("p.lmproj"), Store::newDocument("log-test", true, false), "a long password!") == Store::Error::none);
		Log log;
		log.append(rows(1, 20), [](const Log&) { return true; });
		QByteArray sealed, plain;
		TEST_ASSERT(s.encryptBlob(Log::magic(), log.toPlain(), sealed) == Store::Error::none);
		TEST_ASSERT(!sealed.contains(QByteArray(64, 'b')) && !sealed.contains("lease"));   // hardware ids are never in plain text
		TEST_ASSERT(s.decryptBlobOpen(Log::magic(), sealed, plain) == Store::Error::none);
		Log back;
		TEST_ASSERT(back.fromPlain(plain) && back.rows().size() == 20 && back.lastId() == 20 && back.rows()[4].hardwareId == QString(64, 'b'));
		TEST_ASSERT(s.decryptBlobOpen("LMPROJ", sealed, plain) != Store::Error::none);   // wrong magic
		sealed[sealed.size() / 2] = sealed[sealed.size() / 2] ^ 1;
		TEST_ASSERT(s.decryptBlobOpen(Log::magic(), sealed, plain) != Store::Error::none);   // damaged
		Log bad;
		TEST_ASSERT(!bad.fromPlain("{\"rows\":[[2,\"a\",\"h\",\"w\",\"lease\",\"ok\"],[1,\"a\",\"h\",\"w\",\"lease\",\"ok\"]]}") && bad.rows().isEmpty());   // ids must increase
		// a server answer
		QJsonArray srv;
		srv.append(QJsonObject{ {"id", 7}, {"at", "x"}, {"hash", "h"}, {"hardwareId", ""}, {"endpoint", "status"}, {"result", "unknown_license"} });
		QList<Row> parsed;
		TEST_ASSERT(Log::parseServerRows(srv, parsed) && parsed.size() == 1 && parsed[0].id == 7 && parsed[0].hardwareId.isEmpty());
		srv.append(QJsonObject{ {"id", 7} });
		TEST_ASSERT(!Log::parseServerRows(srv, parsed));
	}

	TEST_FUNCTION(projectField)
	{
		TEST_START;
		using Doc = LicenseTool::ProjectDocument;
		Doc d = LicenseTool::ProjectStore::newDocument("p", true, false);
		TEST_ASSERT(d.requestLogMaxRows == 100000);
		QJsonObject j = d.toJson();
		TEST_ASSERT(!j.value("server").toObject().contains("requestLogMaxRows"));   // the default is not written: older tools still read the file
		Doc back;
		TEST_ASSERT(Doc::fromJson(j, back) && back.requestLogMaxRows == 100000);    // a project without the field loads with the default
		d.requestLogMaxRows = 0;
		TEST_ASSERT(Doc::fromJson(d.toJson(), back) && back.requestLogMaxRows == 0);
		d.requestLogMaxRows = 5000;
		TEST_ASSERT(Doc::fromJson(d.toJson(), back) && back.requestLogMaxRows == 5000);
	}

	TEST_FUNCTION(summary)
	{
		TEST_START;
		QList<Row> r = rows(1, 2);
		r.append({ 3, "2026-12-12T10:00:00", QString(64, 'a'), QString(64, 'c'), "lease", "no_seats" });
		r.append({ 4, "2026-12-12T11:00:00", QString(64, 'a'), "", "status", "not_listed" });
		const auto sums = LicenseTool::summarize(r);
		const LicenseTool::LogSummary s = sums.value(QString(64, 'a'));
		TEST_ASSERT(s.requests == 4 && s.hardware.size() == 2 && s.noSeats == 1 && s.notListed == 1 && s.lastAt == "2026-12-12T11:00:00");
	}
};

TEST_INSTANTIATE(TST_RequestLog);

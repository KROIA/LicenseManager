#pragma once

#include "UnitTest.h"
#include "FileCheckReport.h"
#include "OnlineOps.h"
#include "OverviewOps.h"
#include "ProjectOps.h"
#include <QCryptographicHash>
#include <QFile>
#include <QTemporaryDir>

/* Overview, expiry list, backup reminder, verdicts, developer customer, history wording, file check report. */

class TST_OverviewOps : public UnitTest::Test
{
	TEST_CLASS(TST_OverviewOps)
public:
	TST_OverviewOps()
		: Test("TST_OverviewOps")
	{
		ADD_TEST(TST_OverviewOps::backupReminder);
		ADD_TEST(TST_OverviewOps::serverBackupReminder);
		ADD_TEST(TST_OverviewOps::countsAttentionExpiry);
		ADD_TEST(TST_OverviewOps::verdicts);
		ADD_TEST(TST_OverviewOps::developerCustomer);
		ADD_TEST(TST_OverviewOps::historyWording);
		ADD_TEST(TST_OverviewOps::fileCheckReport);
	}

private:
	using Doc = LicenseTool::ProjectDocument;
	using Rec = LicenseTool::LicenseRecord;

	static QString h(char c) { return QString(64, c); }
	static const char* now() { return "2026-03-15T00:00:00"; }

	static Doc baseDoc()
	{
		Doc d;
		d.name = "T";
		d.created = "2026-01-01T00:00:00";
		d.offlineMode = d.onlineMode = true;
		d.maxReleasesPer30Days = 3;
		LicenseTool::Customer c;
		c.name = "Ada";
		LicenseTool::addCustomer(d, c);
		return d;
	}

	static Rec rec(const Doc& d, const QString& hash, const QString& kind, const QString& until = QString())
	{
		Rec r;
		r.hash = hash;
		r.kind = kind;
		r.validUntil = until;
		r.customerId = d.customers.first().id;
		r.seats = 2;
		r.onServer = kind == "online";
		return r;
	}

	static LicenseTool::ServerLicense srv(const QString& hash, int seats, int inUse, bool revoked = false, const QString& until = QString())
	{
		LicenseTool::ServerLicense s;
		s.hash = hash;
		s.seats = seats;
		s.inUse = inUse;
		s.revoked = revoked;
		s.validUntil = until;
		return s;
	}

	TEST_FUNCTION(backupReminder)
	{
		TEST_START;
		using namespace LicenseTool;
		Doc d = baseDoc();
		int days = 0;
		TEST_ASSERT(!backupOverdue(d, now()));                       // never changed
		d.changedAt = d.created;                                     // a new project counts as changed
		TEST_ASSERT(backupOverdue(d, now(), &days) && days == 73);   // never backed up and created long ago
		d.created = "2026-03-10T00:00:00";
		d.changedAt = d.created;
		TEST_ASSERT(!backupOverdue(d, now()));                       // young project
		d.created = "2026-01-01T00:00:00";
		d.changedAt = "2026-02-01T00:00:00";
		TEST_ASSERT(backupOverdue(d, now(), &days) && days == 73);   // no backup: counted from the creation
		d.lastBackup = "2026-03-01T00:00:00";
		TEST_ASSERT(!backupOverdue(d, now()));                       // recent backup
		d.lastBackup = "2026-01-10T00:00:00";
		d.changedAt = "2026-01-05T00:00:00";
		TEST_ASSERT(!backupOverdue(d, now()));                       // old backup but nothing changed since
		d.changedAt = "2026-02-20T00:00:00";
		TEST_ASSERT(backupOverdue(d, now()));
		// stored in the project and optional when reading (files of earlier versions)
		Doc back;
		QString error;
		TEST_ASSERT_M(Doc::fromJson(d.toJson(), back, &error), error.toStdString());
		TEST_ASSERT(back.changedAt == d.changedAt);
		QJsonObject j = d.toJson();
		QJsonObject project = j.value("project").toObject();
		project.remove("changedAt");
		j.insert("project", project);
		Doc old;
		TEST_ASSERT_M(Doc::fromJson(j, old, &error), error.toStdString());
		TEST_ASSERT(old.changedAt.isEmpty());
	}

	TEST_FUNCTION(serverBackupReminder)
	{
		TEST_START;
		using namespace LicenseTool;
		Doc d = baseDoc();
		auto listed = [&d]() { for (const AttentionItem& a : attentionItems(d, nullptr, false, false, now())) if (a.kind == AttentionItem::serverBackup) return true; return false; };
		int days = 0;
		TEST_ASSERT(!serverBackupOverdue(d, now()) && !listed());              // never deployed from the tool: no server to back up
		d.serverDeployedAt = "2026-02-20T00:00:00";                            // deployed 23 days ago
		TEST_ASSERT(!serverBackupOverdue(d, now()) && !listed());
		d.serverDeployedAt = "2026-01-20T00:00:00";                            // 54 days, no backup yet
		TEST_ASSERT(serverBackupOverdue(d, now(), &days) && days == 54 && listed());
		d.lastServerBackup = "2026-03-01T00:00:00";                            // backed up 14 days ago
		TEST_ASSERT(!serverBackupOverdue(d, now()) && !listed());
		d.lastServerBackup = "2026-01-30T00:00:00";                            // 44 days
		TEST_ASSERT(serverBackupOverdue(d, now(), &days) && days == 44 && listed());
		d.onlineMode = false;                                                  // offline project: no server
		TEST_ASSERT(!serverBackupOverdue(d, now()) && !listed());
	}

	TEST_FUNCTION(countsAttentionExpiry)
	{
		TEST_START;
		using namespace LicenseTool;
		Doc d = baseDoc();
		d.licenses << rec(d, h('1'), "offline", "2026-03-27T23:59:59")   // expiring in 13 days
				   << rec(d, h('a'), "online", "2027-01-01")             // linked, seats full
				   << rec(d, h('b'), "online", "2027-01-01")             // local only
				   << rec(d, h('d'), "online", "2026-04-20T23:59:59");   // linked, blocked on the server, ends in 37 days
		ServerSnapshot s;
		s.readAt = now();
		s.licenses << srv(h('a'), 2, 2, false, "2027-01-01") << srv(h('c'), 5, 1) << srv(h('d'), 3, 0, true, "2026-04-20T23:59:59");
		OverviewCounts c = overviewCounts(d, &s, now());
		TEST_ASSERT(c.customers == 1 && c.offline == 1 && c.online == 4);   // three records and the server-only row
		TEST_ASSERT(c.blocked == 1 && c.expiring == 1);
		TEST_ASSERT(c.seatsKnown && c.seatsUsed == 3 && c.seatsTotal == 10);   // a, c (server only) and d; the local-only license is left out
		TEST_ASSERT(c.linked == 2 && c.serverOnly == 1 && c.localOnly == 1);
		TEST_ASSERT(!overviewCounts(d, nullptr, now()).seatsKnown);

		const QList<AttentionItem> items = attentionItems(d, &s, true, false, now());
		QStringList kinds;
		for (const AttentionItem& a : items)
			kinds << QString::number(a.kind);
		auto has = [&items](AttentionItem::Kind k, const QString& hash = QString()) {
			for (const AttentionItem& a : items)
				if (a.kind == k && (hash.isEmpty() || a.hash == hash))
					return true;
			return false;
		};
		// a blocked license at its seat limit is listed as well (independent of the displayed state)
		s.licenses[2].inUse = 3;
		TEST_ASSERT([&]() { for (const AttentionItem& a : attentionItems(d, &s, true, false, now())) if (a.kind == AttentionItem::seatsFull && a.hash == h('d')) return true; return false; }());
		s.licenses[2].inUse = 0;
		TEST_ASSERT(has(AttentionItem::expiring, h('1')) && has(AttentionItem::seatsFull, h('a')) && has(AttentionItem::localOnly, h('b')) &&
					has(AttentionItem::serverOnly, h('c')) && has(AttentionItem::notLoggedIn));
		TEST_ASSERT(!has(AttentionItem::backup));
		TEST_ASSERT(!attentionItems(d, &s, true, true, now()).isEmpty() && ![&]() {
			for (const AttentionItem& a : attentionItems(d, &s, true, true, now()))
				if (a.kind == AttentionItem::notLoggedIn)
					return true;
			return false;
		}());

		const QList<ExpiryRow> e30 = expiryList(d, &s, 30, now());
		TEST_ASSERT(e30.size() == 1 && e30[0].hash == h('1') && e30[0].daysLeft == 13);
		const QList<ExpiryRow> e60 = expiryList(d, &s, 60, now());
		TEST_ASSERT(e60.size() == 2 && e60[0].daysLeft < e60[1].daysLeft && e60[1].hash == h('d'));
		TEST_ASSERT(suggestedEnd("2026-03-27T23:59:59", now()) == "2027-03-27");
		TEST_ASSERT(suggestedEnd("2025-01-01", now()) == "2027-03-15");   // over: one year from today
		TEST_ASSERT(suggestedEnd("", now()) == "2027-03-15");
	}

	TEST_FUNCTION(verdicts)
	{
		TEST_START;
		using namespace LicenseTool;
		using V = Verdict;
		Doc d = baseDoc();
		Rec blocked = rec(d, h('b'), "online", "2027-01-01");
		blocked.history.append({ "2026-02-02T10:00:00", "blocked", "" });
		d.licenses << rec(d, h('a'), "online", "2027-01-01") << blocked << rec(d, h('e'), "online", "2026-01-01") << rec(d, h('n'), "online", "2027-01-01") << rec(d, h('l'), "online", "2027-01-01")
				   << rec(d, h('o'), "offline", "2027-01-01") << rec(d, h('x'), "online", "2027-01-01");
		d.licenses[3].validFrom = "2026-06-01";
		ServerSnapshot s;
		s.readAt = now();
		s.licenses << srv(h('a'), 2, 2, false, "2027-01-01") << srv(h('b'), 2, 0, true, "2027-01-01") << srv(h('e'), 2, 0, false, "2026-01-01")
				   << srv(h('n'), 2, 0, false, "2027-01-01") << srv(h('x'), 2, 0, false, "2027-01-01");
		s.licenses[3].validFrom = "2026-06-01";
		s.licenses[4].releases30d = 3;
		s.activations << ServerActivation{ h('a'), QString(64, '1'), "2026-02-01T00:00:00", "2026-03-01T10:00:00" } << ServerActivation{ h('a'), QString(64, '2'), "2026-02-01T00:00:00", "2026-03-02T10:00:00" };
		// l (local only) is not in the snapshot
		Verdict full = verdictFor(d, &s, h('a'), QString(), now());
		TEST_ASSERT(full.level == V::warn && full.title == "All 2 seats in use" && full.appCheck == "wrong machine" && full.appServer == "no seats" && full.machines.size() == 2);
		TEST_ASSERT(verdictFor(d, &s, h('a'), QString(8, '1'), now()).title == "Works");   // this machine holds a seat
		Verdict b = verdictFor(d, &s, h('b'), QString(), now());
		TEST_ASSERT(b.level == V::crit && b.title == "Blocked since 2026-02-02" && b.appCheck == "revoked" && b.appServer == "revoked");
		Verdict e = verdictFor(d, &s, h('e'), QString(), now());
		TEST_ASSERT(e.title == "Expired on 2026-01-01" && e.appCheck == "expired" && e.appServer == "expired");
		Verdict n = verdictFor(d, &s, h('n'), QString(), now());
		TEST_ASSERT(n.title == "Not valid before 2026-06-01" && n.appCheck == "not yet valid" && n.appServer == "ok");
		Verdict l = verdictFor(d, &s, h('l'), QString(), now());
		TEST_ASSERT(l.level == V::crit && l.title == "Not on the server" && l.appCheck == "revoked" && l.appServer == "unknown license");
		Verdict x = verdictFor(d, &s, h('x'), QString(), now());
		// the release limit answers a release, not a check: the verdict stays "Works" and the limit is a note
		TEST_ASSERT(x.title == "Works" && x.appCheck == "valid" && x.appServer == "ok" && x.note.contains("Release limit reached"));
		// the same license with all seats taken: the seat verdict wins and the note stays
		s.licenses[4].inUse = 2;
		Verdict xf = verdictFor(d, &s, h('x'), QString(), now());
		TEST_ASSERT(xf.title == "All 2 seats in use" && xf.note.contains("Release limit reached"));
		s.licenses[4].inUse = 0;
		Verdict o = verdictFor(d, &s, h('o'), QString(), now());
		TEST_ASSERT(o.title == "Works" && o.appServer.isEmpty() && o.note.contains("cannot be blocked"));
		// a bound offline license: another machine gets "wrong machine"; without a machine the note names the binding
		d.licenses[5].hardwareId = QString(64, '7');
		Verdict bound = verdictFor(d, &s, h('o'), QString(), now());
		TEST_ASSERT(bound.title == "Works" && bound.note.contains(QString(12, '7')) && bound.note.contains("wrong machine"));
		Verdict other = verdictFor(d, &s, h('o'), QString(64, '8'), now());
		TEST_ASSERT(other.level == V::warn && other.title == "Wrong machine" && other.appCheck == "wrong machine");
		TEST_ASSERT(verdictFor(d, &s, h('o'), QString(64, '7'), now()).title == "Works");
		// without a snapshot the project's notes are used and the answer says so
		Verdict unread = verdictFor(d, nullptr, h('a'), QString(), now());
		TEST_ASSERT(unread.title == "Works" && unread.note.contains("not read"));
		// the hits: a hash prefix, a customer text
		TEST_ASSERT(diagnosticsHits(d, &s, h('a').left(10)).first().hash == h('a'));
		TEST_ASSERT(diagnosticsHits(d, &s, "ada").size() >= 5);
		TEST_ASSERT(diagnosticsHits(d, &s, "zzz-nothing").isEmpty());
	}

	TEST_FUNCTION(developerCustomer)
	{
		TEST_START;
		using namespace LicenseTool;
		Doc d = baseDoc();
		Property bp, ip, tp;
		bp.key = "feat.a";
		bp.type = "bool";
		bp.defaultValue = "0";
		bp.label = "A";
		ip.key = "max.n";
		ip.type = "int";
		ip.defaultValue = "3";
		ip.label = "N";
		tp.key = "note";
		tp.label = "Note";
		QString perr;
		TEST_ASSERT_M(addProperty(d, bp, &perr) && addProperty(d, ip, &perr) && addProperty(d, tp, &perr), perr.toStdString());
		const QMap<QString, QString> v = developerValues(d);
		TEST_ASSERT(v.size() == 1 && v.value("feat.a") == "1");   // booleans on, the rest stays at its default
		bool created = false;
		const QString id = ensureDeveloperCustomer(d, &created);
		TEST_ASSERT(!id.isEmpty() && created && d.customers.size() == 2);
		bool again = true;
		TEST_ASSERT(ensureDeveloperCustomer(d, &again) == id && !again && d.customers.size() == 2);
		// the request of this machine is a request code with a machine key; the project's salt is part of it
		d.hardwareSalt = "salt-a";
		const QString r1 = developerRequest(d);
		TEST_ASSERT(r1.startsWith("LMREQ1:"));
		d.hardwareSalt = "salt-b";
		TEST_ASSERT(developerRequest(d) != r1);
	}

	TEST_FUNCTION(historyWording)
	{
		TEST_START;
		using namespace LicenseTool;
		Doc d = baseDoc();
		Rec a = rec(d, h('a'), "online", "2027-01-01");
		Rec b = rec(d, h('b'), "online", "2027-01-01");
		d.licenses << a << b;
		TEST_ASSERT(applyDataAll(d, { { "feat", "1" } }, {}) == 2);   // every record gets its own entry
		for (const Rec& r : d.licenses)
			TEST_ASSERT(r.history.size() == 1 && r.history[0].action == "properties changed" && r.history[0].detail == "feat" && !r.history[0].at.isEmpty());
		ServerLicense row = srv(h('f'), 1, 0);
		TEST_ASSERT(assignServerOnly(d, row, d.customers.first().id));
		const Rec& added = d.licenses.last();
		TEST_ASSERT(added.history.size() == 2 && added.history[0].action == "created" && added.history[1].action == "assigned");
		OnlineIssue issue;
		issue.seats = 1;
		ScriptResult ok;
		const QString id = "ABCDEFGHJKLMNPQRSTUVWXYZ2";
		ok.doc = QJsonObject{ { "ok", true }, { "id", id }, { "hash", QString::fromLatin1(QCryptographicHash::hash(id.toUtf8(), QCryptographicHash::Sha256).toHex()) } };
		TEST_ASSERT(applyAdd(d, issue, ok).ok && d.licenses.last().history.first().action == "created");
		// a machine freed names only the first 12 characters; the delete of a record leaves nothing behind
		TEST_ASSERT(applyFree(d, h('a'), h('9'), 1) && d.licenses[0].history.last().detail == QString(12, '9'));
	}

	TEST_FUNCTION(fileCheckReport)
	{
		TEST_START;
		using namespace LicenseTool;
		Doc d = baseDoc();
		QTemporaryDir dir;
		TEST_ASSERT(dir.isValid());
		TEST_ASSERT(!checkLicenseFileAt(d, dir.filePath("missing.lic")).readable);
		QFile big(dir.filePath("big.lic"));
		TEST_ASSERT(big.open(QIODevice::WriteOnly));
		big.write(QByteArray(300 * 1024, 'x'));
		big.close();
		FileCheckReport r = checkLicenseFileAt(d, dir.filePath("big.lic"));
		TEST_ASSERT(!r.readable && r.text.contains("256 KB"));
		QFile junk(dir.filePath("junk.lic"));
		TEST_ASSERT(junk.open(QIODevice::WriteOnly));
		junk.write("this is not a license");
		junk.close();
		FileCheckReport j = checkLicenseFileAt(d, dir.filePath("junk.lic"));
		TEST_ASSERT(j.readable && !j.valid && !j.text.isEmpty());
		// the machine field: a full id or a request code, nothing else
		TEST_ASSERT(hardwareIdFromInput(QString(64, 'A')) == QString(64, 'a') && hardwareIdFromInput("abc").isEmpty() && hardwareIdFromInput("").isEmpty());
		FileCheckReport badMachine = checkLicenseFileAt(d, dir.filePath("junk.lic"), "not a machine");
		TEST_ASSERT(badMachine.readable && badMachine.text.contains("neither"));
		// exactly the limit is read, one byte more is refused
		QFile edge(dir.filePath("edge.lic"));
		TEST_ASSERT(edge.open(QIODevice::WriteOnly));
		edge.write(QByteArray(kMaxLicenseFile + 1, 'x'));
		edge.close();
		TEST_ASSERT(!checkLicenseFileAt(d, dir.filePath("edge.lic")).readable);
	}
};

TEST_INSTANTIATE(TST_OverviewOps);

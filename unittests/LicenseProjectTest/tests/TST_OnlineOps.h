#pragma once

#include "UnitTest.h"
#include "OnlineOps.h"
#include "ProjectOps.h"
#include <QCryptographicHash>
#include <QJsonArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include "LicenseManager.h"

/* Pure functions of the online administration: server view parsing, join, call builders, applying results, lookup. */

class TST_OnlineOps : public UnitTest::Test
{
	TEST_CLASS(TST_OnlineOps)
public:
	TST_OnlineOps()
		: Test("TST_OnlineOps")
	{
		ADD_TEST(TST_OnlineOps::snapshotParsing);
		ADD_TEST(TST_OnlineOps::joinAndApplySnapshot);
		ADD_TEST(TST_OnlineOps::callValidation);
		ADD_TEST(TST_OnlineOps::callArguments);
		ADD_TEST(TST_OnlineOps::applyAddRules);
		ADD_TEST(TST_OnlineOps::offValuesAreNotSent);
		ADD_TEST(TST_OnlineOps::applyOperations);
		ADD_TEST(TST_OnlineOps::assignServerOnlyRow);
		ADD_TEST(TST_OnlineOps::supportLookupRules);
		ADD_TEST(TST_OnlineOps::pendingRoundTrip);
		ADD_TEST(TST_OnlineOps::pendingAndOlderSnapshot);
		ADD_TEST(TST_OnlineOps::longCommandLine);
		ADD_TEST(TST_OnlineOps::instanceNames);
		ADD_TEST(TST_OnlineOps::scriptsFolder);
		ADD_TEST(TST_OnlineOps::pcCalls);
		ADD_TEST(TST_OnlineOps::pcApplyAndRestore);
		ADD_TEST(TST_OnlineOps::pcSnapshotAndDrift);
		ADD_TEST(TST_OnlineOps::pcOnlineMask);
	}

private:
	using Doc = LicenseTool::ProjectDocument;
	using Rec = LicenseTool::LicenseRecord;
	using Snap = LicenseTool::ServerSnapshot;

	static QString sha(const QString& t) { return QString::fromLatin1(QCryptographicHash::hash(t.toUtf8(), QCryptographicHash::Sha256).toHex()); }
	static QString h(char c) { return QString(64, c); }
	static const char* id1() { return "ABCDEFGHJKLMNPQRSTUVWXYZ2"; }

	static Doc baseDoc()
	{
		Doc d;
		d.name = "T";
		for (const char* k : { "edition.pro", "note", "max.users" })
		{
			LicenseTool::Property p;
			p.key = k;
			p.type = QString(k) == "edition.pro" ? "bool" : (QString(k) == "max.users" ? "int" : "text");
			p.defaultValue = p.type == "text" ? "" : "0";
			LicenseTool::addProperty(d, p);
		}
		LicenseTool::Customer c;
		c.name = "Cust";
		LicenseTool::addCustomer(d, c);
		return d;
	}

	static Rec online(const QString& hash, bool onServer = true)
	{
		Rec r;
		r.hash = hash;
		r.kind = "online";
		r.seats = 2;
		r.onServer = onServer;
		return r;
	}

	static QJsonObject licJson(const QString& hash, bool revoked = false, int seats = 2)
	{
		QJsonObject o;
		o["hash"] = hash;
		o["seats"] = seats;
		o["inUse"] = 1;
		o["validFrom"] = QJsonValue::Null;
		o["validUntil"] = "2030-01-01T23:59:59";
		o["revoked"] = revoked;
		o["data"] = QJsonObject{ { "note", "x" } };
		o["createdAt"] = "2026-01-01T00:00:00";
		o["releases30d"] = 0;
		return o;
	}

	static QJsonObject snapJson(const QJsonArray& lics, const QJsonArray& acts = QJsonArray(), const QJsonArray& rels = QJsonArray())
	{
		return QJsonObject{ { "ok", true }, { "licenses", lics }, { "activations", acts }, { "releases", rels } };
	}

	static Snap snapOf(const QJsonArray& lics, const QJsonArray& acts = QJsonArray(), const QString& readAt = "2099-01-01T00:00:00")
	{
		Snap s;
		LicenseTool::parseSnapshot(snapJson(lics, acts), s, nullptr, readAt);
		return s;
	}

	static LicenseTool::ScriptResult okResult(const QJsonObject& o)
	{
		LicenseTool::ScriptResult r;
		r.doc = o;
		return r;
	}

	TEST_FUNCTION(snapshotParsing)
	{
		TEST_START;
		using namespace LicenseTool;
		Snap s;
		QString err;
		QJsonObject act{ { "hash", h('a') }, { "hardwareId", h('b') }, { "firstSeen", "2026-01-01T00:00:00" }, { "lastSeen", "2026-01-02T00:00:00" } };
		QJsonObject rel{ { "hash", h('a') }, { "releasedAt", "2026-01-03T00:00:00" } };
		TEST_ASSERT_M(parseSnapshot(snapJson({ licJson(h('a')), licJson(h('c'), true, 5) }, { act }, { rel }), s, &err, "2030-01-01T00:00:00"), err.toStdString());
		TEST_ASSERT(s.licenses.size() == 2 && s.licenses[1].revoked && s.licenses[1].seats == 5 && s.activations.size() == 1 && s.releases.size() == 1);
		TEST_ASSERT(s.licenses[0].validFrom.isEmpty() && s.licenses[0].data.value("note") == "x" && s.readAt == "2030-01-01T00:00:00");
		TEST_ASSERT(s.indexOf(h('c')) == 1 && s.indexOf(h('z')) == -1);

		auto bad = [&](QJsonObject doc) { Snap x; return !parseSnapshot(doc, x, &err) && !err.isEmpty(); };
		TEST_ASSERT(bad(QJsonObject{ { "ok", true } }));
		TEST_ASSERT(bad(snapJson({ licJson("short") })));
		TEST_ASSERT(bad(snapJson({ licJson(h('A')) })));
		TEST_ASSERT(bad(snapJson({ 5 })));
		QJsonObject l = licJson(h('a'));
		l["revoked"] = 1;
		TEST_ASSERT(bad(snapJson({ l })));
		l = licJson(h('a'));
		l["seats"] = -1;
		TEST_ASSERT(bad(snapJson({ l })));
		l["seats"] = 1.5;
		TEST_ASSERT(bad(snapJson({ l })));
		l = licJson(h('a'));
		l["data"] = QJsonObject{ { "k", 5 } };
		TEST_ASSERT(bad(snapJson({ l })));
		l = licJson(h('a'));
		l["data"] = "x";
		TEST_ASSERT(bad(snapJson({ l })));
		QJsonObject a2 = act;
		a2["hardwareId"] = 5;
		TEST_ASSERT(bad(snapJson({}, { a2 })));
		TEST_ASSERT(bad(snapJson({}, {}, { QJsonObject{ { "hash", "x" } } })));
		// a failed parse leaves the target alone
		Snap keep = s;
		parseSnapshot(snapJson({ licJson("bad") }), keep);
		TEST_ASSERT(keep.licenses.size() == 2);
		// activations answer
		Snap a;
		TEST_ASSERT(parseActivations(QJsonObject{ { "ok", true }, { "activations", QJsonArray{ act } }, { "releases", QJsonArray{ rel } } }, a) && a.activations.size() == 1 && a.licenses.isEmpty());
	}

	TEST_FUNCTION(joinAndApplySnapshot)
	{
		TEST_START;
		using namespace LicenseTool;
		Doc d = baseDoc();
		Rec linked = online(h('a'), false);
		linked.values["note"] = "local";
		linked.seats = 7;
		Rec localOnly = online(h('b'), true);
		Rec offline;
		offline.hash = h('c');
		offline.onServer = false;
		Rec pendingOn = online(h('d'), false), pendingOff = online(h('e'), false);
		pendingOn.pending = pendingOff.pending = true;
		pendingOn.createdAt = pendingOff.createdAt = "2020-01-01T00:00:00";
		d.licenses << linked << localOnly << offline << pendingOn << pendingOff;
		Snap s = snapOf({ licJson(h('a'), true), licJson(h('f')), licJson(h('d')), licJson(h('c')) });   // c: offline record's hash on the server: server only
		QList<OnlineRow> rows = joinSnapshot(d, s);
		TEST_ASSERT(rows.size() == 6);
		if (rows.size() == 6)
		{
			TEST_ASSERT(rows[0].link == LinkState::linked && rows[0].hash == h('a') && rows[0].local == 0 && rows[0].server == 0);
			TEST_ASSERT(rows[1].link == LinkState::localOnly && rows[1].server == -1);
			TEST_ASSERT(rows[2].link == LinkState::linked && rows[2].hash == h('d'));
			TEST_ASSERT(rows[3].link == LinkState::localOnly && rows[3].hash == h('e'));
			TEST_ASSERT(rows[4].link == LinkState::serverOnly && rows[4].hash == h('f') && rows[4].local == -1);
			TEST_ASSERT(rows[5].link == LinkState::serverOnly && rows[5].hash == h('c'));
		}
		ApplySummary sum = applySnapshot(d, s);
		TEST_ASSERT(sum.linked == 2 && sum.localOnly == 1 && sum.serverOnly == 2 && sum.confirmedPending == 1 && sum.discardedPending == 1);
		TEST_ASSERT(d.licenses.size() == 4);
		TEST_ASSERT(d.licenses[0].onServer && d.licenses[0].blocked);
		TEST_ASSERT(d.licenses[0].values.value("note") == "local" && d.licenses[0].seats == 7);   // last view only
		TEST_ASSERT(!d.licenses[1].onServer);
		TEST_ASSERT(!d.licenses[2].onServer && !d.licenses[2].blocked);   // offline record untouched
		TEST_ASSERT(d.licenses[3].hash == h('d') && d.licenses[3].onServer && !d.licenses[3].pending);
		// unblocked on the server -> the view follows
		applySnapshot(d, snapOf({ licJson(h('a'), false) }));
		TEST_ASSERT(!d.licenses[0].blocked);
	}

	TEST_FUNCTION(callValidation)
	{
		TEST_START;
		using namespace LicenseTool;
		Doc d = baseDoc();
		for (const char* ok : { "", "2030-01-01", "2030-01-01T10:20:30", "1970-01-01", "2024-02-29", "9999-12-31" })
			TEST_ASSERT_M(isValidServerDate(ok), ok);
		for (const char* bad : { "2030-02-30", "2023-02-29", "1969-12-31", "2030-13-01", "2030-00-10", "2030-01-01T24:00:00", "2030-01-01T10:60:00", "2030-1-1", "tomorrow", "2030-01-01T10:20", " 2030-01-01", "2030-01-01\n" })
			TEST_ASSERT_M(!isValidServerDate(bad), bad);
		TEST_ASSERT(serverEnd("2030-01-01") == "2030-01-01T23:59:59" && serverEnd("2030-01-01T10:00:00") == "2030-01-01T10:00:00" && serverEnd("").isEmpty());

		OnlineIssue i;
		TEST_ASSERT(callAdd(d, i).ok);
		i.seats = 0;
		TEST_ASSERT(!callAdd(d, i).ok);
		i.seats = -3;
		TEST_ASSERT(!callAdd(d, i).ok);
		i.seats = 1;
		i.validFrom = "2030-02-30";
		TEST_ASSERT(!callAdd(d, i).ok);
		i.validFrom = "2031-01-01";
		i.validUntil = "2030-01-01";
		TEST_ASSERT(!callAdd(d, i).ok && !callAdd(d, i).error.isEmpty());
		i.validUntil = "2031-01-01";
		TEST_ASSERT(callAdd(d, i).ok);   // same day: from 00:00 <= end of day
		i.validUntil = "2031-01-01T00:00:00";
		TEST_ASSERT(callAdd(d, i).ok);
		i.validUntil = "";
		i.values["unknown"] = "1";
		TEST_ASSERT(!callAdd(d, i).ok);
		i.values.clear();
		i.values["edition.pro"] = "yes";
		TEST_ASSERT(!callAdd(d, i).ok);
		i.values.clear();
		i.values["lm.secret"] = "1";
		TEST_ASSERT(!callAdd(d, i).ok);

		// more than 64 keys in one call
		QMap<QString, QString> many;
		QStringList rm;
		for (int k = 0; k < 33; ++k)
			many[QString("k%1").arg(k)] = "x";
		for (int k = 0; k < 32; ++k)
			rm << QString("r%1").arg(k);
		TEST_ASSERT(!callData(d, h('a'), many, rm).ok);
		TEST_ASSERT(!callData(d, h('a'), {}, {}).ok);
		TEST_ASSERT(!callData(d, h('a'), {}, { "lm.x" }).ok && !callData(d, h('a'), {}, { "Bad Key" }).ok);
		TEST_ASSERT(!callData(d, h('a'), { { "note", "x" } }, { "note" }).ok);
		TEST_ASSERT(!callData(d, h('a'), { { "note", QString(257, 'x') } }, {}).ok);
		TEST_ASSERT(!callData(d, "xyz", { { "note", "x" } }, {}).ok);
		TEST_ASSERT(!callSeats(h('a'), 0).ok && !callSeats(h('A'), 1).ok && !callSeats("", 1).ok);
		TEST_ASSERT(!callValidity(h('a'), "2031-01-01", "2030-01-01").ok && !callValidity(h('a'), "x", "").ok);
		TEST_ASSERT(!callBlock("1234", true).ok && !callDelete("").ok && !callActivations("zz").ok);
		TEST_ASSERT(!callFree(h('a'), "short").ok && !callFree("short", "").ok);
		Rec r = online(h('a'));
		r.seats = 0;
		TEST_ASSERT(!callRestore(r).ok);
		r.seats = 1;
		r.values["lm.x"] = "1";
		TEST_ASSERT(!callRestore(r).ok);
		Rec off;
		off.hash = h('a');
		TEST_ASSERT(!callRestore(off).ok);
	}

	TEST_FUNCTION(callArguments)
	{
		TEST_START;
		using namespace LicenseTool;
		Doc d = baseDoc();
		OnlineIssue i;
		i.seats = 3;
		i.validFrom = "2030-01-01";
		i.validUntil = "2031-06-30";
		i.values["edition.pro"] = "1";
		i.values["note"] = "a \"b\" c";
		OnlineCall c = callAdd(d, i);
		TEST_ASSERT(c.ok && c.command == "add");
		TEST_ASSERT(c.options == QStringList({ "--seats", "3", "--from", "2030-01-01", "--until", "2031-06-30T23:59:59", "--data", "{\"edition.pro\":\"1\",\"note\":\"a \\\"b\\\" c\"}" }));
		OnlineCall e = callAdd(d, OnlineIssue());
		TEST_ASSERT(e.options == QStringList({ "--seats", "1" }));

		Rec r = online(h('a'), false);
		r.seats = 4;
		r.validUntil = "2031-06-30T23:59:59";
		r.values["note"] = "n";
		OnlineCall rc = callRestore(r);
		TEST_ASSERT(rc.ok && rc.command == "add" && rc.options.mid(0, 2) == QStringList({ "--hash", h('a') }) && rc.options.contains("--data"));
		TEST_ASSERT(callSnapshot().command == "snapshot" && callSnapshot().options.isEmpty());
		TEST_ASSERT(callActivations(h('a')).options == QStringList({ "--hash", h('a') }));
		TEST_ASSERT(callBlock(h('a'), true).command == "revoke" && callBlock(h('a'), false).command == "unrevoke");
		TEST_ASSERT(callSeats(h('a'), 5).options == QStringList({ "--hash", h('a'), "--seats", "5" }));
		TEST_ASSERT(callValidity(h('a'), "", "2030-01-01").options == QStringList({ "--hash", h('a'), "--from", "", "--until", "2030-01-01T23:59:59" }));
		TEST_ASSERT(callData(d, h('a'), { { "note", "z" } }, { "max.users" }).options == QStringList({ "--hash", h('a'), "--merge", "{\"note\":\"z\"}", "--remove", "max.users" }));
		TEST_ASSERT(callData(d, "", {}, { "note", "max.users" }).options == QStringList({ "--all", "--remove", "note,max.users" }));
		TEST_ASSERT(callFree(h('a'), "").options == QStringList({ "--hash", h('a'), "--all" }));
		TEST_ASSERT(callFree(h('a'), h('b')).options == QStringList({ "--hash", h('a'), "--hardware", h('b') }));
		TEST_ASSERT(callDelete(h('a')).options == QStringList({ "--hash", h('a') }));
		// never a license id as an argument
		for (const OnlineCall& x : { c, rc, callBlock(h('a'), true), callDelete(h('a')) })
			TEST_ASSERT(!x.options.contains("--id"));
	}

	// LM-51: off values are neither sent to the server nor stored in the record.
	TEST_FUNCTION(offValuesAreNotSent)
	{
		TEST_START;
		using namespace LicenseTool;
		Doc d = baseDoc();
		OnlineIssue i;
		i.seats = 1;
		i.values = { { "edition.pro", "0" }, { "note", "" }, { "max.users", "0" } };
		OnlineCall c = callAdd(d, i);
		TEST_ASSERT(c.ok && !c.options.contains("--data"));
		i.values["max.users"] = "7";
		i.values["note"] = "v";
		c = callAdd(d, i);
		TEST_ASSERT(c.options.contains("{\"max.users\":\"7\",\"note\":\"v\"}"));
		const QString hash = sha(id1());
		TEST_ASSERT(applyAdd(d, i, okResult(QJsonObject{ { "ok", true }, { "id", id1() }, { "hash", hash } })).ok);
		TEST_ASSERT(d.licenses[0].values == (QMap<QString, QString>{ { "max.users", "7" }, { "note", "v" } }));
	}

	TEST_FUNCTION(applyAddRules)
	{
		TEST_START;
		using namespace LicenseTool;
		Doc d = baseDoc();
		OnlineIssue i;
		i.customerId = d.customers[0].id;
		i.templateName = "Std";
		i.seats = 2;
		i.validUntil = "2031-06-30";
		i.values["note"] = "v";
		const QString hash = sha(id1());
		AddOutcome o = applyAdd(d, i, okResult(QJsonObject{ { "ok", true }, { "id", id1() }, { "hash", hash } }));
		TEST_ASSERT(o.ok && !o.pending && o.hash == hash && d.licenses.size() == 1);
		const Rec& r = d.licenses[0];
		TEST_ASSERT(r.kind == "online" && r.licenseId == id1() && r.hash == hash && r.onServer && !r.pending && !r.blocked);
		TEST_ASSERT(r.seats == 2 && r.validUntil == "2031-06-30T23:59:59" && r.values.value("note") == "v" && r.customerId == i.customerId && r.templateName == "Std");
		TEST_ASSERT(r.history.size() == 1 && r.history[0].action == "created");
		TEST_ASSERT(!r.createdAt.isEmpty());
		// the same license again
		TEST_ASSERT(!applyAdd(d, i, okResult(QJsonObject{ { "ok", true }, { "id", id1() }, { "hash", hash } })).ok && d.licenses.size() == 1);
		// inconsistent id / hash
		TEST_ASSERT(!applyAdd(d, i, okResult(QJsonObject{ { "ok", true }, { "id", "OTHERID" }, { "hash", hash } })).ok && d.licenses.size() == 1);
		TEST_ASSERT(!applyAdd(d, i, okResult(QJsonObject{ { "ok", true } })).ok && d.licenses.size() == 1);
		// failure with id and hash: pending
		Doc d2 = baseDoc();
		ScriptResult f;
		f.error = ServerError::timeout;
		f.message = "lost";
		f.failedId = id1();
		f.failedHash = hash;
		AddOutcome p = applyAdd(d2, i, f);
		TEST_ASSERT(!p.ok && p.pending && p.error == "lost" && d2.licenses.size() == 1 && d2.licenses[0].pending && !d2.licenses[0].onServer);
		// snapshot decides: not there -> gone
		Doc d3 = d2;
		TEST_ASSERT(applySnapshot(d3, snapOf({})).discardedPending == 1 && d3.licenses.isEmpty());
		TEST_ASSERT(applySnapshot(d2, snapOf({ licJson(hash) })).confirmedPending == 1 && d2.licenses[0].onServer && !d2.licenses[0].pending);
		// failure without id: nothing
		Doc d4 = baseDoc();
		ScriptResult n;
		n.error = ServerError::badArgument;
		n.message = "no";
		AddOutcome q = applyAdd(d4, i, n);
		TEST_ASSERT(!q.ok && !q.pending && q.error == "no" && d4.licenses.isEmpty());
		// a timeout of the tool (process killed) carries no id either
		ScriptResult t;
		t.error = ServerError::timeout;
		TEST_ASSERT(!applyAdd(d4, i, t).pending && d4.licenses.isEmpty());
	}

	TEST_FUNCTION(applyOperations)
	{
		TEST_START;
		using namespace LicenseTool;
		Doc d = baseDoc();
		Rec r = online(h('a'));
		r.validUntil = "2030-01-01T23:59:59";
		r.values["note"] = "old";
		r.values["max.users"] = "5";
		d.licenses << r;
		TEST_ASSERT(applyBlock(d, h('a'), true) && d.licenses[0].blocked);
		TEST_ASSERT(applyBlock(d, h('a'), false) && !d.licenses[0].blocked);
		TEST_ASSERT(applySeats(d, h('a'), 9) && d.licenses[0].seats == 9);
		TEST_ASSERT(applyValidity(d, h('a'), "", "2032-02-02") && d.licenses[0].validUntil == "2032-02-02T23:59:59" && d.licenses[0].validFrom.isEmpty());
		TEST_ASSERT(applyData(d, h('a'), { { "note", "new" } }, { "max.users" }) && d.licenses[0].values.value("note") == "new" && !d.licenses[0].values.contains("max.users"));
		TEST_ASSERT(applyFree(d, h('a'), h('b'), 1) && applyFree(d, h('a'), "", 3));
		const QList<HistoryEntry>& hist = d.licenses[0].history;
		QStringList actions;
		for (const HistoryEntry& e : hist)
			actions << e.action;
		TEST_ASSERT(actions == QStringList({ "blocked", "unblocked", "seats changed", "validity changed", "properties changed", "machine freed", "machine freed" }));
		TEST_ASSERT(hist[2].detail == "2 -> 9" && hist[4].detail == "note, -max.users" && hist[5].detail == QString(12, 'b') && hist[6].detail.contains("all"));
		for (const HistoryEntry& e : hist)
			TEST_ASSERT(!e.detail.contains(h('b')));   // only the first 12 characters of a hardware id
		// a server-only row has no record: nothing to update
		TEST_ASSERT(!applyBlock(d, h('z'), true) && !applySeats(d, h('z'), 1) && !applyDelete(d, h('z')) && !applyFree(d, h('z'), "", 0));
		// all: only online records on the server
		Rec local = online(h('c'), false);
		Rec off;
		off.hash = h('d');
		off.onServer = true;
		d.licenses << local << off;
		TEST_ASSERT(applyDataAll(d, { { "note", "all" } }, {}) == 1 && d.licenses[0].values.value("note") == "all" && !d.licenses[1].values.contains("note") && !d.licenses[2].values.contains("note"));
		// restore
		TEST_ASSERT(applyRestore(d, h('c')) && d.licenses[1].onServer && d.licenses[1].history.last().action == "restored to server");
		// delete removes the record even when it was on the server
		TEST_ASSERT(applyDelete(d, h('a')) && d.licenses.size() == 2 && d.licenses[0].hash == h('c'));
	}

	TEST_FUNCTION(assignServerOnlyRow)
	{
		TEST_START;
		using namespace LicenseTool;
		Doc d = baseDoc();
		Snap s = snapOf({ licJson(h('a'), true, 4) });
		QString err;
		TEST_ASSERT(!assignServerOnly(d, s.licenses[0], "nobody", &err) && d.licenses.isEmpty());
		TEST_ASSERT(assignServerOnly(d, s.licenses[0], d.customers[0].id, &err));
		TEST_ASSERT(d.licenses.size() == 1);
		const Rec& r = d.licenses[0];
		TEST_ASSERT(r.hash == h('a') && r.licenseId.isEmpty() && r.kind == "online" && r.onServer && r.blocked && r.seats == 4 && r.customerId == d.customers[0].id);
		TEST_ASSERT(r.values.value("note") == "x" && r.validUntil == "2030-01-01T23:59:59" && !r.legacy && !r.pending);
		TEST_ASSERT(!assignServerOnly(d, s.licenses[0], "", &err));   // already in the project
		TEST_ASSERT(assignServerOnly(d, snapOf({ licJson(h('b')) }).licenses[0], "") && d.licenses[1].customerId.isEmpty());
		ServerLicense bad;
		bad.hash = "x";
		TEST_ASSERT(!assignServerOnly(d, bad, ""));
		// the record in the document stays valid for the project rules (no key is needed for an online record)
		TEST_ASSERT(deleteLicenseRecord(d, h('b')) == false);   // on the server: deleted there first
	}

	TEST_FUNCTION(supportLookupRules)
	{
		TEST_START;
		using namespace LicenseTool;
		Doc d = baseDoc();
		const QString hash = sha(id1());
		Rec r = online(hash);
		r.licenseId = id1();
		d.licenses << r;
		QJsonObject act{ { "hash", hash }, { "hardwareId", "ab12cd34" + QString(56, 'e') }, { "firstSeen", "a" }, { "lastSeen", "b" } };
		Snap s = snapOf({ licJson(hash), licJson(h('f')) }, { act });
		auto reasons = [&](const QString& text, const Snap* sn = nullptr) {
			QStringList out;
			for (const SupportHit& x : supportLookup(d, sn, text))
				out << x.reason + ":" + x.hash.left(4);
			return out;
		};
		const QString key = QString::fromStdString(LicenseManager::License::formatProductKey(id1()));
		TEST_ASSERT(reasons(key) == QStringList({ "product key:" + hash.left(4) }));
		TEST_ASSERT(reasons(key.toLower() + " ") == reasons(key));
		TEST_ASSERT(reasons(QString(id1()).toLower()) == reasons(key));
		TEST_ASSERT(reasons("ABCDE-FGHJK-LMNPQ-RSTUV-WXYZ3").isEmpty());   // not known
		TEST_ASSERT(reasons(hash.left(8)) == QStringList({ "hash prefix:" + hash.left(4) }));
		TEST_ASSERT(reasons(hash.left(7)).isEmpty());   // under 8 characters
		TEST_ASSERT(reasons(hash.left(8).toUpper()) == reasons(hash.left(8)));
		TEST_ASSERT(reasons(h('f').left(8)).isEmpty() && reasons(h('f').left(8), &s) == QStringList({ "hash prefix:ffff" }));
		TEST_ASSERT(reasons("ab12cd34").isEmpty());   // activations need the snapshot
		QList<SupportHit> hw = supportLookup(d, &s, "ab12cd34");
		TEST_ASSERT(hw.size() == 1 && hw[0].reason == "hardware id" && hw[0].hash == hash && hw[0].hardwareId == act.value("hardwareId").toString());
		// request code: its hardware id across the activations
		const QString full = act.value("hardwareId").toString();
		QJsonObject req{ { "h", full }, { "k", QString(64, 'c') } };
		const QString code = "LMREQ1:" + QString::fromLatin1(QJsonDocument(req).toJson(QJsonDocument::Compact).toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
		QList<SupportHit> rq = supportLookup(d, &s, code);
		TEST_ASSERT(rq.size() == 1 && rq[0].reason == "request code" && rq[0].hash == hash);
		TEST_ASSERT(!rq[0].hardwareId.contains(QString(64, 'c')));   // the machine key never leaves the request
		TEST_ASSERT(supportLookup(d, &s, "").isEmpty() && supportLookup(d, &s, "hello").isEmpty() && supportLookup(d, nullptr, code).isEmpty());
	}

	TEST_FUNCTION(pendingRoundTrip)
	{
		TEST_START;
		using namespace LicenseTool;
		Doc d = baseDoc();
		Rec p = online(h('a'), false);
		p.pending = true;
		p.licenseId = id1();
		Rec q = online(h('b'));
		d.licenses << p << q;
		Doc back;
		QString err;
		TEST_ASSERT_M(Doc::fromJson(d.toJson(), back, &err), err.toStdString());
		TEST_ASSERT(back.licenses.size() == 2 && back.licenses[0].pending && !back.licenses[1].pending && back.licenses[0].licenseId == id1());
		// a file written before the field existed has no "pending" key: reads as false
		QJsonObject json = d.toJson();
		TEST_ASSERT(!json.value("licenses").toArray()[1].toObject().contains("pending"));
	}

	TEST_FUNCTION(pendingAndOlderSnapshot)
	{
		TEST_START;
		using namespace LicenseTool;
		Doc d = baseDoc();
		Rec p = online(h('a'), false);
		p.pending = true;
		p.createdAt = "2030-05-05T10:00:00";
		d.licenses << p;
		// no read time: refused, nothing changes
		Snap none = snapOf({ licJson(h('a')) }, QJsonArray(), "");
		ApplySummary r = applySnapshot(d, none);
		TEST_ASSERT(r.refused && d.licenses[0].pending && !d.licenses[0].onServer);
		// started before the add, or within 10 s of it: the license is not on it, but the record stays
		for (const char* at : { "2030-05-05T09:00:00", "2030-05-05T10:00:00", "2030-05-05T10:00:09" })
		{
			ApplySummary k = applySnapshot(d, snapOf({}, QJsonArray(), at));
			TEST_ASSERT_M(!k.refused && k.keptPending == 1 && k.discardedPending == 0 && d.licenses.size() == 1 && d.licenses[0].pending, at);
		}
		// a snapshot that lists it confirms it whatever its time
		Doc c = d;
		TEST_ASSERT(applySnapshot(c, snapOf({ licJson(h('a')) }, QJsonArray(), "2030-05-05T09:00:00")).confirmedPending == 1 && !c.licenses[0].pending);
		// 10 s after the add: dropped
		ApplySummary k = applySnapshot(d, snapOf({}, QJsonArray(), "2030-05-05T10:00:10"));
		TEST_ASSERT(k.discardedPending == 1 && d.licenses.isEmpty());
		// a pending record without a usable creation time is never dropped
		Doc e = baseDoc();
		Rec q = online(h('b'), false);
		q.pending = true;
		e.licenses << q;
		TEST_ASSERT(applySnapshot(e, snapOf({})).keptPending == 1 && e.licenses.size() == 1);
		// activations parse carries the time too
		Snap a;
		TEST_ASSERT(parseActivations(QJsonObject{ { "ok", true }, { "activations", QJsonArray() }, { "releases", QJsonArray() } }, a, nullptr, "2030-01-01T00:00:00") && a.readAt == "2030-01-01T00:00:00");
	}

	TEST_FUNCTION(longCommandLine)
	{
		TEST_START;
		using namespace LicenseTool;
		Doc d = baseDoc();
		// 64 properties of 256 characters are about 16 KB: fits; with quotes in the values the escaped size counts twice
		OnlineIssue i;
		i.values["note"] = QString(256, '"');
		TEST_ASSERT(callAdd(d, i).ok);
		Doc big = baseDoc();
		for (int k = 0; k < 60; ++k)
		{
			Property p;
			p.key = QString("p%1").arg(k);
			addProperty(big, p);
		}
		OnlineIssue j;
		for (int k = 0; k < 60; ++k)
			j.values[QString("p%1").arg(k)] = QString(256, '"');
		OnlineCall c = callAdd(big, j);
		TEST_ASSERT(!c.ok && c.error.contains("too long"));
		for (int k = 0; k < 60; ++k)
			j.values[QString("p%1").arg(k)] = QString(100, 'x');
		TEST_ASSERT(callAdd(big, j).ok);
		// a license created by the server is stored even when the issue would not pass the checks now
		Doc dd = baseDoc();
		OnlineIssue odd;
		odd.validFrom = "2031-01-01";
		odd.validUntil = "2030-01-01";
		const QString hash = sha(id1());
		AddOutcome o = applyAdd(dd, odd, okResult(QJsonObject{ { "ok", true }, { "id", id1() }, { "hash", hash } }));
		TEST_ASSERT(o.ok && dd.licenses.size() == 1);
		// duplicate: the id is handed back
		AddOutcome dup = applyAdd(dd, odd, okResult(QJsonObject{ { "ok", true }, { "id", id1() }, { "hash", hash } }));
		TEST_ASSERT(!dup.ok && dup.licenseId == id1() && dup.hash == hash);
	}

	TEST_FUNCTION(scriptsFolder)
	{
		TEST_START;
		using namespace LicenseTool;
		QTemporaryDir dir;
		TEST_ASSERT(dir.isValid());
		TEST_ASSERT(!isScriptsFolder(dir.path()));   // empty folder
		QDir().mkpath(dir.filePath("scripts"));
		for (const char* f : { "scripts/license.mjs", "scripts/setup.mjs", "package.json" })
		{
			QFile file(dir.filePath(f));
			TEST_ASSERT(file.open(QIODevice::WriteOnly));
		}
		TEST_ASSERT(!isScriptsFolder(dir.path()));   // backup.mjs is required too
		TEST_ASSERT(QFile(dir.filePath("scripts/backup.mjs")).open(QIODevice::WriteOnly));
		TEST_ASSERT(isScriptsFolder(dir.path()));
		TEST_ASSERT(!isScriptsFolder(""));
		// a relative path is refused even when it resolves to a valid folder from the current directory
		const QString before = QDir::currentPath();
		TEST_ASSERT(QDir::setCurrent(dir.path()));
		const bool relativeRefused = !isScriptsFolder(".");
		QDir::setCurrent(before);
		TEST_ASSERT(relativeRefused);
	}

	TEST_FUNCTION(instanceNames)
	{
		TEST_START;
		using namespace LicenseTool;
		TEST_ASSERT(normalizeInstanceName("My App 2!") == "my-app-2");
		TEST_ASSERT(normalizeInstanceName("--a__b--") == "a-b");
		TEST_ASSERT(normalizeInstanceName("!!!").isEmpty());
		TEST_ASSERT(normalizeInstanceName(QString(60, 'a')).size() == 54);
		TEST_ASSERT(normalizeInstanceName(QString(53, 'a') + " b") == QString(53, 'a'));   // cut at 54, trailing dash removed
		Doc d = baseDoc();
		d.name = "Sample App";
		d.serverInstance = "";
		TEST_ASSERT(instanceNameFor(d) == "sample-app");
		d.serverInstance = "Prod-One";
		TEST_ASSERT(instanceNameFor(d) == "prod-one");
	}

	static QList<LicenseTool::SeatPc> pcList(std::initializer_list<char> ids)
	{
		QList<LicenseTool::SeatPc> l;
		for (char c : ids)
			l.append({ QString("PC ") + c, h(c) });
		return l;
	}

	TEST_FUNCTION(pcCalls)
	{
		TEST_START;
		using namespace LicenseTool;
		Doc d = baseDoc();
		OnlineIssue i;
		i.pcs = pcList({ 'a', 'b' });
		// the gate: a server that does not know PC lists
		d.serverProtocol = 1;
		OnlineCall c = callAdd(d, i);
		TEST_ASSERT(!c.ok && c.error == "Redeploy the server first: an older server ignores PC lists.");
		TEST_ASSERT(!callAllow(d, h('c'), i.pcs).ok && callAllow(d, h('c'), i.pcs).error.contains("Redeploy"));
		d.serverProtocol = 2;
		c = callAdd(d, i);
		TEST_ASSERT(c.ok && c.command == "add" && c.options.contains("--allow") && !c.options.contains("--seats"));
		TEST_ASSERT(c.options[c.options.indexOf("--allow") + 1] == h('a') + "," + h('b'));
		i.pcs = pcList({ 'a', 'a' });
		TEST_ASSERT(!callAdd(d, i).ok);   // twice
		i.pcs[1].hardwareId = h('b');
		TEST_ASSERT(!callAdd(d, i).ok);   // same name
		i.pcs = { { "x", "short" } };
		TEST_ASSERT(!callAdd(d, i).ok);
		i.pcs.clear();
		i.seats = 3;
		c = callAdd(d, i);
		TEST_ASSERT(c.ok && c.options.contains("--seats") && !c.options.contains("--allow"));   // no list: as before

		c = callAllow(d, h('c'), pcList({ 'a', 'b' }));
		TEST_ASSERT(c.ok && c.command == "allow" && c.options == QStringList({ "--hash", h('c'), "--set", h('a') + "," + h('b') }));
		TEST_ASSERT(!callAllow(d, h('c'), QList<SeatPc>()).ok && !callAllow(d, "bad", pcList({ 'a' })).ok);

		// 250 PCs fit the command line, 251 are refused
		QList<SeatPc> big;
		for (int k = 0; k < 251; ++k)
			big.append({ QString("pc%1").arg(k), QString("%1").arg(k + 1, 64, 16, QChar('0')) });
		TEST_ASSERT(!callAllow(d, h('c'), big).ok);
		big.removeLast();
		c = callAllow(d, h('c'), big);
		TEST_ASSERT(c.ok && ServerAdmin::commandLineLength(c.options) < 30000);

		// seats of a license with a PC list: refused
		Rec r = online(h('c'));
		TEST_ASSERT(callSeats(h('c'), 3, &r).ok);
		r.pcs = pcList({ 'a' });
		TEST_ASSERT(!callSeats(h('c'), 3, &r).ok && callSeats(h('c'), 3, &r).error.contains("PCs"));
		TEST_ASSERT(callSeats(h('c'), 3).ok);
	}

	TEST_FUNCTION(pcApplyAndRestore)
	{
		TEST_START;
		using namespace LicenseTool;
		Doc d = baseDoc();
		d.serverProtocol = 2;
		OnlineIssue i;
		i.pcs = pcList({ 'a', 'b' });
		i.seats = 7;   // ignored
		const AddOutcome ao = applyAdd(d, i, okResult(QJsonObject{ { "ok", true }, { "id", id1() }, { "hash", sha(id1()) } }));
		TEST_ASSERT(ao.ok && d.licenses[0].pcs.size() == 2 && d.licenses[0].seats == 2 && d.licenses[0].pcs[1].name == "PC b");
		const QString hash = d.licenses[0].hash;

		// allow: a, c; b removed
		TEST_ASSERT(applyAllow(d, hash, pcList({ 'a', 'c' }), 1));
		TEST_ASSERT(d.licenses[0].pcs.size() == 2 && d.licenses[0].pcs[1].name == "PC c" && d.licenses[0].seats == 2);
		const HistoryEntry last = d.licenses[0].history.last();
		TEST_ASSERT(last.action == "PC list changed" && last.detail.contains("added PC c") && last.detail.contains("removed PC b") && last.detail.contains("1 seat"));
		TEST_ASSERT(!applyAllow(d, h('z'), pcList({ 'a' }), 0));

		// restore of a record with pcs: --allow and no --seats, gated
		OnlineCall c = callRestore(d.licenses[0], 2);
		TEST_ASSERT(c.ok && c.options.contains("--allow") && !c.options.contains("--seats"));
		c = callRestore(d.licenses[0], 1);
		TEST_ASSERT(!c.ok && c.error.contains("Redeploy"));
		TEST_ASSERT(callRestore(online(h('d')), 1).ok && callRestore(online(h('d')), 1).options.contains("--seats"));
	}

	TEST_FUNCTION(pcSnapshotAndDrift)
	{
		TEST_START;
		using namespace LicenseTool;
		auto allowedEntry = [](char lic, char hw) { return QJsonObject{ { "hash", h(lic) }, { "hardwareId", h(hw) } }; };

		// without the part: an older server
		Snap old = snapOf({ licJson(h('a')) });
		TEST_ASSERT(!old.hasAllowed && old.licenses[0].allowed.isEmpty());
		Rec r = online(h('a'));
		r.pcs = pcList({ '1', '2' });
		TEST_ASSERT(!pcDrift(r, old).known);

		// with the part
		QJsonObject doc = snapJson({ licJson(h('a')), licJson(h('c')) });
		doc["allowed"] = QJsonArray{ allowedEntry('a', '2'), allowedEntry('a', '1'), allowedEntry('c', '4') };
		Snap s;
		QString err;
		TEST_ASSERT_M(parseSnapshot(doc, s, &err, "2099-01-01T00:00:00"), err.toStdString());
		TEST_ASSERT(s.hasAllowed && s.licenses[0].allowed == QStringList({ h('1'), h('2') }) && s.licenses[1].allowed == QStringList({ h('4') }));
		PcDrift dr = pcDrift(r, s);
		TEST_ASSERT(dr.known && dr.inSync());
		r.pcs = pcList({ '1', '3' });
		dr = pcDrift(r, s);
		TEST_ASSERT(dr.known && !dr.inSync() && dr.onlyLocal == QStringList({ "PC 3" }) && dr.onlyServer.size() == 1 && dr.onlyServer[0].startsWith("2222"));
		// a part that is there but empty for this license: everything is missing on the server
		Snap emptyList;
		doc["allowed"] = QJsonArray();
		TEST_ASSERT(parseSnapshot(doc, emptyList, &err, "2099-01-01T00:00:00") && emptyList.hasAllowed);
		TEST_ASSERT(pcDrift(r, emptyList).onlyLocal.size() == 2);
		// bad shapes
		doc["allowed"] = QJsonArray{ QJsonObject{ { "hash", "short" }, { "hardwareId", h('a') } } };
		TEST_ASSERT(!parseSnapshot(doc, emptyList, &err));
		doc["allowed"] = QJsonObject();
		TEST_ASSERT(!parseSnapshot(doc, emptyList, &err));

		// applySnapshot never touches the names
		Doc d = baseDoc();
		d.licenses.append(r);
		d.licenses[0].createdAt = "2020-01-01T00:00:00";
		ApplySummary sum = applySnapshot(d, s);
		TEST_ASSERT(sum.linked == 1 && d.licenses[0].pcs.size() == 2 && d.licenses[0].pcs[1].name == "PC 3");

		// a server-only license with a list gets a record with PCs named by id
		TEST_ASSERT(assignServerOnly(d, s.licenses[1], QString()));
		TEST_ASSERT(d.licenses.last().pcs.size() == 1 && d.licenses.last().pcs[0].hardwareId == h('4') && d.licenses.last().pcs[0].name.startsWith("PC 4444"));
	}

	TEST_FUNCTION(pcOnlineMask)
	{
		TEST_START;
		using HW = LicenseManager::HardwareId;
		Doc d = baseDoc();
		const std::uint32_t off = HW::Default, on = HW::CpuInfo | HW::MachineGuid;
		d.hardwareComponents = off;
		d.checks.onlineComponents = on;
		TEST_ASSERT(LicenseTool::effectiveOnlineComponents(d) == on);
		const std::string o = HW::generate(on, "salt-A");
		const QString good = QString::fromStdString(HW::makeLicenseRequest(off, "salt-A", on));
		QList<LicenseTool::SeatPc> resolved;
		QList<LicenseTool::PcRequest> pcs = { { "Office", good, QString() } };
		TEST_ASSERT(LicenseTool::validatePcRequests(d, pcs, {}, true, &resolved).isEmpty());
		TEST_ASSERT(resolved.size() == 1 && resolved[0].hardwareId.toStdString() == o && resolved[0].name == "Office");
		// the offline check of the same code is unaffected
		TEST_ASSERT(LicenseTool::validatePcRequests(d, pcs, {}, false, &resolved).isEmpty() && resolved[0].hardwareId.toStdString() == HW::generate(off, "salt-A"));

		// an old header: no o, and its mask is not the online mask
		const QString old = QString::fromStdString(HW::makeLicenseRequest(off, "salt-A"));
		pcs = { { "Old", old, QString() } };
		const QString err = LicenseTool::validatePcRequests(d, pcs, {}, true);
		TEST_ASSERT(err.contains("'Old'") && err.contains("older license header"));
		// a code with other online components than the project
		pcs = { { "Other", QString::fromStdString(HW::makeLicenseRequest(off, "salt-A", HW::Default | HW::MachineGuid)), QString() } };
		TEST_ASSERT(LicenseTool::validatePcRequests(d, pcs, {}, true).contains("older license header") || HW::Default == (HW::Default | HW::MachineGuid));
		// same mask offline and online: a plain code is fine
		d.checks.onlineComponents = 0;
		TEST_ASSERT(LicenseTool::validatePcRequests(d, { { "Same", old, QString() } }, {}, true).isEmpty());
		// a bare hardware id carries no mask
		d.checks.onlineComponents = on;
		TEST_ASSERT(LicenseTool::validatePcRequests(d, { { "Bare", QString::fromStdString(o), QString() } }, {}, true).isEmpty());
		// two codes of the same PC
		TEST_ASSERT(LicenseTool::validatePcRequests(d, { { "A", good, QString() }, { "B", good, QString() } }, {}, true).contains("same hardware id"));
	}
};

TEST_INSTANTIATE(TST_OnlineOps);

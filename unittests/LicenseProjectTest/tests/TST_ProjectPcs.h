#pragma once

#include "UnitTest.h"
#include "LicenseManager.h"
#include "ProjectOps.h"
#include "ProjectStore.h"
#include "FileCheckReport.h"
#include <QFile>
#include <QTemporaryDir>
#include <QJsonArray>
#include <QJsonObject>

/*
    Seats bound to PCs (LM-53, stage 4): the PC list of a license record, the project file format 2,
    issuing, re-issuing and renaming for a schema 4 license, and the lock / search / file check rules.
*/

class TST_ProjectPcs : public UnitTest::Test
{
	TEST_CLASS(TST_ProjectPcs)
public:
	TST_ProjectPcs()
		: Test("TST_ProjectPcs")
	{
		ADD_TEST(TST_ProjectPcs::formatRoundTrip);
		ADD_TEST(TST_ProjectPcs::readerRules);
		ADD_TEST(TST_ProjectPcs::issueAndCheck);
		ADD_TEST(TST_ProjectPcs::issueRefusals);
		ADD_TEST(TST_ProjectPcs::profileRules);
		ADD_TEST(TST_ProjectPcs::reissueAddRemoveRename);
		ADD_TEST(TST_ProjectPcs::locksSearchAndFileCheck);
		ADD_TEST(TST_ProjectPcs::fileCheckAsksForAPc);
	}

private:
	using Doc = LicenseTool::ProjectDocument;
	using L = LicenseManager::License;
	using HW = LicenseManager::HardwareId;
	using VR = LicenseManager::License::VerificationResult;

	static Doc baseDoc()
	{
		static Doc base = [] {
			Doc d = LicenseTool::ProjectStore::newDocument("Pcs Test", true, false);
			d.hardwareComponents = HW::Default;
			return d;
		}();
		return base;
	}

	static std::string pubOf(const Doc& d) { return d.offlineKey.publicPem.toStdString(); }
	static std::string saltOf(const char* pc) { return std::string("pcs-") + pc; }
	static std::string hwOf(const char* pc) { return HW::generate(HW::Default, saltOf(pc)); }
	static std::string keyOf(const char* pc) { return HW::generateMachineKey(HW::Default, saltOf(pc)); }
	static QString codeOf(const char* pc) { return QString::fromStdString(HW::makeLicenseRequest(HW::Default, saltOf(pc))); }
	static LicenseTool::PcRequest pc(const char* name, const QString& text) { return { name, text, QString() }; }
	static LicenseTool::PcRequest kept(const char* name, const char* pcId) { return { name, QString(), QString::fromStdString(hwOf(pcId)) }; }

	static LicenseTool::OfflineIssue listIssue(std::initializer_list<const char*> pcs)
	{
		LicenseTool::OfflineIssue is;
		for (const char* p : pcs)
			is.pcs.append(pc((std::string("PC ") + p).c_str(), codeOf(p)));
		is.validUntil = "2999-12-31";
		return is;
	}

	TEST_FUNCTION(formatRoundTrip)
	{
		TEST_START;
		Doc d = baseDoc();
		d.licenses.append(LicenseTool::LicenseRecord());
		d.licenses.last().hash = QString(64, 'a');
		d.licenses.last().licenseId = "X";
		QJsonObject j = d.toJson();
		TEST_ASSERT(j["format"].toInt() == 1 && !j["licenses"].toArray()[0].toObject().contains("pcs"));
		Doc back;
		TEST_ASSERT(Doc::fromJson(j, back) && back.toJson() == j);

		d.licenses.last().pcs.append({ "Office", QString(64, 'b') });
		d.licenses.last().pcs.append({ "Lab", QString(64, 'c') });
		j = d.toJson();
		TEST_ASSERT(j["format"].toInt() == 2 && j["licenses"].toArray()[0].toObject()["pcs"].toArray().size() == 2);
		TEST_ASSERT(Doc::fromJson(j, back) && back.toJson() == j && back.licenses[0].pcs.size() == 2 && back.licenses[0].pcs[1].name == "Lab");
		j["format"] = 3;
		TEST_ASSERT(!Doc::fromJson(j, back));
	}

	TEST_FUNCTION(readerRules)
	{
		TEST_START;
		Doc d = baseDoc();
		d.licenses.append(LicenseTool::LicenseRecord());
		d.licenses.last().hash = QString(64, 'a');
		d.licenses.last().pcs.append({ "Office", QString(64, 'b') });
		auto readsWith = [&](const QJsonArray& pcs) {
			QJsonObject j = d.toJson();
			QJsonArray lics = j["licenses"].toArray();
			QJsonObject l = lics[0].toObject();
			l["pcs"] = pcs;
			lics[0] = l;
			j["licenses"] = lics;
			Doc back;
			return Doc::fromJson(j, back);
		};
		auto one = [](const QString& name, const QString& id) {
			QJsonObject o;
			o["name"] = name;
			o["hardwareId"] = id;
			return o;
		};
		const QString a(64, 'a'), b(64, 'b');
		TEST_ASSERT(readsWith({ one("A", a), one("B", b) }));
		TEST_ASSERT(!readsWith({ one("A", a), one("a", b) }));        // names unique, any case
		TEST_ASSERT(!readsWith({ one("A", a), one("B", a) }));        // ids unique
		TEST_ASSERT(!readsWith({ one("", a) }));
		TEST_ASSERT(!readsWith({ one(" A", a) }));                    // trimmed
		TEST_ASSERT(!readsWith({ one(QString(65, 'x'), a) }));
		TEST_ASSERT(readsWith({ one(QString(64, 'x'), a) }));
		TEST_ASSERT(!readsWith({ one("A", QString(63, 'a')) }));
		TEST_ASSERT(!readsWith({ one("A", QString(64, 'A')) }));
		QJsonArray many;
		for (int i = 0; i < 251; ++i)
			many.append(one(QString("pc%1").arg(i), QString("%1").arg(i, 64, 16, QChar('0'))));
		TEST_ASSERT(!readsWith(many));
		many.removeLast();
		TEST_ASSERT(readsWith(many));
	}

	TEST_FUNCTION(issueAndCheck)
	{
		TEST_START;
		Doc d = baseDoc();
		LicenseTool::OfflineIssue is = listIssue({ "b", "a", "c" });
		is.pcs[2].requestText = QString::fromStdString(hwOf("c"));   // a bare hardware id
		LicenseTool::IssueResult r = LicenseTool::issueOfflineLicense(d, is);
		TEST_ASSERT(r.ok);
		TEST_ASSERT(r.note.contains("PC 'PC c'") && r.note.contains("deriveSecret"));
		const LicenseTool::LicenseRecord& rec = d.licenses[0];
		TEST_ASSERT(rec.pcs.size() == 3 && rec.seats == 3 && rec.hardwareId.isEmpty() && rec.pcs[0].name == "PC b");
		TEST_ASSERT(rec.history.size() == 2 && rec.history[1].detail == "bound to 3 PCs");

		L lic;
		TEST_ASSERT(lic.loadFromString(r.fileText.toStdString()) && lic.getSchema() == 4 && lic.getSeats().size() == 3);
		for (const char* p : { "a", "b", "c" })
			TEST_ASSERT(lic.check(pubOf(d), hwOf(p)) == VR::valid);
		TEST_ASSERT(lic.check(pubOf(d), hwOf("other")) == VR::wrongMachine);
		TEST_ASSERT(lic.check(pubOf(d), std::string(64, 'e')) == VR::wrongMachine);
		const std::string app = d.appKeyHex.toStdString();
		TEST_ASSERT(lic.unwrapAppKey(keyOf("a")) == app && lic.unwrapAppKey(keyOf("b")) == app);
		TEST_ASSERT(lic.unwrapAppKey(keyOf("c")).empty() && lic.unwrapAppKey(keyOf("other")).empty());
	}

	TEST_FUNCTION(issueRefusals)
	{
		TEST_START;
		Doc d = baseDoc();
		d.appKeyHex.clear();
		auto refused = [&](LicenseTool::OfflineIssue is, QString* msg = nullptr) {
			LicenseTool::IssueResult r = LicenseTool::issueOfflineLicense(d, is);
			if (msg)
				*msg = r.error;
			return !r.ok && !r.error.isEmpty() && d.licenses.isEmpty() && d.appKeyHex.isEmpty();
		};
		QString msg;
		LicenseTool::OfflineIssue is = listIssue({ "a", "b" });

		// duplicates: name (any case) and hardware id, each names the PCs
		LicenseTool::OfflineIssue dup = is;
		dup.pcs[1].name = "pc a";
		TEST_ASSERT(refused(dup, &msg) && msg.contains("'pc a'") && msg.contains("twice"));
		dup = is;
		dup.pcs[1].requestText = codeOf("a");
		TEST_ASSERT(refused(dup, &msg) && msg.contains("'PC b'") && msg.contains("'PC a'") && msg.contains("hardware id"));

		// a typo names the PC
		LicenseTool::OfflineIssue typo = is;
		typo.pcs[1].requestText[12] = typo.pcs[1].requestText[12] == 'A' ? 'B' : 'A';
		TEST_ASSERT(refused(typo, &msg) && msg.contains("PC b") && msg.contains("typo"));
		LicenseTool::OfflineIssue junk = is;
		junk.pcs[0].requestText = "garbage";
		TEST_ASSERT(refused(junk, &msg) && msg.contains("PC a"));

		// wrong component mask
		LicenseTool::OfflineIssue mask = is;
		mask.pcs[1].requestText = QString::fromStdString(HW::makeLicenseRequest(HW::CpuInfo | HW::MachineGuid, saltOf("b")));
		TEST_ASSERT(refused(mask, &msg) && msg.contains("PC b") && msg.contains("components"));

		// names and counts
		LicenseTool::OfflineIssue noName = is;
		noName.pcs[0].name = "  ";
		TEST_ASSERT(refused(noName));
		noName.pcs[0].name = QString(65, 'x');
		TEST_ASSERT(refused(noName));
		LicenseTool::OfflineIssue both = is;
		both.bind = true;
		TEST_ASSERT(refused(both));
		both.bind = false;
		both.requestText = codeOf("c");
		TEST_ASSERT(refused(both));

		// 250 are fine (bare ids), 251 are refused
		LicenseTool::OfflineIssue big;
		for (int i = 0; i < 251; ++i)
			big.pcs.append(pc(QString("pc%1").arg(i).toUtf8().constData(), QString("%1").arg(i + 1, 64, 16, QChar('0'))));
		TEST_ASSERT(refused(big, &msg) && msg.contains("250"));
		big.pcs.removeLast();
		LicenseTool::IssueResult r = LicenseTool::issueOfflineLicense(d, big);
		TEST_ASSERT(r.ok && d.licenses[0].pcs.size() == 250 && r.fileText.size() < static_cast<int>(LicenseTool::kMaxLicenseFile));
		LicenseTool::FileCheck fc = LicenseTool::checkLicenseFile(d, r.fileText, QString(64, '0'));
		TEST_ASSERT(fc.loaded && fc.boundTo == "250 PCs" && fc.keyName == "offline key" && fc.matchedHash == r.hash);

		// the validator alone gives the same messages
		TEST_ASSERT(LicenseTool::validatePcRequests(baseDoc(), is.pcs).isEmpty());
		TEST_ASSERT(LicenseTool::validatePcRequests(baseDoc(), typo.pcs).contains("typo"));
		TEST_ASSERT(!LicenseTool::validatePcRequests(baseDoc(), QList<LicenseTool::PcRequest>()).isEmpty());
	}

	TEST_FUNCTION(profileRules)
	{
		TEST_START;
		Doc d = baseDoc();
		d.checks.tpmKey = "required";
		LicenseTool::IssueResult r = LicenseTool::issueOfflineLicense(d, listIssue({ "a" }));
		TEST_ASSERT(!r.ok && r.error.contains("TPM") && d.licenses.isEmpty());

		d = baseDoc();
		d.checks.tpmKey = "preferred";
		r = LicenseTool::issueOfflineLicense(d, listIssue({ "a" }));
		TEST_ASSERT(r.ok && r.note.contains("without a TPM key"));
		L lic;
		TEST_ASSERT(lic.loadFromString(r.fileText.toStdString()) && lic.getTpmPolicy() == L::TpmPolicy::none);

		d = baseDoc();
		d.checks.binding = "off";
		TEST_ASSERT(!LicenseTool::issueOfflineLicense(d, listIssue({ "a" })).ok);
		d = baseDoc();
		d.hardwareComponents = 0;
		TEST_ASSERT(!LicenseTool::issueOfflineLicense(d, listIssue({ "a" })).ok);

		// a list counts as bound for "binding required"
		d = baseDoc();
		TEST_ASSERT(LicenseTool::issueOfflineLicense(d, listIssue({ "a" })).ok);
		LicenseTool::CheckProfile bindReq;
		bindReq.binding = "required";
		TEST_ASSERT(LicenseTool::countNotMeetingProfile(d, bindReq) == 0);
		bindReq.tpmKey = "required";
		TEST_ASSERT(LicenseTool::countNotMeetingProfile(d, bindReq) == 1);
	}

	TEST_FUNCTION(reissueAddRemoveRename)
	{
		TEST_START;
		Doc d = baseDoc();
		LicenseTool::IssueResult r = LicenseTool::issueOfflineLicense(d, listIssue({ "a", "b" }));
		TEST_ASSERT(r.ok);
		const QString hash = d.licenses[0].hash;
		L first;
		TEST_ASSERT(first.loadFromString(r.fileText.toStdString()));
		auto wrapOf = [](const L& l, const std::string& hw) {
			for (const L::SeatEntry& e : l.getSeats())
				if (e.hardwareId == hw)
					return e.wrappedKey;
			return std::string("-");
		};

		// plain re-issue keeps the seats
		LicenseTool::IssueResult r2 = LicenseTool::reissueOfflineLicense(d, hash);
		L lic;
		TEST_ASSERT(r2.ok && lic.loadFromString(r2.fileText.toStdString()) && lic.getSchema() == 4 && lic.getSeats() == first.getSeats());

		// add c (new request), keep a, remove b
		LicenseTool::ReissueChanges ch;
		ch.setPcs = true;
		ch.pcs = { kept("PC a", "a"), pc("PC c", codeOf("c")) };
		r2 = LicenseTool::reissueOfflineLicense(d, hash, ch);
		TEST_ASSERT(r2.ok && r2.note.contains("until its end date"));
		TEST_ASSERT(lic.loadFromString(r2.fileText.toStdString()) && lic.getSeats().size() == 2);
		TEST_ASSERT(wrapOf(lic, hwOf("a")) == wrapOf(first, hwOf("a")) && !wrapOf(lic, hwOf("c")).empty() && wrapOf(lic, hwOf("c")) != "-");
		TEST_ASSERT(lic.check(pubOf(d), hwOf("a")) == VR::valid && lic.check(pubOf(d), hwOf("c")) == VR::valid);
		TEST_ASSERT(lic.check(pubOf(d), hwOf("b")) == VR::wrongMachine);
		TEST_ASSERT(first.check(pubOf(d), hwOf("b")) == VR::valid);   // the old file is not revoked
		TEST_ASSERT(lic.unwrapAppKey(keyOf("c")) == d.appKeyHex.toStdString());
		LicenseTool::LicenseRecord& rec = d.licenses[0];
		TEST_ASSERT(rec.pcs.size() == 2 && rec.pcs[0].name == "PC a" && rec.pcs[1].name == "PC c" && rec.seats == 2 && rec.file == r2.fileText);
		bool logged = false;
		for (const LicenseTool::HistoryEntry& h : rec.history)
			logged = logged || (h.action == "PCs changed" && h.detail.contains("added PC c") && h.detail.contains("removed PC b"));
		TEST_ASSERT(logged);

		// rename inside a re-issue and with renamePc: wrapped keys stay
		ch.pcs = { kept("Office", "a"), kept("PC c", "c") };
		const std::string wrapC = wrapOf(lic, hwOf("c"));
		r2 = LicenseTool::reissueOfflineLicense(d, hash, ch);
		TEST_ASSERT(r2.ok && r2.note.isEmpty() && lic.loadFromString(r2.fileText.toStdString()));
		TEST_ASSERT(wrapOf(lic, hwOf("c")) == wrapC && wrapOf(lic, hwOf("a")) == wrapOf(first, hwOf("a")));
		TEST_ASSERT(d.licenses[0].pcs[0].name == "Office");
		const QString fileBefore = d.licenses[0].file;
		QString err;
		TEST_ASSERT(LicenseTool::renamePc(d, hash, QString::fromStdString(hwOf("c")), "  Lab ", &err));
		TEST_ASSERT(d.licenses[0].pcs[1].name == "Lab" && d.licenses[0].file == fileBefore);
		TEST_ASSERT(!LicenseTool::renamePc(d, hash, QString::fromStdString(hwOf("c")), "office", &err));
		TEST_ASSERT(!LicenseTool::renamePc(d, hash, QString::fromStdString(hwOf("c")), "", &err));
		TEST_ASSERT(!LicenseTool::renamePc(d, hash, QString(64, '1'), "X", &err));
		TEST_ASSERT(LicenseTool::renamePc(d, hash, QString::fromStdString(hwOf("c")), "Lab"));   // same name: no-op

		// refused changes leave the record alone
		const LicenseTool::LicenseRecord before = d.licenses[0];
		ch.pcs = { kept("Office", "a"), pc("Bad", "garbage") };
		TEST_ASSERT(!LicenseTool::reissueOfflineLicense(d, hash, ch).ok);
		ch.pcs = { kept("Ghost", "b") };   // b is not a PC of the license any more: needs its request code
		TEST_ASSERT(!LicenseTool::reissueOfflineLicense(d, hash, ch).ok);
		ch.pcs.clear();
		TEST_ASSERT(!LicenseTool::reissueOfflineLicense(d, hash, ch).ok);
		TEST_ASSERT(d.licenses[0].file == before.file && d.licenses[0].pcs.size() == 2 && d.licenses[0].history.size() == before.history.size());

		// a classic license cannot take a PC list
		TEST_ASSERT(LicenseTool::issueOfflineLicense(d, LicenseTool::OfflineIssue()).ok);
		ch.pcs = { pc("PC a", codeOf("a")) };
		TEST_ASSERT(!LicenseTool::reissueOfflineLicense(d, d.licenses[1].hash, ch).ok);
	}

	TEST_FUNCTION(locksSearchAndFileCheck)
	{
		TEST_START;
		Doc d = baseDoc();
		TEST_ASSERT(!LicenseTool::hardwareSettingsLocked(d));
		LicenseTool::IssueResult r = LicenseTool::issueOfflineLicense(d, listIssue({ "a" }));
		TEST_ASSERT(r.ok && LicenseTool::hardwareSettingsLocked(d));

		// search: PC name (any case) and PC hardware id prefix / request code
		TEST_ASSERT(LicenseTool::searchProject(d, "pc a").licenseHashes == QStringList{ r.hash });
		TEST_ASSERT(LicenseTool::searchProject(d, QString::fromStdString(hwOf("a")).left(10)).licenseHashes == QStringList{ r.hash });
		TEST_ASSERT(LicenseTool::searchProject(d, codeOf("a")).licenseHashes == QStringList{ r.hash });
		TEST_ASSERT(LicenseTool::searchProject(d, "nothing like it").licenseHashes.isEmpty());

		// file check on a PC and elsewhere
		LicenseTool::FileCheck ok = LicenseTool::checkLicenseFile(d, r.fileText, QString::fromStdString(hwOf("a")));
		TEST_ASSERT(ok.loaded && ok.result == VR::valid && ok.boundTo == "1 PCs" && ok.keyName == "offline key" && ok.matchedHash == r.hash);
		LicenseTool::FileCheck other = LicenseTool::checkLicenseFile(d, r.fileText, QString::fromStdString(hwOf("b")));
		TEST_ASSERT(other.loaded && other.result == VR::wrongMachine);
	}

	TEST_FUNCTION(fileCheckAsksForAPc)
	{
		TEST_START;
		Doc d = baseDoc();
		LicenseTool::IssueResult r = LicenseTool::issueOfflineLicense(d, listIssue({ "a", "b" }));
		TEST_ASSERT(r.ok);
		QTemporaryDir dir;
		QFile f(dir.filePath("x.lic"));
		TEST_ASSERT(f.open(QIODevice::WriteOnly) && f.write(r.fileText.toUtf8()) > 0);
		f.close();
		LicenseTool::FileCheckReport none = LicenseTool::checkLicenseFileAt(d, dir.filePath("x.lic"));
		TEST_ASSERT(none.readable && !none.valid && none.text.contains("Bound to 2 PCs - choose a PC") && none.text.contains("PC a") && !none.text.contains("wrong machine"));
		LicenseTool::FileCheckReport pcA = LicenseTool::checkLicenseFileAt(d, dir.filePath("x.lic"), QString::fromStdString(hwOf("a")));
		TEST_ASSERT(pcA.valid);
		TEST_ASSERT(!LicenseTool::checkLicenseFileAt(d, dir.filePath("x.lic"), QString::fromStdString(hwOf("z"))).valid);
	}
};

TEST_INSTANTIATE(TST_ProjectPcs);

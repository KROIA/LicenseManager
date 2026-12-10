#pragma once

#include "UnitTest.h"
#include "LicenseManager.h"
#include "ProjectOps.h"
#include "ProjectStore.h"
#include "fixtures/SampleProject.h"
#include "TpmRequestCode.h"
#include <QCryptographicHash>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QThread>

/*
    Tests for the widget-free rules of the license tool: properties (spec 6), templates (7.5),
    customers (8), offline licenses (7.1, 7.4), states (7.3), delivery text (7.6), file check.
*/

class TST_ProjectOps : public UnitTest::Test
{
	TEST_CLASS(TST_ProjectOps)
public:
	TST_ProjectOps()
		: Test("TST_ProjectOps")
	{
		ADD_TEST(TST_ProjectOps::propertyKeys);
		ADD_TEST(TST_ProjectOps::propertyValues);
		ADD_TEST(TST_ProjectOps::propertyLimitAndDuplicates);
		ADD_TEST(TST_ProjectOps::propertyRulesWithoutLicenses);
		ADD_TEST(TST_ProjectOps::propertyRulesWithLicenses);
		ADD_TEST(TST_ProjectOps::propertyWarningTexts);
		ADD_TEST(TST_ProjectOps::templates);
		ADD_TEST(TST_ProjectOps::customersAndSearch);
		ADD_TEST(TST_ProjectOps::issueWithRequestCode);
		ADD_TEST(TST_ProjectOps::issueWithBareHardwareId);
		ADD_TEST(TST_ProjectOps::issueUnboundAndChecks);
		ADD_TEST(TST_ProjectOps::issueRejectsBadInput);
		ADD_TEST(TST_ProjectOps::reissue);
		ADD_TEST(TST_ProjectOps::stateOrder);
		ADD_TEST(TST_ProjectOps::delivery);
		ADD_TEST(TST_ProjectOps::fileCheck);
		ADD_TEST(TST_ProjectOps::noSecretsInRecords);
		ADD_TEST(TST_ProjectOps::oldProjectFileStillOpens);
		ADD_TEST(TST_ProjectOps::argumentsMayAliasTheDocument);
		ADD_TEST(TST_ProjectOps::bindRules);
		ADD_TEST(TST_ProjectOps::checkProfileRules);
		ADD_TEST(TST_ProjectOps::tpmIssuing);
		ADD_TEST(TST_ProjectOps::profileLockAndCount);
		ADD_TEST(TST_ProjectOps::endOfDay);
		ADD_TEST(TST_ProjectOps::endInThePastIsRefused);
		ADD_TEST(TST_ProjectOps::failedIssueUndoesTheAppKey);
		ADD_TEST(TST_ProjectOps::refusedReissueChangesNothing);
		ADD_TEST(TST_ProjectOps::offlineModeOff);
		ADD_TEST(TST_ProjectOps::fileCheckLegacyAndUnverified);
		ADD_TEST(TST_ProjectOps::assignAndDeleteLicense);
		ADD_TEST(TST_ProjectOps::enabledValuesOnly);
	}

private:
	using Doc = LicenseTool::ProjectDocument;
	using Prop = LicenseTool::Property;
	using L = LicenseManager::License;
	using HW = LicenseManager::HardwareId;
	using VR = LicenseManager::License::VerificationResult;

	static Prop prop(const char* key, const char* type, const char* def)
	{
		Prop p;
		p.key = key;
		p.type = type;
		p.defaultValue = def;
		return p;
	}

	// One project with an offline key (generated once, RSA is slow) and three properties.
	static Doc baseDoc()
	{
		static Doc base = [] {
			Doc d = LicenseTool::ProjectStore::newDocument("Ops Test", true, false);
			LicenseTool::addProperty(d, prop("edition.pro", "bool", "0"));
			LicenseTool::addProperty(d, prop("max.users", "int", "5"));
			LicenseTool::addProperty(d, prop("note", "text", ""));
			d.deliveryText = "Hello {customer} of {company}, your key {licenseId} is valid until {validUntil} for {seats} seat(s).";
			return d;
		}();
		return base;
	}

	static std::string pubOf(const Doc& d) { return d.offlineKey.publicPem.toStdString(); }
	static const char* salt() { return "ops-test"; }
	static std::string hwId() { return HW::generate(HW::Default, salt()); }
	static std::string machineKey() { return HW::generateMachineKey(HW::Default, salt()); }

	TEST_FUNCTION(propertyKeys)
	{
		TEST_START;
		Doc d;
		QString err;
		for (const char* good : { "a", "edition.pro", "lm", "lm_x", "a1_b.c" })
			TEST_ASSERT_M(LicenseTool::addProperty(d, prop(good, "text", ""), &err), good);
		TEST_ASSERT(LicenseTool::addProperty(d, prop(std::string(1, 'z').append(39, 'a').c_str(), "text", "")));   // 40 characters
		for (const char* bad : { "", "A", "1a", "_a", ".a", "a b", "a-b", "lm.x", "lm.", "edition.pro\n", "\xc3\xa4" })
			TEST_ASSERT_M(!LicenseTool::addProperty(d, prop(bad, "text", ""), &err), bad);
		TEST_ASSERT(!LicenseTool::addProperty(d, prop(std::string(1, 'z').append(40, 'a').c_str(), "text", "")));   // 41
		TEST_ASSERT(!LicenseTool::addProperty(d, prop("typ", "float", "")));
		TEST_ASSERT(LicenseTool::isReservedPropertyKey("lm.x") && !LicenseTool::isReservedPropertyKey("lm_x"));
	}

	TEST_FUNCTION(propertyValues)
	{
		TEST_START;
		using LicenseTool::validatePropertyValue;
		const Prop b = prop("b", "bool", "0"), i = prop("i", "int", "0"), t = prop("t", "text", "");
		for (const char* v : { "0", "1" })
			TEST_ASSERT(validatePropertyValue(b, v));
		for (const char* v : { "", "2", "true", "01", " 1", "1\n" })
			TEST_ASSERT_M(!validatePropertyValue(b, v), v);
		for (const char* v : { "0", "-1", "42", "007", "-0", "9223372036854775807", "-9223372036854775808" })
			TEST_ASSERT_M(validatePropertyValue(i, v), v);
		for (const char* v : { "", "+5", " 5", "5 ", "1.5", "1e3", "abc", "-", "--1", "0x10", "9223372036854775808", "-9223372036854775809", "5\n" })
			TEST_ASSERT_M(!validatePropertyValue(i, v), v);
		TEST_ASSERT(validatePropertyValue(t, ""));
		TEST_ASSERT(validatePropertyValue(t, QString(256, 'x')));
		TEST_ASSERT(!validatePropertyValue(t, QString(257, 'x')));
		// the default of a definition is checked the same way
		Doc d;
		TEST_ASSERT(!LicenseTool::addProperty(d, prop("k", "bool", "yes")));
		TEST_ASSERT(!LicenseTool::addProperty(d, prop("k", "int", "x")));
		// values of a license: every key must be defined
		Doc base = baseDoc();
		TEST_ASSERT(LicenseTool::validateValues(base, { { "edition.pro", "1" }, { "max.users", "10" } }));
		TEST_ASSERT(!LicenseTool::validateValues(base, { { "unknown", "1" } }));
		TEST_ASSERT(!LicenseTool::validateValues(base, { { "edition.pro", "2" } }));
	}

	TEST_FUNCTION(propertyLimitAndDuplicates)
	{
		TEST_START;
		Doc d;
		for (int n = 0; n < 64; ++n)
			TEST_ASSERT(LicenseTool::addProperty(d, prop(QString("p%1").arg(n).toUtf8().constData(), "text", "")));
		QString err;
		TEST_ASSERT(!LicenseTool::addProperty(d, prop("one.more", "text", ""), &err));
		TEST_ASSERT(err.contains("64"));
		TEST_ASSERT(LicenseTool::deleteProperty(d, "p3"));
		TEST_ASSERT(LicenseTool::addProperty(d, prop("one.more", "text", "")));
		TEST_ASSERT(!LicenseTool::addProperty(d, prop("p5", "text", "")));   // duplicate
		TEST_ASSERT(d.properties.last().addedAt.size() == 19 && !d.properties.last().retired);
	}

	TEST_FUNCTION(propertyRulesWithoutLicenses)
	{
		TEST_START;
		Doc d = baseDoc();
		LicenseTool::Template t;
		t.name = "Pro";
		t.values["edition.pro"] = "1";
		TEST_ASSERT(LicenseTool::addTemplate(d, t));
		TEST_ASSERT(d.licenses.isEmpty());

		// key rename follows into the templates, type change keeps only valid template values
		Prop renamed = d.properties[0];
		renamed.key = "edition.premium";
		TEST_ASSERT(LicenseTool::changeProperty(d, "edition.pro", renamed));
		TEST_ASSERT(d.templates[0].values.contains("edition.premium") && !d.templates[0].values.contains("edition.pro"));
		TEST_ASSERT(!LicenseTool::changeProperty(d, "edition.premium", prop("max.users", "bool", "0")));   // key taken
		Prop retyped = renamed;
		retyped.type = "int";
		retyped.defaultValue = "0";
		TEST_ASSERT(LicenseTool::changeProperty(d, "edition.premium", retyped));
		TEST_ASSERT(d.properties[0].type == "int" && d.templates[0].values["edition.premium"] == "1");
		retyped.type = "bool";
		retyped.defaultValue = "0";
		TEST_ASSERT(LicenseTool::changeProperty(d, "edition.premium", retyped));
		Prop reserved = retyped;
		reserved.key = "lm.edition";
		TEST_ASSERT(!LicenseTool::changeProperty(d, "edition.premium", reserved));
		TEST_ASSERT(!LicenseTool::changeProperty(d, "nope", retyped));
		// addedAt is kept
		TEST_ASSERT(d.properties[0].addedAt.size() == 19);
		// delete removes it from the templates
		TEST_ASSERT(LicenseTool::deleteProperty(d, "edition.premium"));
		TEST_ASSERT(d.templates[0].values.isEmpty());
	}

	TEST_FUNCTION(propertyRulesWithLicenses)
	{
		TEST_START;
		Doc d = baseDoc();
		LicenseTool::OfflineIssue is;
		is.values["edition.pro"] = "1";
		TEST_ASSERT(LicenseTool::issueOfflineLicense(d, is).ok);
		QString err;

		// key and type are locked
		Prop p = d.properties[0];
		p.key = "edition.other";
		TEST_ASSERT(!LicenseTool::changeProperty(d, "edition.pro", p, &err));
		p = d.properties[0];
		p.type = "int";
		TEST_ASSERT(!LicenseTool::changeProperty(d, "edition.pro", p, &err));
		// default, label and description can change
		p = d.properties[0];
		p.defaultValue = "1";
		p.label = "Pro edition";
		p.description = "Unlocks export";
		TEST_ASSERT(LicenseTool::changeProperty(d, "edition.pro", p));
		TEST_ASSERT(d.properties[0].defaultValue == "1" && d.properties[0].label == "Pro edition");
		// used: not deletable, but retirable (and back)
		TEST_ASSERT(LicenseTool::propertyUsedByLicense(d, "edition.pro"));
		TEST_ASSERT(!LicenseTool::deleteProperty(d, "edition.pro", &err));
		TEST_ASSERT(LicenseTool::setPropertyRetired(d, "edition.pro", true));
		TEST_ASSERT(d.properties[0].retired);
		TEST_ASSERT(LicenseTool::setPropertyRetired(d, "edition.pro", false));
		// unused: deletable even though licenses exist; new properties can still be added (6.3)
		TEST_ASSERT(LicenseTool::deleteProperty(d, "note"));
		TEST_ASSERT(LicenseTool::addProperty(d, prop("late.feature", "bool", "0")));
	}

	TEST_FUNCTION(propertyWarningTexts)
	{
		TEST_START;
		const Prop off = prop("f", "bool", "0"), on = prop("f", "bool", "1");
		TEST_ASSERT(LicenseTool::propertyWarnings(nullptr, off).isEmpty());
		TEST_ASSERT(LicenseTool::propertyWarnings(nullptr, on).size() == 1);
		QStringList w = LicenseTool::propertyWarnings(&off, on);
		TEST_ASSERT(w.size() == 2);   // changed default and on by default
		TEST_ASSERT(LicenseTool::propertyWarnings(&off, off).isEmpty());
		Prop i0 = prop("n", "int", "1"), i1 = prop("n", "int", "2");
		TEST_ASSERT(LicenseTool::propertyWarnings(&i0, i1).size() == 1);
	}

	TEST_FUNCTION(templates)
	{
		TEST_START;
		Doc d = baseDoc();
		QString err;
		LicenseTool::Template t;
		t.name = "Pro, 1 year";
		t.kind = "offline";
		t.validDays = 30;
		t.values["edition.pro"] = "1";
		TEST_ASSERT(LicenseTool::addTemplate(d, t, &err));
		TEST_ASSERT(!LicenseTool::addTemplate(d, t, &err));   // same name
		LicenseTool::Template upper = t;
		upper.name = "PRO, 1 YEAR";
		TEST_ASSERT(!LicenseTool::addTemplate(d, upper, &err));   // case-insensitive
		LicenseTool::Template bad = t;
		bad.name = "bad";
		bad.values["unknown"] = "1";
		TEST_ASSERT(!LicenseTool::addTemplate(d, bad, &err));
		bad.values.clear();
		bad.values["edition.pro"] = "yes";
		TEST_ASSERT(!LicenseTool::addTemplate(d, bad, &err));
		bad.values.clear();
		bad.kind = "online";
		bad.seats = 0;
		TEST_ASSERT(!LicenseTool::addTemplate(d, bad, &err));   // online needs a seat
		bad.seats = 3;
		bad.validDays = 0;
		TEST_ASSERT(LicenseTool::addTemplate(d, bad, &err));
		LicenseTool::Template wrongKind = t;
		wrongKind.kind = "cloud";
		wrongKind.name = "x";
		TEST_ASSERT(!LicenseTool::addTemplate(d, wrongKind, &err));
		LicenseTool::Template nameless = t;
		nameless.name = "  ";
		TEST_ASSERT(!LicenseTool::addTemplate(d, nameless, &err));

		// apply: a copy; the end date is today + validDays
		LicenseTool::LicenseDraft draft;
		TEST_ASSERT(LicenseTool::draftFromTemplate(d, "pro, 1 year", draft, &err, "2026-01-01T00:00:00"));
		TEST_ASSERT(draft.kind == "offline" && draft.templateName == "Pro, 1 year");
		TEST_ASSERT(draft.validUntil == "2026-01-31T23:59:59" && draft.values["edition.pro"] == "1");
		TEST_ASSERT(LicenseTool::draftFromTemplate(d, "bad", draft, &err));
		TEST_ASSERT(draft.validUntil.isEmpty() && draft.seats == 3 && draft.kind == "online");
		TEST_ASSERT(!LicenseTool::draftFromTemplate(d, "missing", draft, &err));

		// a retired property is not passed on to new licenses; the template keeps the value for un-retiring
		TEST_ASSERT(LicenseTool::setPropertyRetired(d, "edition.pro", true, &err));
		TEST_ASSERT(LicenseTool::draftFromTemplate(d, "Pro, 1 year", draft, &err));
		TEST_ASSERT(!draft.values.contains("edition.pro"));
		TEST_ASSERT(d.templates[0].values.value("edition.pro") == "1");
		TEST_ASSERT(LicenseTool::setPropertyRetired(d, "edition.pro", false, &err));
		TEST_ASSERT(LicenseTool::draftFromTemplate(d, "Pro, 1 year", draft, &err) && draft.values.value("edition.pro") == "1");

		// a license made from the template is not touched by later template changes
		LicenseTool::draftFromTemplate(d, "Pro, 1 year", draft, &err);
		LicenseTool::OfflineIssue is;
		is.values = draft.values;
		is.templateName = draft.templateName;
		TEST_ASSERT(LicenseTool::issueOfflineLicense(d, is).ok);
		LicenseTool::Template changed = t;
		changed.values["edition.pro"] = "0";
		TEST_ASSERT(LicenseTool::changeTemplate(d, "Pro, 1 year", changed, &err));
		TEST_ASSERT(d.licenses[0].values["edition.pro"] == "1");
		LicenseTool::Template renamed = changed;
		renamed.name = "bad";   // exists
		TEST_ASSERT(!LicenseTool::changeTemplate(d, "Pro, 1 year", renamed, &err));
		renamed.name = "Pro";
		TEST_ASSERT(LicenseTool::changeTemplate(d, "Pro, 1 year", renamed, &err));
		TEST_ASSERT(!LicenseTool::deleteTemplate(d, "Pro, 1 year"));
		TEST_ASSERT(LicenseTool::deleteTemplate(d, "pro"));
		TEST_ASSERT(d.templates.size() == 1);
		TEST_ASSERT(d.licenses[0].templateName == "Pro, 1 year");   // the record keeps its text
	}

	TEST_FUNCTION(customersAndSearch)
	{
		TEST_START;
		Doc d = baseDoc();
		QString err;
		LicenseTool::Customer none;
		TEST_ASSERT(LicenseTool::addCustomer(d, none, &err).isEmpty());
		TEST_ASSERT(d.customers.isEmpty());

		LicenseTool::Customer alice;
		alice.name = "Alice Example";
		alice.company = "Acme Corp";
		alice.email = "alice@acme.example";
		alice.orderRef = "PO-4711";
		alice.notes = "Prefers invoices by mail";
		QString aliceId = LicenseTool::addCustomer(d, alice, &err);
		TEST_ASSERT(!aliceId.isEmpty() && d.customers[0].created.size() == 19);
		LicenseTool::Customer bob;
		bob.company = "Bob's Garage";
		QString bobId = LicenseTool::addCustomer(d, bob);
		TEST_ASSERT(!bobId.isEmpty() && bobId != aliceId);
		LicenseTool::Customer longName;
		longName.name = QString(257, 'x');
		TEST_ASSERT(LicenseTool::addCustomer(d, longName, &err).isEmpty());

		// licenses: one for Alice (bound to a request), one unassigned
		LicenseTool::OfflineIssue is;
		is.customerId = aliceId;
		is.bind = true;
		is.requestText = QString::fromStdString(HW::makeLicenseRequest(HW::Default, salt()));
		LicenseTool::IssueResult a = LicenseTool::issueOfflineLicense(d, is);
		TEST_ASSERT(a.ok);
		LicenseTool::OfflineIssue is2;
		LicenseTool::IssueResult u = LicenseTool::issueOfflineLicense(d, is2);
		TEST_ASSERT(u.ok);
		const QString licenseId = d.licenses[0].licenseId;
		TEST_ASSERT(d.licenses[0].customerId == aliceId && d.licenses[1].customerId.isEmpty());

		using LicenseTool::searchProject;
		TEST_ASSERT(searchProject(d, "").customerIds.isEmpty() && searchProject(d, "   ").licenseHashes.isEmpty());
		for (const char* q : { "alice", "EXAMPLE", "acme", "alice@acme", "po-4711", "invoices by" })
		{
			LicenseTool::SearchResult r = searchProject(d, q);
			TEST_ASSERT_M(r.customerIds == QStringList({ aliceId }), q);
			TEST_ASSERT_M(r.licenseHashes == QStringList({ a.hash }), q);   // her licenses come along
		}
		TEST_ASSERT(searchProject(d, "garage").customerIds == QStringList({ bobId }));
		TEST_ASSERT(searchProject(d, "garage").licenseHashes.isEmpty());
		TEST_ASSERT(searchProject(d, "nobody").customerIds.isEmpty());

		// license id: with dashes, lower case, partial
		QString grouped = QString::fromStdString(L::formatProductKey(licenseId.toStdString()));
		TEST_ASSERT(searchProject(d, grouped).licenseHashes == QStringList({ a.hash }));
		TEST_ASSERT(searchProject(d, grouped.toLower()).licenseHashes == QStringList({ a.hash }));
		TEST_ASSERT(searchProject(d, licenseId).licenseHashes == QStringList({ a.hash }));
		TEST_ASSERT(searchProject(d, licenseId.left(6)).licenseHashes.contains(a.hash));
		// hash prefix (8 or more) and hardware id prefix (8 or more)
		TEST_ASSERT(searchProject(d, a.hash.left(8)).licenseHashes == QStringList({ a.hash }));
		TEST_ASSERT(searchProject(d, a.hash.left(7)).licenseHashes.isEmpty());
		QString hw = QString::fromStdString(hwId());
		TEST_ASSERT(searchProject(d, hw.left(8)).licenseHashes == QStringList({ a.hash }));
		TEST_ASSERT(searchProject(d, hw.left(7)).licenseHashes.isEmpty());
		// request code and bare hardware id find the license bound to that machine
		TEST_ASSERT(searchProject(d, is.requestText).licenseHashes == QStringList({ a.hash }));
		TEST_ASSERT(searchProject(d, hw).licenseHashes == QStringList({ a.hash }));

		// delete: refused while licenses are assigned
		TEST_ASSERT(!LicenseTool::deleteCustomer(d, aliceId, &err));
		TEST_ASSERT(LicenseTool::deleteCustomer(d, bobId));
		TEST_ASSERT(!LicenseTool::deleteCustomer(d, bobId));
		// change keeps id and created
		LicenseTool::Customer renamed = alice;
		renamed.name = "Alice B.";
		TEST_ASSERT(LicenseTool::changeCustomer(d, aliceId, renamed));
		TEST_ASSERT(d.customers[0].id == aliceId && d.customers[0].name == "Alice B." && d.customers[0].created.size() == 19);
		TEST_ASSERT(!LicenseTool::changeCustomer(d, aliceId, none));
		TEST_ASSERT(!LicenseTool::changeCustomer(d, "missing", alice));
	}

	TEST_FUNCTION(issueWithRequestCode)
	{
		TEST_START;
		Doc d = baseDoc();
		LicenseTool::Customer c;
		c.name = "Carol";
		c.company = "Carol Ltd";
		const QString cid = LicenseTool::addCustomer(d, c);
		LicenseTool::OfflineIssue is;
		is.customerId = cid;
		is.bind = true;
		is.requestText = QString::fromStdString(HW::makeLicenseRequest(HW::Default, salt()));
		is.validFrom = "2020-01-01";
		is.validUntil = "2999-12-31";
		is.templateName = "T";
		is.values["edition.pro"] = "1";
		is.values["max.users"] = "25";
		TEST_ASSERT(!is.requestText.isEmpty());
		LicenseTool::IssueResult r = LicenseTool::issueOfflineLicense(d, is);
		TEST_ASSERT(r.ok);
		TEST_ASSERT(d.licenses.size() == 1);
		const LicenseTool::LicenseRecord& rec = d.licenses[0];
		TEST_ASSERT(rec.hash == r.hash && rec.file == r.fileText && rec.kind == "offline");
		TEST_ASSERT(rec.licenseId.size() == 25 && rec.hardwareId.toStdString() == hwId() && rec.wrappedKey);
		TEST_ASSERT(rec.hash == QString::fromLatin1(QCryptographicHash::hash(rec.licenseId.toUtf8(), QCryptographicHash::Sha256).toHex()));
		TEST_ASSERT(rec.values == is.values && rec.validUntil == "2999-12-31T23:59:59" && rec.templateName == "T");
		TEST_ASSERT(rec.history.size() == 2 && rec.history[0].action == "created" && rec.history[1].action == "file issued");

		// the file: read back, check with the project's public key and this machine
		L lic;
		TEST_ASSERT(lic.loadFromString(r.fileText.toStdString()));
		TEST_ASSERT(lic.getSchema() == 3 && lic.getLicenseId() == rec.licenseId.toStdString());
		TEST_ASSERT(lic.getName() == "Carol");   // customer name by default
		TEST_ASSERT(lic.check(pubOf(d), hwId()) == VR::valid);
		TEST_ASSERT(lic.check(pubOf(d), std::string(64, 'f')) == VR::wrongMachine);
		TEST_ASSERT(lic.getIntProperty("max.users", 0) == 25 && lic.getBoolProperty("edition.pro", false));
		TEST_ASSERT(lic.getNonce().size() == 32 && !lic.getIssuedAt().empty());
		// the wrapped application key opens with this machine's key only
		TEST_ASSERT(lic.unwrapAppKey(machineKey()) == d.appKeyHex.toStdString());
		TEST_ASSERT(lic.unwrapAppKey(HW::generateMachineKey(HW::Default, "another")).empty());
		// another project's key does not verify it
		TEST_ASSERT(lic.check(L::getPublicKeyFromPrivateKey(L::generatePrivateKey()), hwId()) == VR::invalidSignature);
	}

	TEST_FUNCTION(issueWithBareHardwareId)
	{
		TEST_START;
		Doc d = baseDoc();
		LicenseTool::OfflineIssue is;
		is.bind = true;
		is.requestText = "  " + QString::fromStdString(hwId()) + "\n";
		is.name = "Explicit name";
		LicenseTool::IssueResult r = LicenseTool::issueOfflineLicense(d, is);
		TEST_ASSERT(r.ok);
		TEST_ASSERT(d.licenses[0].hardwareId.toStdString() == hwId() && !d.licenses[0].wrappedKey);
		L lic;
		TEST_ASSERT(lic.loadFromString(r.fileText.toStdString()));
		TEST_ASSERT(lic.getName() == "Explicit name" && lic.getWrappedKey().empty());
		TEST_ASSERT(lic.check(pubOf(d), hwId()) == VR::valid);
		TEST_ASSERT(lic.check(pubOf(d), std::string(64, 'e')) == VR::wrongMachine);
		TEST_ASSERT(lic.check(pubOf(d), std::string()) == VR::wrongMachine);
	}

	TEST_FUNCTION(issueUnboundAndChecks)
	{
		TEST_START;
		Doc d = baseDoc();
		d.appKeyHex.clear();   // the app key is created once when a wrapped key is needed
		LicenseTool::OfflineIssue plain;
		LicenseTool::IssueResult r = LicenseTool::issueOfflineLicense(d, plain);
		TEST_ASSERT(r.ok && d.appKeyHex.isEmpty());   // nothing to wrap: no key created
		L lic;
		TEST_ASSERT(lic.loadFromString(r.fileText.toStdString()));
		TEST_ASSERT(lic.getHardwareId().empty() && lic.check(pubOf(d)) == VR::valid);

		LicenseTool::OfflineIssue wrap;
		wrap.bind = true;
		wrap.requestText = QString::fromStdString(HW::makeLicenseRequest(HW::Default, salt()));
		TEST_ASSERT(LicenseTool::issueOfflineLicense(d, wrap).ok);
		const QString app = d.appKeyHex;
		TEST_ASSERT(app.size() == 64);
		TEST_ASSERT(LicenseTool::issueOfflineLicense(d, wrap).ok);
		TEST_ASSERT(d.appKeyHex == app);   // once per project
		TEST_ASSERT(d.licenses.size() == 3 && d.licenses[1].licenseId != d.licenses[2].licenseId);
		TEST_ASSERT(d.licenses[1].file != d.licenses[2].file);
	}

	TEST_FUNCTION(issueRejectsBadInput)
	{
		TEST_START;
		Doc d = baseDoc();
		d.appKeyHex.clear();
		LicenseTool::IssueResult r;
		auto fails = [&](LicenseTool::OfflineIssue is) {
			r = LicenseTool::issueOfflineLicense(d, is);
			return !r.ok && !r.error.isEmpty() && d.licenses.isEmpty() && d.appKeyHex.isEmpty();
		};
		LicenseTool::OfflineIssue is;
		is.bind = true;
		is.requestText = "LMREQ1:not-a-code";
		TEST_ASSERT(fails(is));
		is.bind = true;
		is.requestText = LicenseManager::HardwareId::makeLicenseRequest().empty() ? QString() : QString::fromStdString(LicenseManager::HardwareId::makeLicenseRequest());
		if (!is.requestText.isEmpty())
		{
			is.requestText[12] = is.requestText[12] == 'A' ? 'B' : 'A';
			TEST_ASSERT(fails(is) && r.error.contains("typo"));
		}
		is.requestText = QString(64, 'F');   // upper case is not a hardware id
		TEST_ASSERT(fails(is));
		is = LicenseTool::OfflineIssue();
		is.values["unknown"] = "1";
		TEST_ASSERT(fails(is));
		is = LicenseTool::OfflineIssue();
		is.values["edition.pro"] = "maybe";
		TEST_ASSERT(fails(is));
		is = LicenseTool::OfflineIssue();
		is.validUntil = "soon";
		TEST_ASSERT(fails(is));
		is.validUntil = "2026-13-45";
		TEST_ASSERT(fails(is));
		is = LicenseTool::OfflineIssue();
		is.validFrom = "2030-01-01";
		is.validUntil = "2029-01-01";
		TEST_ASSERT(fails(is));
		is = LicenseTool::OfflineIssue();
		is.customerId = "missing";
		TEST_ASSERT(fails(is));
		// no offline key
		Doc keyless = baseDoc();
		keyless.offlineKey = LicenseTool::KeyPair();
		TEST_ASSERT(!LicenseTool::issueOfflineLicense(keyless, LicenseTool::OfflineIssue()).ok);
		TEST_ASSERT(keyless.licenses.isEmpty());
	}

	TEST_FUNCTION(reissue)
	{
		TEST_START;
		Doc d = baseDoc();
		LicenseTool::OfflineIssue is;
		is.bind = true;
		is.requestText = QString::fromStdString(HW::makeLicenseRequest(HW::Default, salt()));
		is.values["edition.pro"] = "0";
		is.validUntil = "2999-12-31";
		LicenseTool::IssueResult first = LicenseTool::issueOfflineLicense(d, is);
		TEST_ASSERT(first.ok);
		L oldFile;
		TEST_ASSERT(oldFile.loadFromString(first.fileText.toStdString()));
		QThread::msleep(1100);   // issuedAt has second resolution

		LicenseTool::ReissueChanges ch;
		ch.setValues = true;
		ch.values["edition.pro"] = "1";
		ch.values["note"] = "hello";
		ch.setValidity = true;
		ch.validUntil = "2998-12-31";
		LicenseTool::IssueResult second = LicenseTool::reissueOfflineLicense(d, first.hash, ch);
		TEST_ASSERT(second.ok && second.hash == first.hash && d.licenses.size() == 1);
		L newFile;
		TEST_ASSERT(newFile.loadFromString(second.fileText.toStdString()));
		TEST_ASSERT(newFile.getLicenseId() == oldFile.getLicenseId());
		TEST_ASSERT(newFile.getIssuedAt() != oldFile.getIssuedAt() && newFile.getNonce() != oldFile.getNonce());
		TEST_ASSERT(newFile.getHardwareId() == oldFile.getHardwareId() && newFile.getWrappedKey() == oldFile.getWrappedKey());
		TEST_ASSERT(newFile.getBoolProperty("edition.pro", false) && newFile.getTextProperty("note", "") == "hello");
		TEST_ASSERT(newFile.getValidUntil() == "2998-12-31T23:59:59");
		TEST_ASSERT(newFile.check(pubOf(d), hwId()) == VR::valid);
		TEST_ASSERT(newFile.unwrapAppKey(machineKey()) == d.appKeyHex.toStdString());
		TEST_ASSERT(oldFile.check(pubOf(d), hwId()) == VR::valid);   // the old file stays valid
		const LicenseTool::LicenseRecord& rec = d.licenses[0];
		TEST_ASSERT(rec.file == second.fileText && rec.values == ch.values && rec.validUntil == "2998-12-31T23:59:59");
		QStringList actions;
		for (const auto& h : rec.history)
			actions << h.action;
		TEST_ASSERT(actions == QStringList({ "created", "file issued", "properties changed", "validity changed", "re-issued" }));
		TEST_ASSERT(rec.history[2].detail == "edition.pro, note");

		// without changes: only issuedAt and nonce change
		QThread::msleep(1100);
		LicenseTool::IssueResult third = LicenseTool::reissueOfflineLicense(d, first.hash);
		TEST_ASSERT(third.ok);
		L thirdFile;
		TEST_ASSERT(thirdFile.loadFromString(third.fileText.toStdString()));
		TEST_ASSERT(thirdFile.getLicenseId() == oldFile.getLicenseId() && thirdFile.getNonce() != newFile.getNonce());
		TEST_ASSERT(thirdFile.getIssuedAt() != newFile.getIssuedAt());
		TEST_ASSERT(d.licenses[0].history.size() == 6);

		// refused: invalid changes, unknown, legacy, other kinds
		LicenseTool::ReissueChanges bad;
		bad.setValues = true;
		bad.values["edition.pro"] = "x";
		TEST_ASSERT(!LicenseTool::reissueOfflineLicense(d, first.hash, bad).ok);
		TEST_ASSERT(!LicenseTool::reissueOfflineLicense(d, "missing").ok);
		d.licenses[0].legacy = true;
		TEST_ASSERT(!LicenseTool::reissueOfflineLicense(d, first.hash).ok);
		d.licenses[0].legacy = false;
		d.licenses[0].kind = "online";
		TEST_ASSERT(!LicenseTool::reissueOfflineLicense(d, first.hash).ok);
	}

	TEST_FUNCTION(argumentsMayAliasTheDocument)
	{
		TEST_START;
		// delete: the key is a reference into doc.properties, which the call modifies
		Doc d = baseDoc();
		LicenseTool::Template t;
		t.name = "Pro";
		t.values["note"] = "x";
		TEST_ASSERT(LicenseTool::addTemplate(d, t));
		TEST_ASSERT(d.properties[2].key == "note");
		TEST_ASSERT(LicenseTool::deleteProperty(d, d.properties[2].key));
		TEST_ASSERT(d.properties.size() == 2 && d.templates[0].values.isEmpty());

		// rename: the key is a reference to the element that is overwritten
		d = baseDoc();
		TEST_ASSERT(LicenseTool::addTemplate(d, t));
		Prop renamed = d.properties[2];
		renamed.key = "remark";
		TEST_ASSERT(LicenseTool::changeProperty(d, d.properties[2].key, renamed));
		TEST_ASSERT(d.properties[2].key == "remark");
		TEST_ASSERT(d.templates[0].values.contains("remark") && !d.templates[0].values.contains("note"));
		TEST_ASSERT(LicenseTool::setPropertyRetired(d, d.properties[2].key, true) && d.properties[2].retired);

		// the changed definition itself may be an element of the list
		TEST_ASSERT(LicenseTool::changeProperty(d, "remark", d.properties[2]));

		// templates and customers
		LicenseTool::Template second = t;
		second.name = "Second";
		second.values.clear();
		second.values["remark"] = "y";
		TEST_ASSERT(LicenseTool::addTemplate(d, second));
		LicenseTool::Template renamedT = d.templates[0];
		renamedT.name = "First";
		TEST_ASSERT(LicenseTool::changeTemplate(d, d.templates[0].name, renamedT));
		TEST_ASSERT(d.templates[0].name == "First");
		TEST_ASSERT(LicenseTool::deleteTemplate(d, d.templates[0].name));
		TEST_ASSERT(d.templates.size() == 1 && d.templates[0].name == "Second");

		LicenseTool::Customer c;
		c.name = "Zed";
		LicenseTool::addCustomer(d, c);
		LicenseTool::Customer edited = d.customers[0];
		edited.company = "Zed Ltd";
		TEST_ASSERT(LicenseTool::changeCustomer(d, d.customers[0].id, edited));
		TEST_ASSERT(d.customers[0].company == "Zed Ltd");
		TEST_ASSERT(LicenseTool::deleteCustomer(d, d.customers[0].id) && d.customers.isEmpty());

		// re-issue: the hash is a reference into doc.licenses
		d = baseDoc();
		TEST_ASSERT(LicenseTool::issueOfflineLicense(d, LicenseTool::OfflineIssue()).ok);
		QThread::msleep(1100);
		TEST_ASSERT(LicenseTool::reissueOfflineLicense(d, d.licenses[0].hash).ok);
		QString hash = d.licenses[0].hash;
		TEST_ASSERT(LicenseTool::assignLicense(d, d.licenses[0].hash, QString()));
		TEST_ASSERT(LicenseTool::deleteLicenseRecord(d, d.licenses[0].hash) && d.licenses.isEmpty() && !hash.isEmpty());
	}

	TEST_FUNCTION(bindRules)
	{
		TEST_START;
		Doc d = baseDoc();
		LicenseTool::IssueResult r;
		auto refused = [&](LicenseTool::OfflineIssue is) {
			r = LicenseTool::issueOfflineLicense(d, is);
			return !r.ok && !r.error.isEmpty() && d.licenses.isEmpty();
		};
		const QString request = QString::fromStdString(HW::makeLicenseRequest(HW::Default, salt()));
		LicenseTool::OfflineIssue is;
		is.bind = true;
		TEST_ASSERT(refused(is));                 // bind without anything to bind to
		is.requestText = "  \n\t ";
		TEST_ASSERT(refused(is));                 // whitespace only
		is.bind = false;
		is.requestText = request;
		TEST_ASSERT(refused(is));                 // text without bind: ambiguous
		is.bind = true;
		is.requestText = "garbage";
		TEST_ASSERT(refused(is));                 // not a request
		// not bound: no text, no binding
		is = LicenseTool::OfflineIssue();
		TEST_ASSERT(LicenseTool::issueOfflineLicense(d, is).ok && d.licenses[0].hardwareId.isEmpty());
		// bound: with text
		is.bind = true;
		is.requestText = request;
		TEST_ASSERT(LicenseTool::issueOfflineLicense(d, is).ok && !d.licenses[1].hardwareId.isEmpty());
	}

	TEST_FUNCTION(endOfDay)
	{
		TEST_START;
		Doc d = baseDoc();
		LicenseTool::OfflineIssue is;
		is.bind = true;
		is.requestText = QString::fromStdString(hwId());
		is.validUntil = "2999-06-15";
		LicenseTool::IssueResult r = LicenseTool::issueOfflineLicense(d, is);
		TEST_ASSERT(r.ok && d.licenses[0].validUntil == "2999-06-15T23:59:59");
		L lic;
		TEST_ASSERT(lic.loadFromString(r.fileText.toStdString()) && lic.getValidUntil() == "2999-06-15T23:59:59");
		// valid through that day, expired one second later
		TEST_ASSERT(lic.check(pubOf(d), hwId(), "2999-06-15T23:59:59") == VR::valid);
		TEST_ASSERT(lic.check(pubOf(d), hwId(), "2999-06-16T00:00:00") == VR::expired);
		TEST_ASSERT(LicenseTool::checkLicenseFile(d, r.fileText, QString(), "2999-06-15T12:00:00").result == VR::valid);

		// a time of day is kept as entered; the start of the validity stays at 00:00
		LicenseTool::OfflineIssue timed;
		timed.validFrom = "2999-01-01";
		timed.validUntil = "2999-06-15T10:00:00";
		TEST_ASSERT(LicenseTool::issueOfflineLicense(d, timed).ok);
		TEST_ASSERT(d.licenses[1].validUntil == "2999-06-15T10:00:00" && d.licenses[1].validFrom == "2999-01-01");

		// re-issue: a new date-only end is normalized, an unchanged one is left alone
		LicenseTool::ReissueChanges ch;
		ch.setValidity = true;
		ch.validUntil = "2998-02-03";
		TEST_ASSERT(LicenseTool::reissueOfflineLicense(d, r.hash, ch).ok && d.licenses[0].validUntil == "2998-02-03T23:59:59");
		QThread::msleep(1100);
		TEST_ASSERT(LicenseTool::reissueOfflineLicense(d, r.hash).ok && d.licenses[0].validUntil == "2998-02-03T23:59:59");
		int validityEntries = 0;
		for (const auto& h : d.licenses[0].history)
			validityEntries += h.action == "validity changed";
		TEST_ASSERT(validityEntries == 1);
	}

	TEST_FUNCTION(endInThePastIsRefused)
	{
		TEST_START;
		Doc d = baseDoc();
		for (const char* until : { "2020-01-01", "2020-01-01T00:00:00" })
		{
			LicenseTool::OfflineIssue is;
			is.validUntil = until;
			LicenseTool::IssueResult r = LicenseTool::issueOfflineLicense(d, is);
			TEST_ASSERT_M(!r.ok && d.licenses.isEmpty(), until);
		}
		// re-issue of a license whose end has passed needs a new end
		LicenseTool::IssueResult first = LicenseTool::issueOfflineLicense(d, LicenseTool::OfflineIssue());
		TEST_ASSERT(first.ok);
		d.licenses[0].validUntil = "2020-01-01T23:59:59";
		const LicenseTool::LicenseRecord before = d.licenses[0];
		TEST_ASSERT(!LicenseTool::reissueOfflineLicense(d, first.hash).ok);
		TEST_ASSERT(d.licenses[0].file == before.file && d.licenses[0].history.size() == before.history.size());
		LicenseTool::ReissueChanges ch;
		ch.setValidity = true;
		ch.validUntil = "2999-01-01";
		TEST_ASSERT(LicenseTool::reissueOfflineLicense(d, first.hash, ch).ok);
	}

	TEST_FUNCTION(failedIssueUndoesTheAppKey)
	{
		TEST_START;
		Doc d = baseDoc();
		d.appKeyHex.clear();
		d.offlineKey.publicPem = QString::fromStdString(L::getPublicKeyFromPrivateKey(L::generatePrivateKey()));   // does not match the private key
		LicenseTool::OfflineIssue is;
		is.bind = true;
		is.requestText = QString::fromStdString(HW::makeLicenseRequest(HW::Default, salt()));
		LicenseTool::IssueResult r = LicenseTool::issueOfflineLicense(d, is);
		TEST_ASSERT(!r.ok && !r.error.isEmpty());
		TEST_ASSERT(d.appKeyHex.isEmpty() && d.licenses.isEmpty());
	}

	TEST_FUNCTION(refusedReissueChangesNothing)
	{
		TEST_START;
		Doc d = baseDoc();
		LicenseTool::OfflineIssue is;
		is.values["edition.pro"] = "1";
		LicenseTool::IssueResult first = LicenseTool::issueOfflineLicense(d, is);
		TEST_ASSERT(first.ok);
		const LicenseTool::LicenseRecord before = d.licenses[0];
		auto unchanged = [&]() {
			const LicenseTool::LicenseRecord& r = d.licenses[0];
			return r.file == before.file && r.values == before.values && r.history.size() == before.history.size() &&
				   r.validFrom == before.validFrom && r.validUntil == before.validUntil;
		};
		LicenseTool::ReissueChanges bad;
		bad.setValues = true;
		bad.values["edition.pro"] = "x";
		TEST_ASSERT(!LicenseTool::reissueOfflineLicense(d, first.hash, bad).ok && unchanged());
		LicenseTool::ReissueChanges reversed;
		reversed.setValidity = true;
		reversed.validFrom = "2999-01-01";
		reversed.validUntil = "2998-01-01";
		TEST_ASSERT(!LicenseTool::reissueOfflineLicense(d, first.hash, reversed).ok && unchanged());
		d.licenses[0].legacy = true;
		TEST_ASSERT(!LicenseTool::reissueOfflineLicense(d, first.hash).ok);
		d.licenses[0].legacy = false;
		d.licenses[0].kind = "online";
		TEST_ASSERT(!LicenseTool::reissueOfflineLicense(d, first.hash).ok);
		d.licenses[0].kind = "offline";
		d.offlineMode = false;
		TEST_ASSERT(!LicenseTool::reissueOfflineLicense(d, first.hash).ok && unchanged());
		d.offlineMode = true;
		const QString goodFile = d.licenses[0].file;
		d.licenses[0].file = "not a license";
		TEST_ASSERT(!LicenseTool::reissueOfflineLicense(d, first.hash).ok);
		d.licenses[0].file = goodFile;
		TEST_ASSERT(unchanged());
	}

	TEST_FUNCTION(offlineModeOff)
	{
		TEST_START;
		Doc d = baseDoc();
		d.offlineMode = false;
		LicenseTool::IssueResult r = LicenseTool::issueOfflineLicense(d, LicenseTool::OfflineIssue());
		TEST_ASSERT(!r.ok && d.licenses.isEmpty());
		d.offlineMode = true;
		TEST_ASSERT(LicenseTool::issueOfflineLicense(d, LicenseTool::OfflineIssue()).ok);
	}

	TEST_FUNCTION(fileCheckLegacyAndUnverified)
	{
		TEST_START;
		Doc d = baseDoc();
		// schema 2 file signed with the project key
		L old;
		old.setSchema(2);
		old.setName("Old");
		old.setLicenseData({ { "k", "v" } });
		TEST_ASSERT(old.signLicense(d.offlineKey.privatePem.toStdString()));
		const QString text = QString::fromStdString(old.saveToString());
		LicenseTool::FileCheck c = LicenseTool::checkLicenseFile(d, text);
		TEST_ASSERT(c.loaded && c.result == VR::valid && c.licenseId.isEmpty() && c.matchedHash.isEmpty());

		// the legacy record is found by the hash of the exact file text
		LicenseTool::LicenseRecord rec;
		rec.hash = QString::fromLatin1(QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha256).toHex());
		rec.legacy = true;
		rec.file = text;
		d.licenses.append(rec);
		TEST_ASSERT(LicenseTool::checkLicenseFile(d, text).matchedHash == rec.hash);
		TEST_ASSERT(LicenseTool::checkLicenseFile(d, text + " ").matchedHash.isEmpty());   // not the same text
		d.licenses[0].legacy = false;
		TEST_ASSERT(LicenseTool::checkLicenseFile(d, text).matchedHash.isEmpty());
		d.licenses.clear();

		// a file of another key does not name itself, even if its license id is in the project
		LicenseTool::IssueResult mine = LicenseTool::issueOfflineLicense(d, LicenseTool::OfflineIssue());
		TEST_ASSERT(mine.ok);
		L forged;
		TEST_ASSERT(forged.loadFromString(mine.fileText.toStdString()));
		forged.setName("changed");   // the signature no longer matches
		LicenseTool::FileCheck f = LicenseTool::checkLicenseFile(d, QString::fromStdString(forged.saveToString()));
		TEST_ASSERT(f.loaded && f.result == VR::invalidSignature && f.licenseId.isEmpty() && f.matchedHash.isEmpty());
	}

	// LM-51: a license stores only enabled values; the property default decides nothing.
	TEST_FUNCTION(enabledValuesOnly)
	{
		TEST_START;
		Doc d = baseDoc();   // edition.pro bool "0", max.users int "5", note text ""
		const Prop& b = d.properties[0];
		const Prop& n = d.properties[1];
		const Prop& t = d.properties[2];
		TEST_ASSERT(LicenseTool::isEnabledValue(b, "1") && !LicenseTool::isEnabledValue(b, "0"));
		TEST_ASSERT(LicenseTool::isEnabledValue(n, "5") && LicenseTool::isEnabledValue(n, "-1") && !LicenseTool::isEnabledValue(n, "0") && !LicenseTool::isEnabledValue(n, ""));
		TEST_ASSERT(LicenseTool::isEnabledValue(t, "x") && !LicenseTool::isEnabledValue(t, ""));
		const QMap<QString, QString> off = { { "edition.pro", "0" }, { "max.users", "0" }, { "note", "" } };
		TEST_ASSERT(LicenseTool::enabledValues(d, off).isEmpty());
		const QMap<QString, QString> on = { { "edition.pro", "1" }, { "max.users", "5" }, { "note", "hi" } };   // 5 equals the default and is stored
		TEST_ASSERT(LicenseTool::enabledValues(d, on) == on);

		// templates
		QString err;
		LicenseTool::Template tpl;
		tpl.name = "T";
		tpl.values = off;
		TEST_ASSERT(LicenseTool::addTemplate(d, tpl, &err) && d.templates[0].values.isEmpty());
		tpl.values = on;
		tpl.values["max.users"] = "0";
		TEST_ASSERT(LicenseTool::changeTemplate(d, "T", tpl, &err));
		TEST_ASSERT(d.templates[0].values.size() == 2 && !d.templates[0].values.contains("max.users"));

		// offline issue and re-issue
		LicenseTool::OfflineIssue is;
		is.values = off;
		LicenseTool::IssueResult r = LicenseTool::issueOfflineLicense(d, is);
		TEST_ASSERT(r.ok && d.licenses.last().values.isEmpty());
		L lic;
		TEST_ASSERT(lic.loadFromString(r.fileText.toStdString()) && lic.getLicenseData().empty());
		is.values = on;
		r = LicenseTool::issueOfflineLicense(d, is);
		TEST_ASSERT(r.ok && d.licenses.last().values == on);
		LicenseTool::ReissueChanges ch;
		ch.setValues = true;
		ch.values = { { "edition.pro", "0" }, { "max.users", "5" } };
		TEST_ASSERT(LicenseTool::reissueOfflineLicense(d, r.hash, ch).ok);
		TEST_ASSERT(d.licenses.last().values == (QMap<QString, QString>{ { "max.users", "5" } }));
	}

	TEST_FUNCTION(assignAndDeleteLicense)
	{
		TEST_START;
		Doc d = baseDoc();
		LicenseTool::Customer c;
		c.company = "Fred GmbH";
		const QString cid = LicenseTool::addCustomer(d, c);
		LicenseTool::IssueResult r = LicenseTool::issueOfflineLicense(d, LicenseTool::OfflineIssue());
		TEST_ASSERT(r.ok && d.licenses[0].customerId.isEmpty());
		QString err;
		TEST_ASSERT(!LicenseTool::assignLicense(d, "missing", cid, &err));
		TEST_ASSERT(!LicenseTool::assignLicense(d, r.hash, "no such customer", &err));
		TEST_ASSERT(d.licenses[0].customerId.isEmpty() && d.licenses[0].history.size() == 2);

		TEST_ASSERT(LicenseTool::assignLicense(d, r.hash, cid));
		TEST_ASSERT(d.licenses[0].customerId == cid);
		TEST_ASSERT(d.licenses[0].history.last().action == "assigned" && d.licenses[0].history.last().detail == "Fred GmbH");
		TEST_ASSERT(!LicenseTool::deleteCustomer(d, cid));
		TEST_ASSERT(LicenseTool::assignLicense(d, r.hash, cid) && d.licenses[0].history.size() == 3);   // unchanged: no entry
		TEST_ASSERT(LicenseTool::assignLicense(d, r.hash, QString()));
		TEST_ASSERT(d.licenses[0].customerId.isEmpty() && d.licenses[0].history.last().detail == "unassigned");
		TEST_ASSERT(LicenseTool::deleteCustomer(d, cid));

		// delete: not for records that exist on the server
		d.licenses[0].onServer = true;
		TEST_ASSERT(!LicenseTool::deleteLicenseRecord(d, r.hash, &err) && d.licenses.size() == 1 && !err.isEmpty());
		d.licenses[0].onServer = false;
		TEST_ASSERT(!LicenseTool::deleteLicenseRecord(d, "missing", &err));
		TEST_ASSERT(LicenseTool::deleteLicenseRecord(d, r.hash) && d.licenses.isEmpty());
	}

	static LicenseTool::LicenseRecord record(const char* from, const char* until, bool blocked = false,
											 const char* kind = "offline", int seats = 1)
	{
		LicenseTool::LicenseRecord r;
		r.validFrom = from;
		r.validUntil = until;
		r.blocked = blocked;
		r.kind = kind;
		r.seats = seats;
		return r;
	}

	TEST_FUNCTION(stateOrder)
	{
		TEST_START;
		using LicenseTool::LicenseState;
		const QString now = "2026-06-01T12:00:00";
		auto st = [&](const LicenseTool::LicenseRecord& r, int machines = -1) { return LicenseTool::licenseState(r, now, machines); };
		// blocked beats everything
		TEST_ASSERT(st(record("", "2020-01-01", true)).state == LicenseState::blocked);
		// expired beats not yet valid and expiring
		TEST_ASSERT(st(record("2030-01-01", "2020-01-01")).state == LicenseState::expired);
		TEST_ASSERT(st(record("2027-01-01", "2028-01-01")).state == LicenseState::notYetValid);
		// expiring: within 30 days
		LicenseTool::StateInfo e = st(record("", "2026-06-20")); // date-only end is inclusive: through 06-20 is 20 days from 06-01
		TEST_ASSERT(e.state == LicenseState::expiring && e.daysLeft == 20);
		TEST_ASSERT(LicenseTool::stateText(e) == "Expiring in 20 days");
		TEST_ASSERT(st(record("", "2026-07-01T12:00:00")).state == LicenseState::expiring);   // exactly 30 days
		TEST_ASSERT(st(record("", "2026-07-01T12:00:01")).state == LicenseState::active);
		TEST_ASSERT(st(record("", "2026-07-15")).state == LicenseState::active);
		// expiring beats seats full; seats full only for online with known machines
		TEST_ASSERT(st(record("", "2026-06-20", false, "online", 2), 2).state == LicenseState::expiring);
		TEST_ASSERT(st(record("", "", false, "online", 2), 2).state == LicenseState::seatsFull);
		TEST_ASSERT(st(record("", "", false, "online", 2), 1).state == LicenseState::active);
		TEST_ASSERT(st(record("", "", false, "online", 2), -1).state == LicenseState::active);
		TEST_ASSERT(st(record("", "", false, "offline", 1), 5).state == LicenseState::active);
		TEST_ASSERT(st(record("", "")).state == LicenseState::active);
		TEST_ASSERT(LicenseTool::stateText(st(record("", ""))) == "Active");
		TEST_ASSERT(LicenseTool::stateText(st(record("", "", true))) == "Blocked");
		// unparseable dates do not make a license expired
		TEST_ASSERT(st(record("", "soon")).state == LicenseState::active);
	}

	TEST_FUNCTION(delivery)
	{
		TEST_START;
		Doc d = baseDoc();
		LicenseTool::Customer c;
		c.name = "Dora {licenseId}";
		c.company = "Dora & Co";
		const QString cid = LicenseTool::addCustomer(d, c);
		LicenseTool::OfflineIssue is;
		is.customerId = cid;
		is.validUntil = "2999-12-31";
		TEST_ASSERT(LicenseTool::issueOfflineLicense(d, is).ok);
		const LicenseTool::LicenseRecord& rec = d.licenses[0];
		QString key = QString::fromStdString(L::formatProductKey(rec.licenseId.toStdString()));
		TEST_ASSERT(key.count('-') == 4 && key.size() == 29);
		QString text = LicenseTool::deliveryText(d, rec);
		// the customer's name contains a placeholder: it is not expanded a second time
		TEST_ASSERT(text == QString("Hello Dora {licenseId} of Dora & Co, your key %1 is valid until 2999-12-31T23:59:59 for 1 seat(s).").arg(key));
		TEST_ASSERT(!text.contains(rec.licenseId));   // never the ungrouped id

		d.deliveryText = "{unknown} {seats} {validUntil}!";
		LicenseTool::LicenseRecord open;
		open.seats = 3;
		TEST_ASSERT(LicenseTool::deliveryText(d, open) == "{unknown} 3 no end!");
		// LM-52: an empty (or blank) project text falls back to the built-in default instead of copying nothing
		d.deliveryText = "";
		text = LicenseTool::deliveryText(d, rec);
		TEST_ASSERT(!text.isEmpty() && text.contains(key) && text.contains("Dora {licenseId}") && text.contains("2999-12-31"));
		TEST_ASSERT(!text.contains("{customer}") && !text.contains("{seats}"));
		d.deliveryText = " \n\t";
		TEST_ASSERT(LicenseTool::deliveryText(d, rec) == text);
		TEST_ASSERT(LicenseTool::expandDeliveryText(d, rec, LicenseTool::defaultDeliveryText()) == text);
		d.deliveryText = "{customer}|{company}|{licenseId}";
		TEST_ASSERT(LicenseTool::deliveryText(d, open) == "||");   // unassigned, no id
	}

	TEST_FUNCTION(fileCheck)
	{
		TEST_START;
		Doc d = baseDoc();
		LicenseTool::OfflineIssue is;
		is.bind = true;
		is.requestText = QString::fromStdString(hwId());
		LicenseTool::IssueResult r = LicenseTool::issueOfflineLicense(d, is);
		TEST_ASSERT(r.ok);

		LicenseTool::FileCheck ok = LicenseTool::checkLicenseFile(d, r.fileText);
		TEST_ASSERT(ok.loaded && ok.result == VR::valid && ok.text == "valid" && ok.matchedHash == r.hash);
		TEST_ASSERT(ok.licenseId.count('-') == 4);
		TEST_ASSERT(LicenseTool::checkLicenseFile(d, r.fileText, QString::fromStdString(hwId())).result == VR::valid);
		LicenseTool::FileCheck other = LicenseTool::checkLicenseFile(d, r.fileText, QString(64, 'f'));
		TEST_ASSERT(other.result == VR::wrongMachine && other.text == "wrong machine");

		// a license of another project (same format, foreign key)
		L foreign;
		foreign.setLicenseId(L::generateLicenseId());
		TEST_ASSERT(foreign.signLicense(L::generatePrivateKey()));
		LicenseTool::FileCheck f = LicenseTool::checkLicenseFile(d, QString::fromStdString(foreign.saveToString()));
		TEST_ASSERT(f.loaded && f.result == VR::invalidSignature && f.matchedHash.isEmpty());

		// edited file
		QString edited = r.fileText;
		edited.replace(0, 1, " ");
		LicenseTool::FileCheck broken = LicenseTool::checkLicenseFile(d, edited);
		TEST_ASSERT(!(broken.loaded && broken.result == VR::valid));
		LicenseTool::FileCheck junk = LicenseTool::checkLicenseFile(d, "hello");
		TEST_ASSERT(!junk.loaded && !junk.text.isEmpty());
		TEST_ASSERT(!LicenseTool::checkLicenseFile(d, QString(2 * 1024 * 1024, 'x')).loaded);
		// a cached lease is signed by the server key of the project
		Doc withServer = d;
		withServer.serverKey.privatePem = QString::fromStdString(L::generatePrivateKey());
		withServer.serverKey.publicPem = QString::fromStdString(L::getPublicKeyFromPrivateKey(withServer.serverKey.privatePem.toStdString()));
		L lease;
		lease.setLicenseId(L::generateLicenseId());
		lease.setHardwareId(hwId());
		lease.setValidUntil("2999-12-31");
		lease.setNonce("0123456789abcdef");
		TEST_ASSERT(lease.signLicense(withServer.serverKey.privatePem.toStdString()));
		LicenseTool::FileCheck lc = LicenseTool::checkLicenseFile(withServer, QString::fromStdString(lease.saveToString()));
		TEST_ASSERT(lc.loaded && lc.keyName == "server key" && lc.boundTo == QString::fromStdString(hwId()).left(12));
		TEST_ASSERT(lc.result == VR::valid);
		TEST_ASSERT(LicenseTool::checkLicenseFile(withServer, QString::fromStdString(lease.saveToString()), QString(64, 'f')).result == VR::wrongMachine);
		TEST_ASSERT(LicenseTool::checkLicenseFile(d, QString::fromStdString(lease.saveToString())).result == VR::invalidSignature);   // a project without that server key
		TEST_ASSERT(ok.keyName == "offline key");
		// a project without a key cannot verify anything
		Doc keyless = d;
		keyless.offlineKey = LicenseTool::KeyPair();
		TEST_ASSERT(LicenseTool::checkLicenseFile(keyless, r.fileText).result == VR::invalidSignature);
	}

	TEST_FUNCTION(noSecretsInRecords)
	{
		TEST_START;
		Doc d = baseDoc();
		LicenseTool::Customer c;
		c.name = "Eve";
		LicenseTool::OfflineIssue is;
		is.customerId = LicenseTool::addCustomer(d, c);
		is.bind = true;
		is.requestText = QString::fromStdString(HW::makeLicenseRequest(HW::Default, salt()));
		LicenseTool::IssueResult r = LicenseTool::issueOfflineLicense(d, is);
		TEST_ASSERT(r.ok);
		LicenseTool::reissueOfflineLicense(d, r.hash);
		const QString priv = d.offlineKey.privatePem, app = d.appKeyHex;
		TEST_ASSERT(priv.size() > 100 && app.size() == 64);
		const LicenseTool::LicenseRecord& rec = d.licenses[0];
		QString all = rec.file + LicenseTool::deliveryText(d, rec);
		for (const auto& h : rec.history)
			all += h.action + h.detail;
		TEST_ASSERT(!all.contains(app) && !all.contains("PRIVATE KEY") && !all.contains(priv.mid(40, 30)));
		TEST_ASSERT(!all.contains(QString::fromStdString(machineKey())));
	}

	TEST_FUNCTION(oldProjectFileStillOpens)
	{
		TEST_START;
		using Store = LicenseTool::ProjectStore;
		QTemporaryDir dir;
		QString path = dir.filePath("old.lmproj");
		QFile f(path);
		TEST_ASSERT(f.open(QIODevice::WriteOnly));
		f.write(sampleProject_envelope);
		f.close();
		Store s;
		TEST_ASSERT(s.open(path, sampleProject_password) == Store::Error::none);
		// the stage-3 operations work on a document saved by the earlier store version
		TEST_ASSERT(LicenseTool::addProperty(s.document(), prop("new.feature", "bool", "0")));
		LicenseTool::Customer c;
		c.name = "Old Project Customer";
		TEST_ASSERT(!LicenseTool::addCustomer(s.document(), c).isEmpty());
		TEST_ASSERT(s.save() == Store::Error::none);
		Store again;
		TEST_ASSERT(again.open(path, sampleProject_password) == Store::Error::none);
		TEST_ASSERT(again.document().properties.size() == 1 && again.document().customers.size() == 1);
		TEST_ASSERT(again.document().licenses.size() == 1);

		// issue, save, reopen: the record survives the file
		Doc d = baseDoc();
		QString path2 = dir.filePath("new.lmproj");
		Store n;
		TEST_ASSERT(n.create(path2, d, "a long enough password") == Store::Error::none);
		LicenseTool::IssueResult r = LicenseTool::issueOfflineLicense(n.document(), LicenseTool::OfflineIssue());
		TEST_ASSERT(r.ok && n.save() == Store::Error::none);
		Store back;
		TEST_ASSERT(back.open(path2, "a long enough password") == Store::Error::none);
		TEST_ASSERT(back.document().licenses.size() == 1 && back.document().licenses[0].file == r.fileText);
		TEST_ASSERT(LicenseTool::checkLicenseFile(back.document(), r.fileText).result == VR::valid);
	}

	TEST_FUNCTION(checkProfileRules)
	{
		TEST_START;
		const QString request = QString::fromStdString(HW::makeLicenseRequest(HW::Default, salt()));
		auto bound = [&]() { LicenseTool::OfflineIssue i; i.bind = true; i.requestText = request; return i; };

		// time off: no dates, no template with validDays
		Doc d = baseDoc();
		d.hardwareComponents = HW::Default;
		d.checks.time = "off";
		LicenseTool::OfflineIssue i;
		i.validUntil = "2999-12-31";
		TEST_ASSERT(!LicenseTool::issueOfflineLicense(d, i).ok);
		i.validUntil.clear();
		i.validFrom = "2000-01-01";
		TEST_ASSERT(!LicenseTool::issueOfflineLicense(d, i).ok);
		LicenseTool::Template t;
		t.name = "yearly";
		t.kind = "offline";
		t.validDays = 365;
		TEST_ASSERT(LicenseTool::addTemplate(d, t));
		LicenseTool::OfflineIssue fromTpl;
		fromTpl.templateName = "yearly";
		TEST_ASSERT(!LicenseTool::issueOfflineLicense(d, fromTpl).ok);
		TEST_ASSERT(LicenseTool::issueOfflineLicense(d, LicenseTool::OfflineIssue()).ok);

		// time required: an end date
		d = baseDoc();
		d.checks.time = "required";
		TEST_ASSERT(!LicenseTool::issueOfflineLicense(d, LicenseTool::OfflineIssue()).ok);
		LicenseTool::OfflineIssue dated;
		dated.validUntil = "2999-12-31";
		TEST_ASSERT(LicenseTool::issueOfflineLicense(d, dated).ok);

		// binding off / required
		d = baseDoc();
		d.hardwareComponents = HW::Default;
		d.checks.binding = "off";
		TEST_ASSERT(!LicenseTool::issueOfflineLicense(d, bound()).ok);
		TEST_ASSERT(LicenseTool::issueOfflineLicense(d, LicenseTool::OfflineIssue()).ok);
		d = baseDoc();
		d.hardwareComponents = HW::Default;
		d.checks.binding = "required";
		TEST_ASSERT(!LicenseTool::issueOfflineLicense(d, LicenseTool::OfflineIssue()).ok);
		TEST_ASSERT(LicenseTool::issueOfflineLicense(d, bound()).ok);

		// a bound license needs components in the project
		d = baseDoc();
		d.hardwareComponents = 0;
		LicenseTool::IssueResult noComponents = LicenseTool::issueOfflineLicense(d, bound());
		TEST_ASSERT(!noComponents.ok && noComponents.error.contains("no hardware components"));

		// tpmKey required: an unbound license cannot satisfy it, so it is refused (issue and re-issue)
		d = baseDoc();
		d.hardwareComponents = HW::Default;
		LicenseTool::IssueResult unboundFirst = LicenseTool::issueOfflineLicense(d, LicenseTool::OfflineIssue());
		TEST_ASSERT(unboundFirst.ok);
		d.checks.tpmKey = "required";
		LicenseTool::IssueResult noTpmUnbound = LicenseTool::issueOfflineLicense(d, LicenseTool::OfflineIssue());
		TEST_ASSERT(!noTpmUnbound.ok && noTpmUnbound.error.contains("TPM key"));
		TEST_ASSERT(!LicenseTool::reissueOfflineLicense(d, unboundFirst.hash).ok);

		// request made with other components
		d = baseDoc();
		d.hardwareComponents = HW::Default;
		LicenseTool::OfflineIssue other;
		other.bind = true;
		other.requestText = QString::fromStdString(HW::makeLicenseRequest(HW::Default ^ 1u, salt()));
		LicenseTool::IssueResult r = LicenseTool::issueOfflineLicense(d, other);
		TEST_ASSERT(!r.ok && r.error.contains("other hardware components"));
		TEST_ASSERT(LicenseTool::issueOfflineLicense(d, bound()).ok);

		// re-issue must conform: binding required, record unbound
		d = baseDoc();
		d.hardwareComponents = HW::Default;
		LicenseTool::IssueResult first = LicenseTool::issueOfflineLicense(d, LicenseTool::OfflineIssue());
		TEST_ASSERT(first.ok);
		d.checks.binding = "required";
		LicenseTool::IssueResult re = LicenseTool::reissueOfflineLicense(d, first.hash);
		TEST_ASSERT(!re.ok && re.error.contains("new license with a request code"));
		d.checks.binding = "optional";
		d.checks.time = "required";
		TEST_ASSERT(!LicenseTool::reissueOfflineLicense(d, first.hash).ok);
	}

	TEST_FUNCTION(tpmIssuing)
	{
		TEST_START;
		const QString tpmRequest = QString::fromStdString(TpmRequestCode::make(HW::Default, salt()));
		const QString plainRequest = QString::fromStdString(HW::makeLicenseRequest(HW::Default, salt()));
		auto issueWith = [&](Doc& d, const QString& request) {
			LicenseTool::OfflineIssue i;
			i.bind = true;
			i.requestText = request;
			return LicenseTool::issueOfflineLicense(d, i);
		};

		// off: a TPM key in the request is ignored
		Doc d = baseDoc();
		d.hardwareComponents = HW::Default;
		LicenseTool::IssueResult r = issueWith(d, tpmRequest);
		L lic;
		TEST_ASSERT(r.ok && lic.loadFromString(r.fileText.toStdString()));
		TEST_ASSERT(lic.getTpmPolicy() == L::TpmPolicy::none && !lic.getWrappedKey().empty());

		// preferred: TPM fields and the machine-wrapped key
		d = baseDoc();
		d.hardwareComponents = HW::Default;
		d.checks.tpmKey = "preferred";
		r = issueWith(d, tpmRequest);
		TEST_ASSERT(r.ok && r.note.isEmpty() && lic.loadFromString(r.fileText.toStdString()));
		TEST_ASSERT(lic.getTpmPolicy() == L::TpmPolicy::preferred && lic.getTpmKeyName() == "LMTest-request" && !lic.getWrappedKey().empty());
		// preferred without a TPM key: issued without it and says so
		r = issueWith(d, plainRequest);
		TEST_ASSERT(r.ok && !r.note.isEmpty() && lic.loadFromString(r.fileText.toStdString()));
		TEST_ASSERT(lic.getTpmPolicy() == L::TpmPolicy::none);

		// required: policy set, no machine-wrapped key; an LMREQ1 is refused; a bare hardware id too
		d = baseDoc();
		d.hardwareComponents = HW::Default;
		d.checks.tpmKey = "required";
		const int before = d.licenses.size();
		r = issueWith(d, tpmRequest);
		TEST_ASSERT(r.ok && lic.loadFromString(r.fileText.toStdString()));
		TEST_ASSERT(lic.getTpmPolicy() == L::TpmPolicy::required && lic.getWrappedKey().empty() && !lic.getTpmPublicKeyFingerprint().empty());
		TEST_ASSERT(lic.isVerified(pubOf(d)));
		r = issueWith(d, plainRequest);
		TEST_ASSERT(!r.ok && r.error.contains("no TPM key"));
		r = issueWith(d, QString::fromStdString(hwId()));
		TEST_ASSERT(!r.ok && d.licenses.size() == before + 1);

		// unbound licenses never get a TPM key (binding optional)
		LicenseTool::OfflineIssue unbound;
		d.checks.tpmKey = "preferred";
		r = LicenseTool::issueOfflineLicense(d, unbound);
		TEST_ASSERT(r.ok && lic.loadFromString(r.fileText.toStdString()) && lic.getTpmPolicy() == L::TpmPolicy::none);

		// re-issue keeps the TPM fields; a profile that now requires the TPM refuses a license without it
		Doc e = baseDoc();
		e.hardwareComponents = HW::Default;
		e.checks.tpmKey = "required";
		LicenseTool::IssueResult first = issueWith(e, tpmRequest);
		TEST_ASSERT(first.ok);
		L oldFile;
		TEST_ASSERT(oldFile.loadFromString(first.fileText.toStdString()));
		QThread::msleep(1100);
		LicenseTool::IssueResult again = LicenseTool::reissueOfflineLicense(e, first.hash);
		TEST_ASSERT(again.ok && lic.loadFromString(again.fileText.toStdString()));
		TEST_ASSERT(lic.getTpmPolicy() == L::TpmPolicy::required && lic.getWrappedKey().empty());
		TEST_ASSERT(lic.isVerified(pubOf(e)) && lic.getHardwareId() == oldFile.getHardwareId());
		auto payload = [](const QString& fileText) {
			const QJsonObject f = QJsonDocument::fromJson(fileText.toUtf8()).object();
			return QJsonDocument::fromJson(QByteArray::fromBase64(f["payload"].toString().toUtf8())).object();
		};
		const QJsonObject before1 = payload(first.fileText), after1 = payload(again.fileText);
		TEST_ASSERT(!before1["tpmCommit"].toString().isEmpty() && !before1["tpmWrapped"].toString().isEmpty());
		TEST_ASSERT(before1["tpmCommit"] == after1["tpmCommit"] && before1["tpmWrapped"] == after1["tpmWrapped"] && before1["tpmKey"] == after1["tpmKey"]);
		Doc f = baseDoc();
		f.hardwareComponents = HW::Default;
		LicenseTool::IssueResult noTpm = issueWith(f, plainRequest);
		TEST_ASSERT(noTpm.ok);
		f.checks.tpmKey = "required";
		again = LicenseTool::reissueOfflineLicense(f, noTpm.hash);
		TEST_ASSERT(!again.ok && again.error.contains("request code"));
	}

	TEST_FUNCTION(profileLockAndCount)
	{
		TEST_START;
		Doc d = baseDoc();
		d.hardwareComponents = HW::Default;
		LicenseTool::CheckProfile strict;
		strict.time = "required";
		strict.binding = "required";
		strict.tpmKey = "required";
		TEST_ASSERT(!LicenseTool::hardwareSettingsLocked(d) && !LicenseTool::onlineComponentsLocked(d));
		TEST_ASSERT(LicenseTool::countNotMeetingProfile(d, strict) == 0);

		// unbound, undated license: locks nothing, fails every required rule
		TEST_ASSERT(LicenseTool::issueOfflineLicense(d, LicenseTool::OfflineIssue()).ok);
		TEST_ASSERT(!LicenseTool::hardwareSettingsLocked(d));
		LicenseTool::CheckProfile onlyTime;
		onlyTime.time = "required";
		TEST_ASSERT(LicenseTool::countNotMeetingProfile(d, onlyTime) == 1 && LicenseTool::countNotMeetingProfile(d, LicenseTool::CheckProfile()) == 0);

		// bound, dated, no TPM: locks the hardware settings; fails only the TPM rule
		LicenseTool::OfflineIssue is;
		is.bind = true;
		is.requestText = QString::fromStdString(HW::makeLicenseRequest(HW::Default, salt()));
		is.validUntil = "2999-12-31";
		TEST_ASSERT(LicenseTool::issueOfflineLicense(d, is).ok);
		TEST_ASSERT(LicenseTool::hardwareSettingsLocked(d));
		LicenseTool::CheckProfile tpmOnly;
		tpmOnly.tpmKey = "required";
		TEST_ASSERT(LicenseTool::countNotMeetingProfile(d, tpmOnly) == 2);
		LicenseTool::CheckProfile bindOnly;
		bindOnly.binding = "required";
		TEST_ASSERT(LicenseTool::countNotMeetingProfile(d, bindOnly) == 1);
		TEST_ASSERT(LicenseTool::countNotMeetingProfile(d, strict) == 2);

		// legacy records do not lock and are not counted; an online record locks the online mask
		Doc e = baseDoc();
		LicenseTool::LicenseRecord legacy;
		legacy.hash = QString(64, 'b');
		legacy.legacy = true;
		legacy.hardwareId = QString(64, 'a');
		e.licenses.append(legacy);
		TEST_ASSERT(!LicenseTool::hardwareSettingsLocked(e) && LicenseTool::countNotMeetingProfile(e, strict) == 0);
		LicenseTool::LicenseRecord online;
		online.hash = QString(64, 'c');
		online.kind = "online";
		e.licenses.append(online);
		TEST_ASSERT(LicenseTool::onlineComponentsLocked(e) && !LicenseTool::hardwareSettingsLocked(e));

		// what the page edits survives the document round trip
		Doc back;
		d.checks = strict;
		d.checks.onlineComponents = 0x105;
		d.hardwareSalt = "changed-salt";
		TEST_ASSERT(Doc::fromJson(d.toJson(), back) && back.checks.onlineComponents == 0x105 && back.checks.tpmKey == "required" && back.hardwareSalt == "changed-salt");
	}
};

TEST_INSTANTIATE(TST_ProjectOps);

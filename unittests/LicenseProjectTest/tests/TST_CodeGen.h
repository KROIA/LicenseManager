#pragma once

#include "UnitTest.h"
#include "CodeGen.h"
#include "ProjectOps.h"
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/bio.h>
#include <QDir>
#include <QFile>
#include <QFileInfo>

/*
    Code generation (spec 11). The reference test compares the generator output for a fixed sample
    document with the checked-in header unittests/ExampleTest/tests/fixtures/LicenseConfigSample.h, which
    the ExampleTest compiles and runs (TST_GeneratedConfig). The sample holds two public keys only; the
    private key strings of the document are markers.

    To regenerate the fixture after an intended change of the generator:
        set LICENSETOOL_REGENERATE_FIXTURE=1 and run LicenseProjectTest.exe once (it rewrites the file and fails).
*/

class TST_CodeGen : public UnitTest::Test
{
	TEST_CLASS(TST_CodeGen)
public:
	TST_CodeGen()
		: Test("TST_CodeGen")
	{
		ADD_TEST(TST_CodeGen::deterministic);
		ADD_TEST(TST_CodeGen::noSecrets);
		ADD_TEST(TST_CodeGen::escaping);
		ADD_TEST(TST_CodeGen::names);
		ADD_TEST(TST_CodeGen::retiredAndModes);
		ADD_TEST(TST_CodeGen::validation);
		ADD_TEST(TST_CodeGen::clashes);
		ADD_TEST(TST_CodeGen::problems);
		ADD_TEST(TST_CodeGen::usageExample);
		ADD_TEST(TST_CodeGen::requestCodeOnlineMask);
		ADD_TEST(TST_CodeGen::profiles);
		ADD_TEST(TST_CodeGen::referenceFile);
		ADD_TEST(TST_CodeGen::referenceFileStrict);
	}

private:
	using PD = LicenseTool::ProjectDocument;

	static const char* privMarker() { return "PRIVATE-KEY-MARKER-0123456789"; }
	static const char* licenseIdMarker() { return "SAMPLELICENSEID0000000000"; }
	static QString appKeyMarker() { return QString("ab12").repeated(16); }

	static PD sampleDocument()
	{
		PD d;
		d.id = "00000000-0000-0000-0000-000000000000";
		d.name = "Sample App";
		d.offlineMode = true;
		d.onlineMode = true;
		d.hardwareComponents = 7;
		d.hardwareSalt = "sample-app";
		d.serverUrl = "https://sample-app.example.invalid";
		// Public keys of two throw-away key pairs (the private halves were discarded).
		d.offlineKey.publicPem =
			"-----BEGIN PUBLIC KEY-----\n"
			"MIIBIjANBgkqhkiG9w0BAQEFAAOCAQ8AMIIBCgKCAQEArRql70mhWfN+oypWdCh4\n"
			"5IMqXJv4PS7GobizYF+OXGecsgfHmyNzSsMjr8zleyCHWQOSoGfPGGjdzUj28iZS\n"
			"FEOAh9VREs5lNVr+zr/u66OoVgn3ljONE3RtHI7OyFoSSDSMFLcpF7Q992obrr1J\n"
			"3Dqkhz//KmjLOR4Z6ORu7mKtmyrv/OBnHSBG9QxHkX3lWUYL84azXPGqZd1gAkq1\n"
			"AoMC+QhL2ic0Lgp4xZFGRJqp+KtGW9iYxOinfQH59eJJRG8Tw5WJ8GxS/gauHrj4\n"
			"dB2LOGQrr4lqbP1dI05lWjTEUKgSc3ejNr0oRSO4RqBotGVmbksPu+Z1rKNozmML\n"
			"cwIDAQAB\n"
			"-----END PUBLIC KEY-----\n";
		d.serverKey.publicPem =
			"-----BEGIN PUBLIC KEY-----\n"
			"MIIBIjANBgkqhkiG9w0BAQEFAAOCAQ8AMIIBCgKCAQEAqjtTVbK6zl+aNJ+PhtRB\n"
			"3IddJl2yktlkIsemGaxQ9mLDfifXukXCg7ACaVRlAI8QcbE8yjl2oY5A4+ARY9eB\n"
			"UlX72xrANgW5rTMV1w4NUQC+/lVf8Zvx85U3l36aheeHkYylQi28QqadNrGujZ/E\n"
			"wW4vuSjfDioCVmVLIqk143FU1g1CxSOOMqgCU5C6R/Z2oOaPB1XgtfrxQdJJ3fSF\n"
			"08fBV5QOGRTjYBOue2jrbLzwTEWwXvu60RJN36jEQ9ehmatFQ/k/gyD4tfU6ITOv\n"
			"nLRHjjJ9fuAnUnp6ZT0AisbvVFVbHv/2ST7m8E34OQTKnYYr7RDPUdlvGPF3qHpm\n"
			"RQIDAQAB\n"
			"-----END PUBLIC KEY-----\n";
		d.offlineKey.privatePem = privMarker();
		d.serverKey.privatePem = privMarker();
		d.appKeyHex = appKeyMarker();
		auto prop = [&d](const char* key, const char* type, const QString& def, const QString& label, const QString& desc, bool retired = false) {
			LicenseTool::Property p;
			p.key = key;
			p.type = type;
			p.defaultValue = def;
			p.label = label;
			p.description = desc;
			p.retired = retired;
			d.properties.append(p);
		};
		prop("edition.pro", "bool", "0", "Pro edition", "Unlocks export and scripting");
		prop("max.projects", "int", "3", "Maximum projects", "Projects open at the same time");
		prop("big.limit", "int", "-9223372036854775808", "Big limit", "Smallest 64 bit value");
		prop("max", "int", "10", "Max", "A name that is a macro on some platforms");
		prop("support.level", "text", "community", "Support level", "Shown in the About box");
		prop("ui.title", "text", QString::fromUtf8("Say \"hi\" \\ ??/ \xC3\xBC"), "Title", "Quotes, backslash, trigraph and umlaut in the default");
		prop("class", "bool", "1", "Keyword", "A C++ keyword as key");
		prop("old.feature", "bool", "1", "Old feature", "Replaced by edition.pro", true);
		d.licenses.append(LicenseTool::LicenseRecord());
		d.licenses.last().licenseId = licenseIdMarker();
		d.licenses.last().hash = QString(64, 'a');
		return d;
	}

	// Everything required; the offline public key belongs to the throw-away private key of ExampleTest/tests/fixtures/StrictTestKey.h.
	static PD strictDocument()
	{
		PD d = sampleDocument();
		d.name = "Strict App";
		d.codegenNamespace = "AppLicenseStrict";
		d.hardwareSalt = "strict-app";
		d.checks.time = "required";
		d.checks.binding = "required";
		d.checks.tpmKey = "required";
		d.checks.clock = true;
		d.offlineKey.publicPem =
"-----BEGIN PUBLIC KEY-----\n"
				"MIIBIjANBgkqhkiG9w0BAQEFAAOCAQ8AMIIBCgKCAQEA1C2DVaG8Un81dG4CKmWO\n"
				"FSNfRvg8iU5idD3ZwqJLbI/nIerfu7QZsyiOBZOg/AMQBuxgmW0U6Yhgwp1icQm1\n"
				"hjuf0rHbZono5dup+d0PReCGfbzp7yoITg4Df1AzUpIAry6ng1Wj89iv40CqjWqz\n"
				"EtFVwVi+usMrwBQfNfibSeyPrdt0bXlORMKzoELyJ++AOk4RZ+oNMLGn3U2d++iv\n"
				"1ooQn4hsyeowNL3sxkUSQBBXEZyC48HW4zuf1lLvTHGM6CqQ/5e/enstOpEA1MII\n"
				"IpTTZlLUXLs2H4Ln6N+/PZ7eFTKZuTUhwto2hF2v8KbzKs5FkN7HL/gFGtuLip4Y\n"
				"5wIDAQAB\n"
				"-----END PUBLIC KEY-----\n";
		return d;
	}

	static QString strictHeaderPath()
	{
		return QFileInfo(__FILE__).dir().filePath("../../ExampleTest/tests/fixtures/LicenseConfigStrict.h");
	}

	static QString headerPath()
	{
		return QFileInfo(__FILE__).dir().filePath("../../ExampleTest/tests/fixtures/LicenseConfigSample.h");
	}

	TEST_FUNCTION(deterministic)
	{
		TEST_START;
		const PD d = sampleDocument();
		TEST_ASSERT(LicenseTool::generateLicenseConfig(d) == LicenseTool::generateLicenseConfig(d));
		TEST_ASSERT(LicenseTool::generateUsageExample(d) == LicenseTool::generateUsageExample(d));
		// Property order in the document does not matter.
		PD r = d;
		std::reverse(r.properties.begin(), r.properties.end());
		TEST_ASSERT(LicenseTool::generateLicenseConfig(d) == LicenseTool::generateLicenseConfig(r));
	}

	TEST_FUNCTION(noSecrets)
	{
		TEST_START;
		const PD d = sampleDocument();
		for (const QString& text : {LicenseTool::generateLicenseConfig(d), LicenseTool::generateUsageExample(d)})
		{
			TEST_ASSERT(!text.contains(privMarker()));
			TEST_ASSERT(!text.contains(appKeyMarker()));
			TEST_ASSERT(!text.contains(licenseIdMarker()));
			TEST_ASSERT(!text.contains(d.licenses.first().hash));
			TEST_ASSERT(!text.contains("PRIVATE KEY"));
		}
		const QString h = LicenseTool::generateLicenseConfig(d);
		TEST_ASSERT(h.contains("BEGIN PUBLIC KEY") && h.contains("sample-app.example.invalid"));
	}

	TEST_FUNCTION(escaping)
	{
		TEST_START;
		PD d = sampleDocument();
		d.name = "Evil */ name\nsecond \\";
		d.hardwareSalt = QString::fromUtf8("s\"a\\l\nt\xC3\xA4");
		d.properties.clear();
		LicenseTool::Property p;
		p.key = "evil";
		p.type = "text";
		p.defaultValue = QString::fromUtf8("\");EVILDEF();// ??/\n\xE2\x82\xAC ?\x01 end\\");
		p.label = "Label */ int EVILLABEL; /*";
		p.description = "line1\nint EVILDESC;\r\n*/ ??/ trailing backslash \\";
		d.properties.append(p);
		const QString h = LicenseTool::generateLicenseConfig(d);
		TEST_ASSERT(!h.contains("??"));
		for (QChar c : h)
			TEST_ASSERT(c.unicode() < 0x80);   // pure ASCII, whatever the compiler's source code page
		for (const QString& line : h.split('\n'))
		{
			TEST_ASSERT(!line.endsWith('\\'));
			if (line.contains("EVILDESC") || line.contains("EVILLABEL") || line.contains("Evil"))
				TEST_ASSERT(line.trimmed().startsWith("//"));
		}
		// LM-51: the default is not part of the generated code any more (it only prefills the editor).
		TEST_ASSERT(!h.contains("EVILDEF"));
		TEST_ASSERT(h.contains("return license.getTextProperty(\"evil\", std::string());"));
		// The salt still goes through the string escaping.
		TEST_ASSERT(h.contains("\\303\\244"));   // umlaut as UTF-8 octal escapes
		d.hardwareSalt = QString("a") + QChar(0) + "b";
		TEST_ASSERT(LicenseTool::generateLicenseConfig(d).contains("std::string(\"a\\000b\", 3)"));
		// "%1" in a salt must not be taken for an argument placeholder of the generator
		d.hardwareSalt = QString("50%1") + QChar(0) + "x";
		TEST_ASSERT(LicenseTool::generateLicenseConfig(d).contains("std::string(\"50%1\\000x\", 6)"));
	}

	TEST_FUNCTION(missingValueFallback)
	{
		TEST_START;
		const QString h = LicenseTool::generateLicenseConfig(sampleDocument());
		// A missing key is off / 0 / "", whatever the property default is.
		TEST_ASSERT(h.contains("getBoolProperty(\"class\", false)"));            // default "1"
		TEST_ASSERT(h.contains("getIntProperty(\"max.projects\", 0)"));          // default "3"
		TEST_ASSERT(h.contains("getIntProperty(\"big.limit\", 0)"));
		TEST_ASSERT(h.contains("getTextProperty(\"support.level\", std::string())"));   // default "community"
		TEST_ASSERT(!h.contains("community") && !h.contains("true)"));
	}

	TEST_FUNCTION(names)
	{
		TEST_START;
		using namespace LicenseTool;
		TEST_ASSERT(propertyFunctionName("edition.pro") == "editionPro");
		TEST_ASSERT(propertyFunctionName("max_projects") == "maxProjects");
		TEST_ASSERT(propertyFunctionName("a.b_c.d") == "aBCD");
		TEST_ASSERT(propertyFunctionName("a..b_") == "aB");
		TEST_ASSERT(propertyFunctionName("x.2fa") == "x2fa");
		PD d = sampleDocument();
		LicenseTool::Property p;
		p.type = "bool";
		for (const char* k : {"delete", "serverUrl", "server.url", "make.license.request", "is_product_key", "hardware.salt", "namespace"})
		{
			p.key = k;
			d.properties.append(p);
		}
		const QMap<QString, QString> n = propertyFunctionNames(d);
		TEST_ASSERT(n.value("edition.pro") == "editionPro");
		TEST_ASSERT(n.value("max.projects") == "maxProjects");
		TEST_ASSERT(n.value("max") == "max_");
		TEST_ASSERT(n.value("class") == "class_");
		TEST_ASSERT(n.value("delete") == "delete_");
		TEST_ASSERT(n.value("namespace") == "namespace_");
		// "serverUrl" is not a valid key (upper case) and is skipped; the others avoid the generated names.
		TEST_ASSERT(!n.contains("serverUrl"));
		TEST_ASSERT(n.value("server.url") == "serverUrl_2");
		TEST_ASSERT(n.value("make.license.request") == "makeLicenseRequest_2");
		TEST_ASSERT(n.value("is_product_key") == "isProductKey_2");
		TEST_ASSERT(n.value("hardware.salt") == "hardwareSalt_2");
		QSet<QString> unique;
		for (const QString& v : n)
			unique.insert(v);
		TEST_ASSERT(unique.size() == n.size());
		for (const QString& v : n)
			TEST_ASSERT(!v.contains("__"));
		for (const char* macro : {"linux", "unix", "min", "max", "errno", "assert", "stdin", "stdout", "stderr", "offsetof", "interface", "small", "near", "far", "major", "minor"})
			TEST_ASSERT(LicenseTool::propertyFunctionName(macro) == QString(macro) + "_" && !LicenseTool::isValidCppNamespace(macro));
		TEST_ASSERT(propertyFunctionNames(d) == n);   // stable
	}

	TEST_FUNCTION(retiredAndModes)
	{
		TEST_START;
		PD d = sampleDocument();
		QString h = LicenseTool::generateLicenseConfig(d);
		TEST_ASSERT(h.contains("[[deprecated(\"retired license property\")]] inline bool oldFeature("));
		TEST_ASSERT(!h.contains("[[deprecated(\"retired license property\")]] inline bool editionPro("));
		TEST_ASSERT(h.contains("makeServerConfig") && h.contains("offlinePublicKey") && h.contains("serverPublicKey"));
		d.onlineMode = false;
		h = LicenseTool::generateLicenseConfig(d);
		TEST_ASSERT(!h.contains("makeServerConfig") && !h.contains("serverUrl") && !h.contains("sample-app.example.invalid"));
		d.onlineMode = true;
		d.offlineMode = false;
		h = LicenseTool::generateLicenseConfig(d);
		TEST_ASSERT(!h.contains("offlinePublicKey") && h.contains("makeServerConfig"));
	}

	TEST_FUNCTION(validation)
	{
		TEST_START;
		using namespace LicenseTool;
		TEST_ASSERT(isValidCppNamespace("AppLicense") && isValidCppNamespace("My_App2"));
		for (const char* bad : {"", "1abc", "a b", "a::b", "class", "a__b", "_x", "a-b", "x;y"})
			TEST_ASSERT(!isValidCppNamespace(bad));
		TEST_ASSERT(isValidHeaderName("LicenseConfig.h") && isValidHeaderName("my-license.hpp"));
		for (const char* bad : {"", "x.cpp", ".h", "a/b.h", "a\"b.h", "a b.h", "..h", "a..b.h"})
			TEST_ASSERT(!isValidHeaderName(bad));
		// An invalid namespace in the document falls back to the default instead of injecting code.
		PD d = sampleDocument();
		d.codegenNamespace = "x { evil(); } namespace y";
		TEST_ASSERT(LicenseTool::generateLicenseConfig(d).contains("namespace AppLicense"));
		TEST_ASSERT(!LicenseTool::generateLicenseConfig(d).contains("evil"));
	}

	TEST_FUNCTION(clashes)
	{
		TEST_START;
		using namespace LicenseTool;
		// A name depends on its own key only: adding a property never renames another one.
		PD d = sampleDocument();
		const QMap<QString, QString> before = propertyFunctionNames(d);
		QString err;
		LicenseTool::Property p;
		p.type = "bool";
		p.defaultValue = "0";
		p.key = "max_projects";   // same function name as max.projects
		TEST_ASSERT(!LicenseTool::addProperty(d, p, &err) && err.contains("maxProjects"));
		p.key = "server.url";     // a name of the generated code
		TEST_ASSERT(!LicenseTool::addProperty(d, p, &err) && err.contains("serverUrl"));
		p.key = "old.feature";    // retired property: key exists
		TEST_ASSERT(!LicenseTool::addProperty(d, p, &err));
		p.key = "extra.one";
		TEST_ASSERT(LicenseTool::addProperty(d, p, &err));
		for (auto it = before.begin(); it != before.end(); ++it)
			TEST_ASSERT(propertyFunctionNames(d).value(it.key()) == it.value());
		// Rename: refused on a clash, allowed to a free name or to the key's own name variant.
		d.licenses.clear();   // keys cannot change once a license exists
		LicenseTool::Property ren = d.properties.last();
		ren.key = "max.projects";
		TEST_ASSERT(!LicenseTool::changeProperty(d, "extra.one", ren, &err));
		ren.key = "edition_pro";
		TEST_ASSERT(!LicenseTool::changeProperty(d, "extra.one", ren, &err) && err.contains("editionPro"));
		ren.key = "extra.two";
		TEST_ASSERT(LicenseTool::changeProperty(d, "extra.one", ren, &err));
		// An old project that contains a clash: deterministic fallback, problem reported, nothing silently shared.
		PD old = sampleDocument();
		p.key = "max_projects";
		old.properties.append(p);
		p.key = "max.projects";
		old.properties.append(p);   // same key twice is ignored
		TEST_ASSERT(clashingPropertyKeys(old) == QStringList({"max.projects", "max_projects"}));
		const QMap<QString, QString> n = propertyFunctionNames(old);
		TEST_ASSERT(n.value("max.projects") == "maxProjects" && n.value("max_projects") == "maxProjects_2");
		TEST_ASSERT(codegenProblems(old).join("\n").contains("max_projects"));
		TEST_ASSERT(!LicenseTool::generateLicenseConfig(old).isEmpty());
	}

	// A private key generated here, in memory only.
	static QString inMemoryPrivatePem()
	{
		EVP_PKEY* key = EVP_RSA_gen(2048);
		BIO* bio = BIO_new(BIO_s_mem());
		PEM_write_bio_PrivateKey(bio, key, nullptr, nullptr, 0, nullptr, nullptr);
		char* data = nullptr;
		const long len = BIO_get_mem_data(bio, &data);
		const QString pem = QString::fromLatin1(data, static_cast<int>(len));
		BIO_free(bio);
		EVP_PKEY_free(key);
		return pem;
	}

	TEST_FUNCTION(problems)
	{
		TEST_START;
		PD d = sampleDocument();
		TEST_ASSERT(LicenseTool::codegenProblems(d).isEmpty());
		const QString priv = inMemoryPrivatePem();
		TEST_ASSERT(priv.contains("PRIVATE KEY"));
		PD x = d;
		x.offlineKey.publicPem = priv;
		TEST_ASSERT(!LicenseTool::codegenProblems(x).isEmpty());
		TEST_ASSERT(LicenseTool::generateLicenseConfig(x).isEmpty());
		x = d;
		x.serverKey.publicPem = priv;
		TEST_ASSERT(!LicenseTool::codegenProblems(x).isEmpty() && LicenseTool::generateLicenseConfig(x).isEmpty());
		x = d;
		x.offlineKey.publicPem = "-----BEGIN PUBLIC KEY-----\nAAAA\n-----END PUBLIC KEY-----\n";
		TEST_ASSERT(!LicenseTool::codegenProblems(x).isEmpty());
		x = d;
		x.offlineKey.publicPem.clear();
		TEST_ASSERT(!LicenseTool::codegenProblems(x).isEmpty());
		x.offlineMode = false;   // the key of a mode that is off does not matter
		TEST_ASSERT(LicenseTool::codegenProblems(x).isEmpty());
		x = d;
		x.serverUrl.clear();
		TEST_ASSERT(!LicenseTool::codegenProblems(x).isEmpty());
		x = d;
		x.serverKey.publicPem.clear();
		TEST_ASSERT(!LicenseTool::codegenProblems(x).isEmpty());
		// The new project fields survive the document round trip and old documents without them load.
		d.codegenLastSavedPath = "C:/src/LicenseConfig.h";
		d.codegenLastSavedAt = "2026-12-10T10:00:00";
		PD back;
		TEST_ASSERT(PD::fromJson(d.toJson(), back) && back.codegenLastSavedPath == d.codegenLastSavedPath && back.codegenLastSavedAt == d.codegenLastSavedAt);
		QJsonObject j = d.toJson();
		QJsonObject project = j["project"].toObject(), cg = project["codegen"].toObject();
		cg.remove("lastSavedPath");
		cg.remove("lastSavedAt");
		project["codegen"] = cg;
		j["project"] = project;
		PD old;
		TEST_ASSERT(PD::fromJson(j, old) && old.codegenLastSavedPath.isEmpty());
	}

	// LM-53: the request code carries the online hardware id when the online mask differs; without offline components it uses the online mask.
	TEST_FUNCTION(requestCodeOnlineMask)
	{
		TEST_START;
		using LicenseTool::generateLicenseConfig;
		PD d = sampleDocument();   // online, same mask
		TEST_ASSERT(generateLicenseConfig(d).contains("makeLicenseRequest(hardwareComponents, hardwareSalt());"));
		d.checks.onlineComponents = 3;
		TEST_ASSERT(generateLicenseConfig(d).contains("makeLicenseRequest(hardwareComponents, hardwareSalt(), onlineComponents);"));
		d.checks.tpmKey = "preferred";
		TEST_ASSERT(generateLicenseConfig(d).contains("makeLicenseRequestTpm(hardwareComponents, hardwareSalt(), onlineComponents);"));
		d = sampleDocument();
		d.onlineMode = false;
		d.checks.onlineComponents = 3;
		TEST_ASSERT(generateLicenseConfig(d).contains("makeLicenseRequest(hardwareComponents, hardwareSalt());"));   // no online mode: unchanged

		// online only, no binding: the request code exists and uses the online mask
		d = sampleDocument();
		d.offlineMode = false;
		d.checks.binding = "off";
		d.checks.tpmKey = "off";
		d.hardwareComponents = 0;
		d.checks.onlineComponents = 5;
		const QString g = generateLicenseConfig(d);
		TEST_ASSERT(g.contains("makeLicenseRequest(onlineComponents, hardwareSalt());") && !g.contains("makeMachineId"));
		d.onlineMode = false;
		TEST_ASSERT(!generateLicenseConfig(d).contains("inline std::string makeLicenseRequest"));
	}

	TEST_FUNCTION(usageExample)
	{
		TEST_START;
		PD d = sampleDocument();
		d.codegenFileName = "My.h";
		d.codegenNamespace = "Lic";
		const QString u = LicenseTool::generateUsageExample(d);
		TEST_ASSERT(u.contains("#include \"My.h\"") && u.contains("Lic::checkLicenseFile(") && u.contains("Lic::checkOnline(") && u.contains("Lic::deriveSecret(") && u.contains("Lic::makeLicenseRequest()"));
		TEST_ASSERT(u.contains("Lic::editionPro(license)"));
		TEST_ASSERT(!u.contains("oldFeature"));
	}

	static void compareWithFixture(const QString& path, const QString& generated, bool& ok)
	{
		ok = false;
		if (qEnvironmentVariableIsSet("LICENSETOOL_REGENERATE_FIXTURE"))
		{
			QFile out(path);
			if (out.open(QIODevice::WriteOnly | QIODevice::Truncate))
				out.write(generated.toUtf8());
			return;   // ok stays false: the run fails once, run again without the variable
		}
		QFile in(path);
		if (!in.open(QIODevice::ReadOnly))
			return;
		QString expected = QString::fromUtf8(in.readAll());
		expected.replace("\r\n", "\n");   // git may check out CRLF
		ok = expected == generated;
	}

	TEST_FUNCTION(referenceFile)
	{
		TEST_START;
		bool ok = false;
		compareWithFixture(headerPath(), LicenseTool::generateLicenseConfig(sampleDocument()), ok);
		TEST_MESSAGE("fixture missing or differs from the generator output; regenerate: see the comment at the top of TST_CodeGen.h (" + headerPath().toStdString() + ")");
		TEST_ASSERT(ok);
	}

	TEST_FUNCTION(referenceFileStrict)
	{
		TEST_START;
		bool ok = false;
		compareWithFixture(strictHeaderPath(), LicenseTool::generateLicenseConfig(strictDocument()), ok);
		TEST_MESSAGE("strict fixture missing or differs from the generator output; regenerate: see the comment at the top of TST_CodeGen.h (" + strictHeaderPath().toStdString() + ")");
		TEST_ASSERT(ok);
	}

	TEST_FUNCTION(profiles)
	{
		TEST_START;
		using LicenseTool::generateLicenseConfig;
		// Default profile: today's behaviour plus the always-present helpers.
		PD d = sampleDocument();
		QString t = generateLicenseConfig(d);
		for (const char* has : {"makeMachineId()", "makeMachineKey()", "makeLicenseRequest()", "makeClockState(", "checkLicenseFile(", "checkOnline(", "deriveSecret(",
								"onlineComponents", "makeServerConfig("})
			TEST_ASSERT_M(t.contains(has), has);
		TEST_ASSERT(t.contains("makeLicenseRequest(hardwareComponents") && !t.contains("makeLicenseRequestTpm"));
		TEST_ASSERT(!t.contains("registryPath") && !t.contains("useTpmClock") && !t.contains("isNodeLocked") && !t.contains("getValidUntil") && !t.contains("getTpmPolicy"));
		TEST_ASSERT(t.contains("license.check(offlinePublicKey(), makeMachineId(), makeClockState(clockStatePath))"));

		// binding off: no machine functions, empty hardware id
		d.checks.binding = "off";
		t = generateLicenseConfig(d);
		TEST_ASSERT(!t.contains("makeMachineId") && !t.contains("makeMachineKey") && !t.contains("deriveSecret"));
		TEST_ASSERT(t.contains("makeLicenseRequest(hardwareComponents, hardwareSalt());"));   // the online mode still has a request code
		TEST_ASSERT(t.contains("license.check(offlinePublicKey(), std::string(), makeClockState(clockStatePath))"));
		TEST_ASSERT(!LicenseTool::generateUsageExample(d).contains("makeLicenseRequest"));

		// clock off: no clock state, the 3 argument check, the online config has an empty ClockState
		d = sampleDocument();
		d.checks.clock = false;
		t = generateLicenseConfig(d);
		TEST_ASSERT(!t.contains("makeClockState") && t.contains("license.check(offlinePublicKey(), makeMachineId())"));
		TEST_ASSERT(t.contains("checkLicenseFile(const std::string& path, LicenseManager::License& license)"));

		// clock options
		d = sampleDocument();
		d.checks.clockRegistry = true;
		d.checks.tpmClock = true;
		d.hardwareSalt = "My App/1";
		t = generateLicenseConfig(d);
		TEST_ASSERT(t.contains("state.registryPath = \"Software\\\\LicenseManager\\\\My_App_1-") && t.contains("state.useTpmClock = true;"));
		// salts that reduce to the same slug (or are empty) get different registry keys
		auto registryLine = [](PD x, const char* salt) {
			x.checks.clockRegistry = true;
			x.hardwareSalt = salt;
			const QString g = LicenseTool::generateLicenseConfig(x);
			const int i = g.indexOf("state.registryPath");
			return g.mid(i, g.indexOf('\n', i) - i);
		};
		TEST_ASSERT(registryLine(sampleDocument(), "My App") != registryLine(sampleDocument(), "My_App"));
		TEST_ASSERT(registryLine(sampleDocument(), "") != registryLine(sampleDocument(), "app"));
		TEST_ASSERT(registryLine(sampleDocument(), "x") == registryLine(sampleDocument(), "x"));

		// the clock group applies with dates or leases: time off and offline only ignores the clock settings
		d = sampleDocument();
		d.checks.time = "off";
		d.checks.clockRegistry = true;
		d.onlineMode = false;
		t = generateLicenseConfig(d);
		TEST_ASSERT(!t.contains("makeClockState") && !t.contains("registryPath") && !t.contains("clockStatePath"));
		TEST_ASSERT(!LicenseTool::generateUsageExample(d).contains("clockStatePath"));
		d.onlineMode = true;
		TEST_ASSERT(generateLicenseConfig(d).contains("makeClockState"));

		// TPM key: request with TPM key; required minimums
		d = sampleDocument();
		d.checks.tpmKey = "preferred";
		t = generateLicenseConfig(d);
		TEST_ASSERT(t.contains("makeLicenseRequestTpm(hardwareComponents") && !t.contains("getTpmPolicy"));
		d.checks.tpmKey = "required";
		d.checks.time = "required";
		d.checks.binding = "required";
		t = generateLicenseConfig(d);
		TEST_ASSERT(t.contains("isNodeLocked") && t.contains("getValidUntil") && t.contains("TpmPolicy::required"));
		TEST_ASSERT(t.contains("wrongMachine") && t.contains("malformed") && t.contains("tpmRequired"));

		// own mask for the online identity; modes
		d = sampleDocument();
		d.checks.onlineComponents = 5;
		t = generateLicenseConfig(d);
		TEST_ASSERT(t.contains("static inline std::string deriveSecret(") && t.contains("NOT part of it"));
		TEST_ASSERT(t.contains("onlineComponents = 0x00000005u;") && t.contains("generate(onlineComponents, hardwareSalt())"));
		d = sampleDocument();
		TEST_ASSERT(generateLicenseConfig(d).contains("onlineComponents = 0x00000007u;"));
		d.onlineMode = false;
		t = generateLicenseConfig(d);
		TEST_ASSERT(!t.contains("onlineComponents") && !t.contains("checkOnline") && !t.contains("makeServerConfig") && t.contains("checkLicenseFile("));
		d = sampleDocument();
		d.offlineMode = false;
		t = generateLicenseConfig(d);
		TEST_ASSERT(!t.contains("checkLicenseFile") && t.contains("checkOnline(") && t.contains("deriveSecret(") && !t.contains("offlinePublicKey"));

		// problems
		d = sampleDocument();
		d.hardwareComponents = 0;
		d.checks.onlineComponents = 0;
		QStringList p = LicenseTool::codegenProblems(d);
		TEST_ASSERT(p.size() == 2);
		d.checks.binding = "off";
		TEST_ASSERT(LicenseTool::codegenProblems(d).size() == 1);   // online still has no mask
		d.checks.onlineComponents = 3;
		TEST_ASSERT(LicenseTool::codegenProblems(d).isEmpty());
		d.checks.tpmKey = "preferred";
		TEST_ASSERT(LicenseTool::codegenProblems(d).size() == 1);   // TPM key without binding
		d = sampleDocument();
		d.checks.clock = false;
		d.checks.tpmClock = true;
		TEST_ASSERT(LicenseTool::codegenProblems(d).size() == 1);

		// property names must not take a generated name
		for (const char* key : {"check.online", "derive.secret", "make.machine.id", "make.machine.key", "make.clock.state", "check.license.file", "online.components"})
			TEST_ASSERT_M(!LicenseTool::propertyNameClash(sampleDocument(), key).isEmpty(), key);
	}
};

TEST_INSTANTIATE(TST_CodeGen);

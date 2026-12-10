#pragma once

#include "UnitTest.h"
#include "LicenseManager.h"
#include "fixtures/InteropFixture.h"
#include <QByteArray>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <map>
#include <string>

/*
    Tests for the schema-3 license format (opaque signed payload), the legacy
    schema-2 format, the machine key / wrapped application key and the interop
    fixture produced by the Cloudflare Worker.
*/

// Schema-2 license + public key produced by the library BEFORE schema 3 existed
// (name "Legacy Customer", edition=pro, seats=5, validUntil 2999-12-31).
static const char* const schema2_licenseFile =
	"{\n"
	"    \"hardwareId\": \"\",\n"
	"    \"libraryInfo\": {\n"
	"        \"version\": \"01.00.0000\"\n"
	"    },\n"
	"    \"licenseData\": {\n"
	"        \"edition\": \"pro\",\n"
	"        \"seats\": \"5\"\n"
	"    },\n"
	"    \"name\": \"Legacy Customer\",\n"
	"    \"signature\": \"tary7JuQNMSbhBa9dxkGfXe3XENITsJFm0uICAlKJB0Yrz9Ry32132BznNnP6mVHPiyFone+PGr0a3QPwFmR7A7Fayao3alDOkUD8f8uowmHnFn3eb1Kjed+ILJObvdcY6hPrgu7S/3G9RddiJFPUPQBxiuglPJ7GdCg1TycKXuFC5YXUWi3vfvjtjcFVMOaJK4CrTrccNild+hXFSrejSPrCWOZc0RRX5gkRDkbwS4stBGFmQ8ii37V6aS29GXdJUzgBarw3x37BSDYMdEFV2280AyCyQgVRUp7bIhNwnC3JCH2U0UWMeFL4xe78nL0NXNGANvEkE1hz6N8wtD4Kw==\",\n"
	"    \"validFrom\": \"\",\n"
	"    \"validUntil\": \"2999-12-31\"\n"
	"}\n"
	"";
static const char* const schema2_publicKey =
	"-----BEGIN PUBLIC KEY-----\n"
	"MIIBIjANBgkqhkiG9w0BAQEFAAOCAQ8AMIIBCgKCAQEA0EeLCcQGvuzU5Vk/B2Tm\n"
	"ljqSSD78LogHKS0pxJU23q1TIuyuazAZJ4X6mVyamz1sCzEpB9GPH5PRSkZE/Hje\n"
	"SUNH3MIOoCgMY7aJCSvWzfCqWfjiAed0cHkBC0s9aUiLw8kGfkrmLe1gprShMyqs\n"
	"blquM8v9pmcKdQni0UcGXei1GCdbQAmKFs5gShJE+c4ddG/fu4FtlHeo43CiuEgC\n"
	"p8ZKE+rnonIUNDbQDMLTTL8dQV3yX8RIr0XZwQhqvG8YXG7aHxCYm3UUObbw/IMY\n"
	"gF1AavzbVLqS810fhKTKU8NCnOxWO2Qd4pqLJg3iVq41yfJpSnD/kJaX/cDMfXGD\n"
	"TQIDAQAB\n"
	"-----END PUBLIC KEY-----\n"
	"";

class TST_Schema3 : public UnitTest::Test
{
	TEST_CLASS(TST_Schema3)
public:
	TST_Schema3()
		: Test("TST_Schema3")
	{
		ADD_TEST(TST_Schema3::roundTrip);
		ADD_TEST(TST_Schema3::renameSamePathSpelledDifferently);
		ADD_TEST(TST_Schema3::legacyFixture);
		ADD_TEST(TST_Schema3::schema2RoundTrip);
		ADD_TEST(TST_Schema3::tamperPayload);
		ADD_TEST(TST_Schema3::setterAfterLoad);
		ADD_TEST(TST_Schema3::malformedPayload);
		ADD_TEST(TST_Schema3::issuedAtStable);
		ADD_TEST(TST_Schema3::machineKey);
		ADD_TEST(TST_Schema3::wrapUnwrap);
		ADD_TEST(TST_Schema3::deriveSecretWithMachineKey);
		ADD_TEST(TST_Schema3::interop);
	}

private:
	using HW = LicenseManager::HardwareId;
	using L = LicenseManager::License;
	using VR = LicenseManager::License::VerificationResult;

	static std::string payloadFileText(const std::string& payloadBytes)
	{
		QByteArray b64 = QByteArray(payloadBytes.data(), (int)payloadBytes.size()).toBase64();
		return std::string("{\"payload\":\"") + b64.constData() + "\",\"signature\":\"AAAA\"}";
	}

	// saveToFile after a rename must not delete the file it just wrote when the old path is the
	// same file spelled differently
	TEST_FUNCTION(renameSamePathSpelledDifferently)
	{
		TEST_START;
		std::string priv = L::generatePrivateKey();
		L lic;
		lic.setName("Alice");
		lic.setLicenseId("lic-1");
		lic.setNonce("n-1");
		TEST_ASSERT(lic.signLicense(priv));
		TEST_ASSERT(lic.saveToFile("RenameSamePath.lic"));

		L loaded;
		TEST_ASSERT(loaded.loadFromFile("RenameSamePath.lic"));
		loaded.setName("Bob");
		TEST_ASSERT(loaded.saveToFile("./RenameSamePath.lic"));
		TEST_ASSERT(QFile::exists("RenameSamePath.lic"));
		// a second save must not remove anything either
		loaded.setName("Carol");
		TEST_ASSERT(loaded.saveToFile(".\\RenameSamePath.lic"));
		TEST_ASSERT(QFile::exists("RenameSamePath.lic"));
		QFile::remove("RenameSamePath.lic");
	}

	TEST_FUNCTION(roundTrip)
	{
		TEST_START;
		std::string priv = L::generatePrivateKey();
		std::string pub = L::getPublicKeyFromPrivateKey(priv);

		L lic;
		lic.setLicenseData({{"secret", "SecretValue123"}});
		lic.setName("Alice");
		lic.setLicenseId("lic-1");
		lic.setNonce("n-1");
		TEST_ASSERT(lic.getSchema() == 3);
		TEST_ASSERT(lic.signLicense(priv));
		TEST_ASSERT(lic.saveToFile("Schema3RoundTrip.lic"));

		L loaded;
		TEST_ASSERT(loaded.loadFromFile("Schema3RoundTrip.lic"));
		TEST_ASSERT(loaded.getSchema() == 3);
		TEST_ASSERT(loaded.check(pub) == VR::valid);
		TEST_ASSERT(loaded == lic);
		QFile::remove("Schema3RoundTrip.lic");

		std::string text = lic.saveToString();
		TEST_ASSERT(text.find("\"payload\"") != std::string::npos);
		TEST_ASSERT(text.find("SecretValue123") == std::string::npos);
	}

	TEST_FUNCTION(legacyFixture)
	{
		TEST_START;
		L lic;
		TEST_ASSERT(lic.loadFromString(schema2_licenseFile));
		TEST_ASSERT(lic.getSchema() == 2);
		TEST_ASSERT(lic.getName() == "Legacy Customer");
		TEST_ASSERT(lic.check(schema2_publicKey) == VR::valid);
	}

	TEST_FUNCTION(schema2RoundTrip)
	{
		TEST_START;
		std::string priv = L::generatePrivateKey();
		std::string pub = L::getPublicKeyFromPrivateKey(priv);

		L lic;
		lic.setSchema(2);
		lic.setName("Bob");
		lic.setLicenseData({{"k", "v"}});
		TEST_ASSERT(lic.signLicense(priv));

		L loaded;
		TEST_ASSERT(loaded.loadFromString(lic.saveToString()));
		TEST_ASSERT(loaded.getSchema() == 2);
		TEST_ASSERT(loaded.check(pub) == VR::valid);
	}

	TEST_FUNCTION(tamperPayload)
	{
		TEST_START;
		std::string priv = L::generatePrivateKey();
		std::string pub = L::getPublicKeyFromPrivateKey(priv);
		L lic;
		lic.setName("Alice");
		TEST_ASSERT(lic.signLicense(priv));

		QJsonObject json = QJsonDocument::fromJson(QByteArray::fromStdString(lic.saveToString())).object();
		QString b64 = json["payload"].toString();
		b64[10] = (b64[10] == QChar('A')) ? QChar('B') : QChar('A');
		json["payload"] = b64;
		std::string tampered = QJsonDocument(json).toJson().toStdString();

		L loaded;
		loaded.loadFromString(tampered);
		TEST_ASSERT(loaded.check(pub) != VR::valid);
	}

	TEST_FUNCTION(setterAfterLoad)
	{
		TEST_START;
		std::string priv = L::generatePrivateKey();
		std::string pub = L::getPublicKeyFromPrivateKey(priv);
		L lic;
		lic.setName("Alice");
		TEST_ASSERT(lic.signLicense(priv));

		L loaded;
		TEST_ASSERT(loaded.loadFromString(lic.saveToString()));
		TEST_ASSERT(loaded.check(pub) == VR::valid);
		loaded.setName("Mallory");
		TEST_ASSERT(loaded.check(pub) == VR::invalidSignature);
	}

	TEST_FUNCTION(malformedPayload)
	{
		TEST_START;
		std::string priv = L::generatePrivateKey();
		std::string pub = L::getPublicKeyFromPrivateKey(priv);

		L wrongSchema;
		wrongSchema.loadFromString(payloadFileText("{\"schema\":7}"));
		TEST_ASSERT(wrongSchema.check(pub) == VR::malformed);

		L notJson;
		notJson.loadFromString(payloadFileText("this is not json"));
		TEST_ASSERT(notJson.check(pub) == VR::malformed);
	}

	TEST_FUNCTION(issuedAtStable)
	{
		TEST_START;
		std::string priv = L::generatePrivateKey();
		L lic;
		TEST_ASSERT(lic.getIssuedAt().empty());
		TEST_ASSERT(lic.signLicense(priv));
		std::string first = lic.getIssuedAt();
		TEST_ASSERT(!first.empty());
		lic.setName("changed");
		TEST_ASSERT(lic.signLicense(priv));
		TEST_ASSERT(lic.getIssuedAt() == first);
	}

	TEST_FUNCTION(machineKey)
	{
		TEST_START;
		std::string a = HW::generateMachineKey(HW::Default, "salt");
		TEST_ASSERT(a.size() == 64);
		TEST_ASSERT(a.find_first_not_of("0123456789abcdef") == std::string::npos);
		TEST_ASSERT(a == HW::generateMachineKey(HW::Default, "salt"));
		TEST_ASSERT(a != HW::generate(HW::Default, "salt"));
		TEST_ASSERT(a != HW::generateMachineKey(HW::Default, "other"));
	}

	TEST_FUNCTION(wrapUnwrap)
	{
		TEST_START;
		std::string mk = HW::generateMachineKey(HW::Default, "salt");
		std::string app = L::generateAppKey();
		TEST_ASSERT(app.size() == 64);

		L lic;
		TEST_ASSERT(lic.wrapAppKey(app, mk));
		TEST_ASSERT(lic.unwrapAppKey(mk) == app);
		TEST_ASSERT(lic.unwrapAppKey(HW::generateMachineKey(HW::Default, "other")).empty());

		std::string before = lic.getWrappedKey();
		TEST_ASSERT(!lic.wrapAppKey("", mk));
		TEST_ASSERT(!lic.wrapAppKey("abc", mk));
		TEST_ASSERT(!lic.wrapAppKey("zz", mk));
		TEST_ASSERT(!lic.wrapAppKey(app, "abcd"));
		TEST_ASSERT(lic.getWrappedKey() == before);

		// Upper-case hex input is accepted, output is lower case.
		std::string upper = app;
		for (char& c : upper) c = (char)std::toupper((unsigned char)c);
		TEST_ASSERT(lic.wrapAppKey(upper, mk));
		TEST_ASSERT(lic.unwrapAppKey(mk) == app);
	}

	TEST_FUNCTION(deriveSecretWithMachineKey)
	{
		TEST_START;
		std::string priv = L::generatePrivateKey();
		std::string pub = L::getPublicKeyFromPrivateKey(priv);
		std::string otherPub = L::getPublicKeyFromPrivateKey(L::generatePrivateKey());
		std::string mk = HW::generateMachineKey(HW::Default, "salt");

		L lic;
		TEST_ASSERT(lic.wrapAppKey(L::generateAppKey(), mk));
		TEST_ASSERT(lic.signLicense(priv));

		std::string s1 = lic.deriveSecret(pub, mk, "ctx");
		TEST_ASSERT(s1.size() == 64);
		TEST_ASSERT(s1 == lic.deriveSecret(pub, mk, "ctx"));
		TEST_ASSERT(s1 != lic.deriveSecret(pub, mk, "other"));
		TEST_ASSERT(lic.deriveSecret(pub, HW::generateMachineKey(HW::Default, "x"), "ctx").empty());
		TEST_ASSERT(lic.deriveSecret(otherPub, mk, "ctx").empty());
	}

	TEST_FUNCTION(interop)
	{
		TEST_START;
		L lic;
		TEST_ASSERT(lic.loadFromString(interop_licenseFile));
		TEST_ASSERT(lic.getSchema() == 3);
		TEST_ASSERT(lic.check(interop_publicKeyPem, interop_hardwareId, interop_nowIso) == VR::valid);
		TEST_ASSERT(lic.getName() == interop_name);
		TEST_ASSERT(lic.getLicenseId() == interop_licenseId);
		TEST_ASSERT(lic.getNonce() == interop_nonce);
		TEST_ASSERT(lic.getIssuedAt() == interop_issuedAt);
		TEST_ASSERT(lic.getValidUntil() == interop_validUntil);
		TEST_ASSERT(lic.getLicenseData().at("umlaut") == "Gr\xc3\xbc\xc3\x9f" "e");
		TEST_ASSERT(lic.unwrapAppKey(interop_machineKey) == interop_appKeyHex);
		TEST_ASSERT(lic.check(interop_publicKeyPem, std::string(64, 'f'), interop_nowIso) == VR::wrongMachine);
		TEST_ASSERT(lic.check(interop_publicKeyPem, interop_hardwareId, "2026-02-01T00:00:00") == VR::expired);
	}
};

TEST_INSTANTIATE(TST_Schema3);

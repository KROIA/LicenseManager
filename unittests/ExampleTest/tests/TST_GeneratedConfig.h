#pragma once

#include "UnitTest.h"
#include "LicenseManager.h"
#include "fixtures/LicenseConfigSample.h"
#include "fixtures/LicenseConfigStrict.h"
#include "fixtures/StrictTestKey.h"
#include <QByteArray>
#include <QCryptographicHash>
#include <QFile>
#include <cstdint>
#include <openssl/evp.h>
#include <openssl/rsa.h>
#include <openssl/x509.h>

/*
    The header written by the License Manager Tool (code generation, spec 11) compiles and works.
    fixtures/LicenseConfigSample.h is generated from the sample document of LicenseProjectTest
    (TST_CodeGen.h, which also compares the generator output with that file and says how to regenerate it).
*/
class TST_GeneratedConfig : public UnitTest::Test
{
	TEST_CLASS(TST_GeneratedConfig)
public:
	TST_GeneratedConfig()
		: Test("TST_GeneratedConfig")
	{
		ADD_TEST(TST_GeneratedConfig::defaults);
		ADD_TEST(TST_GeneratedConfig::setValues);
		ADD_TEST(TST_GeneratedConfig::unparsable);
		ADD_TEST(TST_GeneratedConfig::constantsAndWrappers);
		ADD_TEST(TST_GeneratedConfig::strictMinimums);
	}

private:
	using L = LicenseManager::License;

	TEST_FUNCTION(defaults)
	{
		TEST_START;
		// LM-51: a missing key is off / 0 / "", whatever the property default says.
		L lic;
		TEST_ASSERT(AppLicense::editionPro(lic) == false);
		TEST_ASSERT(AppLicense::maxProjects(lic) == 0);
		TEST_ASSERT(AppLicense::bigLimit(lic) == 0);
		TEST_ASSERT(AppLicense::supportLevel(lic) == "");
		TEST_ASSERT(AppLicense::uiTitle(lic) == "");
		TEST_ASSERT(AppLicense::class_(lic) == false);
		TEST_ASSERT(AppLicense::max_(lic) == 0);
#if defined(_MSC_VER)
#pragma warning(suppress : 4996)
#endif
		TEST_ASSERT(AppLicense::oldFeature(lic) == false);   // deprecated, still readable
	}

	TEST_FUNCTION(setValues)
	{
		TEST_START;
		L lic;
		lic.setLicenseData({{"edition.pro", "1"}, {"max.projects", "42"}, {"big.limit", "-7"},
							{"support.level", "priority"}, {"ui.title", ""}, {"class", "0"}});
		TEST_ASSERT(AppLicense::editionPro(lic) == true);
		TEST_ASSERT(AppLicense::maxProjects(lic) == 42);
		TEST_ASSERT(AppLicense::bigLimit(lic) == -7);
		TEST_ASSERT(AppLicense::supportLevel(lic) == "priority");
		TEST_ASSERT(AppLicense::uiTitle(lic) == "");
		TEST_ASSERT(AppLicense::class_(lic) == false);
		// survives the file format
		L loaded;
		TEST_ASSERT(loaded.loadFromString(lic.saveToString()));
		TEST_ASSERT(AppLicense::maxProjects(loaded) == 42 && AppLicense::supportLevel(loaded) == "priority");
	}

	TEST_FUNCTION(unparsable)
	{
		TEST_START;
		L lic;
		lic.setLicenseData({{"edition.pro", "yes"}, {"max.projects", "12a"}, {"big.limit", "9223372036854775808"}});
		TEST_ASSERT(AppLicense::editionPro(lic) == false);
		TEST_ASSERT(AppLicense::maxProjects(lic) == 0);
		TEST_ASSERT(AppLicense::bigLimit(lic) == 0);
	}

	TEST_FUNCTION(constantsAndWrappers)
	{
		TEST_START;
		TEST_ASSERT(AppLicense::hardwareComponents == 7u);
		TEST_ASSERT(AppLicense::hardwareSalt() == "sample-app");
		const std::string offlineKey = AppLicense::offlinePublicKey();
		TEST_ASSERT(offlineKey.rfind("-----BEGIN PUBLIC KEY-----\n", 0) == 0);
		TEST_ASSERT(offlineKey.size() > 100 && offlineKey.substr(offlineKey.size() - 25) == "-----END PUBLIC KEY-----\n");
		TEST_ASSERT(AppLicense::serverPublicKey() != offlineKey && AppLicense::serverPublicKey().rfind("-----BEGIN PUBLIC KEY-----", 0) == 0);
		TEST_ASSERT(AppLicense::serverUrl() == "https://sample-app.example.invalid");
		// Product key helpers
		TEST_ASSERT(AppLicense::isProductKey("x3hnp-7wkq4-rtb9c-dm2fg-v8yaj"));
		TEST_ASSERT(!AppLicense::isProductKey("x3hnp"));
		TEST_ASSERT(AppLicense::normalizeLicenseId("x3hnp-7wkq4-rtb9c-dm2fg-v8yaj") == "X3HNP7WKQ4RTB9CDM2FGV8YAJ");
		TEST_ASSERT(AppLicense::normalizeLicenseId("hello") == "hello");
		// Request code: "" when this machine has no usable component, else a request code
		const std::string req = AppLicense::makeLicenseRequest();
		TEST_ASSERT(req.empty() || req.rfind("LMREQ1:", 0) == 0);
		// Server config
		LicenseManager::LicenseServer::Config c = AppLicense::makeServerConfig("ID", "lease.lic", "clock.bin");
		TEST_ASSERT(c.serverUrl == AppLicense::serverUrl() && c.licenseId == "ID" && c.publicKey == AppLicense::serverPublicKey());
		TEST_ASSERT(c.leaseFilePath == "lease.lic" && c.clockState.filePath == "clock.bin" && c.clockState.key == c.machineKey);
		TEST_ASSERT(c.hardwareId == LicenseManager::HardwareId::generate(7u, "sample-app"));
		TEST_ASSERT(!c.noLog && AppLicense::makeServerConfig("ID", "lease.lic", "clock.bin", true).noLog);   // LM-64
		// Release wrappers: arguments are rejected before the network is touched when the license id is empty
		LicenseManager::LicenseServer::ReleaseInfo info;
		TEST_ASSERT(AppLicense::releaseStatus("", "lease.lic", "clock.bin", info) == LicenseManager::LicenseServer::Result::badRequest);
		TEST_ASSERT(AppLicense::releaseSeat("", "lease.lic", "clock.bin", &info) == LicenseManager::LicenseServer::Result::badRequest);
	}

	// A license signed with the strict fixture's test key; the generated checkLicenseFile enforces the required minimums.
	TEST_FUNCTION(strictMinimums)
	{
		TEST_START;
		namespace S = AppLicenseStrict;
		using VR = L::VerificationResult;
		const std::string priv = StrictTestKey::testOnlyPrivatePem();
		TEST_ASSERT(S::hardwareComponents == 7u && S::onlineComponents == 7u);
		const std::string licFile = "TST_GeneratedConfig_strict.lic", clockFile = "TST_GeneratedConfig_strict.clock";
		struct Cleanup
		{
			std::string a, b, key, requestKey;
			~Cleanup()
			{
				if (!requestKey.empty())
					LicenseManager::Tpm::deleteKey(requestKey);
				QFile::remove(QString::fromStdString(a));
				QFile::remove(QString::fromStdString(b));
				if (!key.empty())
					LicenseManager::Tpm::deleteKey(key);
			}
		} cleanup{licFile, clockFile, std::string(), std::string()};
		QFile::remove(QString::fromStdString(clockFile));
		// makeLicenseRequest creates the TPM key of the salt ("LM-" + first 32 hex of SHA-256("LMTPMKEY1\x1e" + salt)); this test removes it again
		{
			const std::string in = "LMTPMKEY1\x1e" + S::hardwareSalt();
			cleanup.requestKey = "LM-" + QCryptographicHash::hash(QByteArray(in.data(), static_cast<int>(in.size())), QCryptographicHash::Sha256).toHex().left(32).toStdString();
		}
		TEST_ASSERT(S::makeLicenseRequest().empty() || S::makeLicenseRequest().rfind("LMREQ", 0) == 0);
		const std::string hw = S::makeMachineId();
		if (hw.empty())
		{
			TEST_MESSAGE("skipped: no hardware component available");
			return;
		}
		TEST_ASSERT(S::makeClockState("x").filePath == "x" && !S::makeClockState("x").key.empty() && S::makeClockState("x").registryPath.empty());

		auto check = [&](L& lic) {
			lic.signLicense(priv);
			lic.saveToFile(licFile);
			L loaded;
			return S::checkLicenseFile(licFile, loaded, clockFile);
		};
		// not bound -> wrongMachine
		L unbound;
		unbound.setValidUntil("2999-12-31");
		TEST_ASSERT(check(unbound) == VR::wrongMachine);
		// bound, no end -> malformed
		L noEnd;
		noEnd.setHardwareId(hw);
		TEST_ASSERT(check(noEnd) == VR::malformed);
		// bound, dated, no TPM key -> tpmRequired
		L noTpm;
		noTpm.setHardwareId(hw);
		noTpm.setValidUntil("2999-12-31");
		TEST_ASSERT(check(noTpm) == VR::tpmRequired);
		// TPM policy preferred is not enough
		const std::string appKey = L::generateAppKey();
		L preferred;
		preferred.setHardwareId(hw);
		preferred.setValidUntil("2999-12-31");
		TEST_ASSERT(preferred.wrapAppKeyTpm(appKey, "LMTest-strictcfg", testDer(), L::TpmPolicy::preferred));
		TEST_ASSERT(check(preferred) == VR::tpmRequired);
		// required, but this PC does not hold the key -> tpmRequired
		L foreign;
		foreign.setHardwareId(hw);
		foreign.setValidUntil("2999-12-31");
		TEST_ASSERT(foreign.wrapAppKeyTpm(appKey, "LMTest-strictcfg-missing", testDer(), L::TpmPolicy::required));
		TEST_ASSERT(check(foreign) == VR::tpmRequired);
		// wrong signature key is invalid whatever the rest says
		L other;
		other.setHardwareId(hw);
		other.setValidUntil("2999-12-31");
		TEST_ASSERT(other.signLicense(L::generatePrivateKey()) && other.saveToFile(licFile));
		L loaded;
		TEST_ASSERT(S::checkLicenseFile(licFile, loaded, clockFile) == VR::invalidSignature);
		TEST_ASSERT(S::checkLicenseFile("does-not-exist.lic", loaded, clockFile) == VR::malformed);

		// conforming: needs a real TPM key
		if (!LicenseManager::Tpm::isAvailable())
		{
			TEST_MESSAGE("TPM-valid path skipped: no TPM 2.0 available");
			return;
		}
		cleanup.key = "LMTest-strictcfg";
		const std::string der = LicenseManager::Tpm::ensureKey(cleanup.key);
		TEST_ASSERT(!der.empty());
		L good;
		good.setHardwareId(hw);
		good.setValidUntil("2999-12-31");
		TEST_ASSERT(good.wrapAppKeyTpm(appKey, cleanup.key, der, L::TpmPolicy::required));
		TEST_ASSERT(check(good) == VR::valid);
		L secret;
		TEST_ASSERT(secret.loadFromFile(licFile) && !S::deriveSecret(secret, "ctx").empty());
	}

	static std::string testDer()
	{
		static const std::string der = [] {
			EVP_PKEY* k = EVP_RSA_gen(2048);
			unsigned char* b = nullptr;
			const int n = i2d_PUBKEY(k, &b);
			std::string r = n > 0 ? std::string(reinterpret_cast<char*>(b), static_cast<size_t>(n)) : std::string();
			OPENSSL_free(b);
			EVP_PKEY_free(k);
			return r;
		}();
		return der;
	}
};

TEST_INSTANTIATE(TST_GeneratedConfig);

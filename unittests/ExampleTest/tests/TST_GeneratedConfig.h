#pragma once

#include "UnitTest.h"
#include "LicenseManager.h"
#include "fixtures/LicenseConfigSample.h"
#include <cstdint>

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
	}

private:
	using L = LicenseManager::License;

	TEST_FUNCTION(defaults)
	{
		TEST_START;
		L lic;
		TEST_ASSERT(AppLicense::editionPro(lic) == false);
		TEST_ASSERT(AppLicense::maxProjects(lic) == 3);
		TEST_ASSERT(AppLicense::bigLimit(lic) == INT64_MIN);
		TEST_ASSERT(AppLicense::supportLevel(lic) == "community");
		TEST_ASSERT(AppLicense::uiTitle(lic) == "Say \"hi\" \\ ??/ \xC3\xBC");
		TEST_ASSERT(AppLicense::class_(lic) == true);
		TEST_ASSERT(AppLicense::max_(lic) == 10);
#if defined(_MSC_VER)
#pragma warning(suppress : 4996)
#endif
		TEST_ASSERT(AppLicense::oldFeature(lic) == true);   // deprecated, still readable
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
		TEST_ASSERT(AppLicense::uiTitle(lic) == "");   // set to empty: not the default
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
		TEST_ASSERT(AppLicense::maxProjects(lic) == 3);
		TEST_ASSERT(AppLicense::bigLimit(lic) == INT64_MIN);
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
	}
};

TEST_INSTANTIATE(TST_GeneratedConfig);

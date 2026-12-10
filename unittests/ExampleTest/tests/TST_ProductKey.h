#pragma once

#include "UnitTest.h"
#include "LicenseManager.h"
#include "fixtures/ProductKeyExamples.h"
#include <QByteArray>
#include <set>
#include <string>

/*
    Library functions behind the generated code (spec LicenseManagementTool.md section 11):
    product keys (parity with server/cloudflare/scripts/license.mjs), typed property getters,
    license request codes.
*/
class TST_ProductKey : public UnitTest::Test
{
	TEST_CLASS(TST_ProductKey)
public:
	TST_ProductKey()
		: Test("TST_ProductKey")
	{
		ADD_TEST(TST_ProductKey::sharedExamples);
		ADD_TEST(TST_ProductKey::edgeCases);
		ADD_TEST(TST_ProductKey::generateId);
		ADD_TEST(TST_ProductKey::properties);
		ADD_TEST(TST_ProductKey::requestRoundTrip);
		ADD_TEST(TST_ProductKey::requestRejects);
	}

private:
	using HW = LicenseManager::HardwareId;
	using L = LicenseManager::License;

	static std::string request(const std::string& json, bool padded = false)
	{
		QByteArray b = QByteArray(json.data(), (int)json.size())
			.toBase64(QByteArray::Base64UrlEncoding | (padded ? QByteArray::Base64Options() : QByteArray::OmitTrailingEquals));
		return "LMREQ1:" + std::string(b.constData(), (size_t)b.size());
	}

	TEST_FUNCTION(sharedExamples)
	{
		TEST_START;
		for (int i = 0; i < productKeyExampleCount; ++i)
		{
			const ProductKeyExample& e = productKeyExamples[i];
			TEST_MESSAGE("example " + std::to_string(i));
			TEST_ASSERT(L::normalizeLicenseId(e.input) == e.id);
			TEST_ASSERT(L::isProductKey(e.input) == e.isKey);
			TEST_ASSERT(L::formatProductKey(e.id) == e.grouped);
		}
	}

	TEST_FUNCTION(edgeCases)
	{
		TEST_START;
		const std::string key = "X3HNP7WKQ4RTB9CDM2FGV8YAJ";
		const std::string nul = key + std::string(1, '\0');
		TEST_ASSERT(L::normalizeLicenseId(nul) == nul);
		TEST_ASSERT(!L::isProductKey(nul));
		TEST_ASSERT(!L::isProductKey(key.substr(0, 24) + std::string(1, '\0')));
		TEST_ASSERT(L::formatProductKey(key.substr(0, 24) + std::string(1, '\0')) == key.substr(0, 24) + std::string(1, '\0'));
		// invalid UTF-8 spliced into a valid key (replacing/adding one char) -> unchanged, not a key
		for (const char* bad : {"\x80", "\xC0\xAF", "\xE0\x80\xAD", "\xED\xA0\x80", "\xF5\x80\x80\x80", "\xF4\x90\x80\x80"})
		{
			std::string t = key.substr(0, 10) + bad + key.substr(10);
			TEST_ASSERT(L::normalizeLicenseId(t) == t);
			TEST_ASSERT(!L::isProductKey(t));
		}
		std::string trunc = key + "\xE2\x80";
		TEST_ASSERT(L::normalizeLicenseId(trunc) == trunc && !L::isProductKey(trunc));
		// whitespace stripped
		for (const char* ws : {"\xE1\x9A\x80", "\xE2\x80\xA8", "\xE2\x80\xA9", "\xE3\x80\x80"})
		{
			std::string t = key.substr(0, 10) + ws + key.substr(10);
			TEST_ASSERT(L::normalizeLicenseId(t) == key && L::isProductKey(t));
		}
		std::string emoji = key.substr(0, 10) + "\xF0\x9F\x98\x80" + key.substr(10);
		TEST_ASSERT(L::normalizeLicenseId(emoji) == emoji && !L::isProductKey(emoji));
	}

	TEST_FUNCTION(generateId)
	{
		TEST_START;
		std::set<std::string> seen;
		bool good = true;
		for (int i = 0; i < 1000; ++i)
		{
			std::string id = L::generateLicenseId();
			good = good && id.size() == 25 && L::isProductKey(id) && L::normalizeLicenseId(id) == id
				&& L::normalizeLicenseId(L::formatProductKey(id)) == id;   // one assert below: no per-iteration output
			seen.insert(id);
		}
		TEST_ASSERT(good);
		TEST_ASSERT(seen.size() == 1000);
	}

	TEST_FUNCTION(properties)
	{
		TEST_START;
		L lic;
		lic.setLicenseData({
			{"b1", "1"}, {"b0", "0"}, {"bt", "true"},
			{"min", "-9223372036854775808"}, {"max", "9223372036854775807"},
			{"over", "9223372036854775808"}, {"under", "-9223372036854775809"},
			{"junk", "12a"}, {"lead", " 12"}, {"trail", "12 "}, {"empty", ""}, {"plus", "+5"}, {"neg", "-7"},
			{"t", "hello"}});
		TEST_ASSERT(lic.getBoolProperty("b1", false) == true);
		TEST_ASSERT(lic.getBoolProperty("b0", true) == false);
		TEST_ASSERT(lic.getBoolProperty("bt", true) == true);
		TEST_ASSERT(lic.getBoolProperty("bt", false) == false);
		TEST_ASSERT(lic.getBoolProperty("missing", true) == true);
		TEST_ASSERT(lic.getIntProperty("min", 5) == INT64_MIN);
		TEST_ASSERT(lic.getIntProperty("max", 5) == INT64_MAX);
		TEST_ASSERT(lic.getIntProperty("neg", 5) == -7);
		for (const char* k : {"over", "under", "junk", "lead", "trail", "empty", "plus", "missing", "t"})
			TEST_ASSERT(lic.getIntProperty(k, 42) == 42);
		TEST_ASSERT(lic.getTextProperty("t", "d") == "hello");
		TEST_ASSERT(lic.getTextProperty("empty", "d") == "");
		TEST_ASSERT(lic.getTextProperty("missing", "d") == "d");
	}

	TEST_FUNCTION(requestRoundTrip)
	{
		TEST_START;
		const std::uint32_t comps = HW::Default;
		std::string code = HW::makeLicenseRequest(comps, "salt-A");
		TEST_ASSERT(code.rfind("LMREQ1:", 0) == 0);
		TEST_ASSERT(code.find('=') == std::string::npos);
		std::string h = HW::generate(comps, "salt-A"), k = HW::generateMachineKey(comps, "salt-A");
		std::string oh, ok;
		TEST_ASSERT(HW::parseLicenseRequest(code, oh, ok));
		TEST_ASSERT(oh == h && ok == k);
		TEST_ASSERT(HW::parseLicenseRequest("  \n" + code + "\r\n ", oh, ok));
		TEST_ASSERT(oh == h && ok == k);
		// padded form accepted
		TEST_ASSERT(HW::parseLicenseRequest(request("{\"h\":\"" + h + "\",\"k\":\"" + k + "\"}", true), oh, ok));
		TEST_ASSERT(oh == h && ok == k);
		// bare hardware id
		TEST_ASSERT(HW::parseLicenseRequest(h, oh, ok));
		TEST_ASSERT(oh == h && ok.empty());
		TEST_ASSERT(HW::parseLicenseRequest(" \t" + h + "\n", oh, ok));
		TEST_ASSERT(oh == h && ok.empty());
		// no available component -> no request
		TEST_ASSERT(HW::makeLicenseRequest(0, "x").empty());
	}

	TEST_FUNCTION(requestRejects)
	{
		TEST_START;
		const std::string h(64, 'a'), k(64, 'b');
		auto json = [&](const std::string& hh, const std::string& kk) { return "{\"h\":\"" + hh + "\",\"k\":\"" + kk + "\"}"; };
		std::string oh = "x", ok = "y";
		TEST_ASSERT(HW::parseLicenseRequest(request(json(h, k)), oh, ok));
		TEST_ASSERT(oh == h && ok == k);
		// 512 chars accepted (see below), 513 rejected (extra JSON field "p" is tolerated)
		{
			std::string at512, at513;
			for (size_t n = 0; n < 600 && at513.empty(); ++n)
			{
				std::string c = request("{\"h\":\"" + h + "\",\"k\":\"" + k + "\",\"p\":\"" + std::string(n, 'p') + "\"}");
				if (c.size() == 511 && at512.empty()) at512 = c;
				if (c.size() == 513) at513 = c;
			}
			at512 += "="; // 512 chars: no unpadded code has that length, a stray '=' is tolerated
			TEST_ASSERT(at512.size() == 512 && !at513.empty());
			TEST_ASSERT(HW::parseLicenseRequest(at512, oh, ok));
			TEST_ASSERT(!HW::parseLicenseRequest(at513, oh, ok));
		}
		std::string good = request(json(h, k));
		TEST_ASSERT(!HW::parseLicenseRequest(good.substr(0, 20) + " " + good.substr(20), oh, ok));
		TEST_ASSERT(!HW::parseLicenseRequest(h + "x", oh, ok));
		const std::string bad[] = {
			request(json(h, k)) + std::string(512, 'A'),                  // too long
			"LMREQ1:", "LMREQ1:====", "LMREQ1:!!!!",                                                 // bad base64
			"LMREQ1:A",                                                    // impossible length
			request("[1,2]"),                                              // not an object
			request("\"text\""),
			request("{\"h\":\"" + h + "\"}"),                              // missing field
			request("{\"k\":\"" + k + "\"}"),
			request(json(std::string(64, 'A'), k)),                        // uppercase hex
			request(json(h, std::string(63, 'b'))),                        // 63 chars
			request("{\"h\":1,\"k\":2}"),
			"garbage" + request(json(h, k)),                               // prefix
			"LMREQ2:" + request(json(h, k)).substr(7),
			request(json(h, k)).substr(7),                                 // no tag
			std::string(63, 'a'), std::string(64, 'A'), h + h, "", "   ",
		};
		for (const std::string& s : bad)
		{
			oh = "x"; ok = "y";
			TEST_ASSERT(!HW::parseLicenseRequest(s, oh, ok));
			TEST_ASSERT(oh.empty() && ok.empty());
		}
	}
};

TEST_INSTANTIATE(TST_ProductKey);

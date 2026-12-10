#pragma once

#include "UnitTest.h"
#include "LicenseManager.h"
#include "fixtures/Schema4Fixture.h"
#include <QByteArray>
#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>
#include <vector>
#include <openssl/evp.h>
#include <openssl/x509.h>

/*
    Schema 4 (seats bound to PCs, LM-53): format, strict loading, tamper cases, key unwrap, the 1000
    entry cap, never a lease, and the "o" / "om" keys of the request codes.
*/

class TST_Schema4 : public UnitTest::Test
{
	TEST_CLASS(TST_Schema4)
public:
	TST_Schema4()
		: Test("TST_Schema4")
	{
		ADD_TEST(TST_Schema4::roundTrip);
		ADD_TEST(TST_Schema4::sortedAndLimits);
		ADD_TEST(TST_Schema4::unwrapPerSeat);
		ADD_TEST(TST_Schema4::schemaRules);
		ADD_TEST(TST_Schema4::tamper);
		ADD_TEST(TST_Schema4::malformed);
		ADD_TEST(TST_Schema4::neverALease);
		ADD_TEST(TST_Schema4::schema3Unchanged);
		ADD_TEST(TST_Schema4::thousandSeats);
		ADD_TEST(TST_Schema4::fixture);
		ADD_TEST(TST_Schema4::requestOnline);
		ADD_TEST(TST_Schema4::requestOnlineRejects);
		ADD_TEST(TST_Schema4::requestLengths);
	}

private:
	using HW = LicenseManager::HardwareId;
	using L = LicenseManager::License;
	using VR = LicenseManager::License::VerificationResult;
	using Err = LicenseManager::HardwareId::RequestError;

	static std::string hex64(char c) { return std::string(64, c); }

	static std::string sha(const std::string& s)
	{
		const QByteArray d = QCryptographicHash::hash(QByteArray(s.data(), (int)s.size()), QCryptographicHash::Sha256).toHex();
		return std::string(d.constData(), (size_t)d.size());
	}

	static std::string b64url(const std::string& s)
	{
		QByteArray b = QByteArray::fromRawData(s.data(), (int)s.size())
						   .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
		return std::string(b.constData(), (size_t)b.size());
	}

	static std::string withSum(const std::string& code)
	{
		return code + "." + sha("LMREQCHK1\x1e" + code).substr(0, 8);
	}

	static const std::string& appKey()
	{
		static const std::string k = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
		return k;
	}

	// Signed schema 4 license with the given seats (machine key "" = seat without wrapped key).
	static L makeLicense(const std::string& priv, const std::vector<std::pair<std::string, std::string>>& seats)
	{
		L lic;
		lic.setSchema(4);
		lic.setLicenseId("lic-4");
		lic.setName("Alice");
		lic.setLicenseData({ { "edition", "pro" } });
		for (const auto& s : seats)
			if (!lic.addSeat(s.first, s.second.empty() ? std::string() : appKey(), s.second))
				return L();
		if (!lic.signLicense(priv))
			return L();
		return lic;
	}

	// File text with the given payload bytes, signed with priv (so only the payload rules can reject it).
	static std::string craft(const std::string& priv, const std::string& payloadJson)
	{
		QByteArray b64 = QByteArray(payloadJson.data(), (int)payloadJson.size()).toBase64();
		return std::string("{\"payload\":\"") + b64.constData() + "\",\"signature\":\"" +
			   L::signMessage(priv, payloadJson) + "\"}";
	}

	static std::string seatJson(const std::string& h, const std::string& k)
	{
		return "{\"h\":\"" + h + "\",\"k\":\"" + k + "\"}";
	}

	static std::string validK()
	{
		const QByteArray b = QByteArray(60, 'A').toBase64();
		return std::string(b.constData(), (size_t)b.size());
	}

	static std::string payloadWith(const std::string& seatsJson, const std::string& extra = std::string())
	{
		return "{\"schema\":4,\"licenseId\":\"x\",\"name\":\"n\",\"licenseData\":{},\"validFrom\":\"\",\"validUntil\":\"\","
			   "\"issuedAt\":\"2026-01-01T00:00:00\",\"nonce\":\"\"" + extra + ",\"seats\":" + seatsJson + "}";
	}

	static QJsonObject payloadOf(const L& lic)
	{
		QJsonObject json = QJsonDocument::fromJson(QByteArray::fromStdString(lic.saveToString())).object();
		const QByteArray raw = QByteArray::fromBase64(json["payload"].toString().toUtf8());
		return QJsonDocument::fromJson(raw).object();
	}

	// File text for a modified payload that keeps the old signature.
	static std::string withPayload(const L& lic, const QJsonObject& payload)
	{
		QJsonObject json = QJsonDocument::fromJson(QByteArray::fromStdString(lic.saveToString())).object();
		json["payload"] = QString::fromLatin1(QJsonDocument(payload).toJson(QJsonDocument::Compact).toBase64());
		return QJsonDocument(json).toJson().toStdString();
	}

	TEST_FUNCTION(roundTrip)
	{
		TEST_START;
		std::string priv = L::generatePrivateKey();
		std::string pub = L::getPublicKeyFromPrivateKey(priv);
		L lic = makeLicense(priv, { { hex64('c'), hex64('1') }, { hex64('a'), "" }, { hex64('b'), hex64('2') } });
		TEST_ASSERT(lic.getSchema() == 4);
		TEST_ASSERT(lic.isNodeLocked());
		TEST_ASSERT(lic.getHardwareId().empty() && lic.getWrappedKey().empty());
		TEST_ASSERT(lic.getSeats().size() == 3);
		TEST_ASSERT(lic.saveToFile("Schema4RoundTrip.lic"));

		L loaded;
		TEST_ASSERT(loaded.loadFromFile("Schema4RoundTrip.lic"));
		QFile::remove("Schema4RoundTrip.lic");
		TEST_ASSERT(loaded.getSchema() == 4);
		TEST_ASSERT(loaded == lic);
		TEST_ASSERT(loaded.getSeats() == lic.getSeats());
		TEST_ASSERT(loaded.getSeats()[0].hardwareId == hex64('a'));
		TEST_ASSERT(loaded.getSeats()[2].hardwareId == hex64('c'));
		for (char c : { 'a', 'b', 'c' })
			TEST_ASSERT(loaded.check(pub, hex64(c)) == VR::valid);
		TEST_ASSERT(loaded.check(pub, hex64('d')) == VR::wrongMachine);
		TEST_ASSERT(loaded.check(pub, std::string()) == VR::wrongMachine);
		TEST_ASSERT(loaded.check(pub, hex64('A')) == VR::wrongMachine);
		TEST_ASSERT(loaded.check(L::getPublicKeyFromPrivateKey(L::generatePrivateKey()), hex64('a')) == VR::invalidSignature);
		TEST_ASSERT(loaded.isVerified(pub));
		TEST_ASSERT(loaded.getLicenseData().at("edition") == "pro");
		// the payload names no schema 3 fields
		const QJsonObject p = payloadOf(lic);
		TEST_ASSERT(p["schema"].toInt() == 4 && p.contains("seats"));
		for (const char* k : { "hardwareId", "wrappedKey", "tpmPolicy", "tpmKey", "tpmPub", "tpmWrapped", "tpmCommit" })
			TEST_ASSERT(!p.contains(k));
		// copy keeps the seats
		L copy(loaded);
		TEST_ASSERT(copy == loaded && copy.check(pub, hex64('b')) == VR::valid);
		copy.removeSeat(hex64('b'));
		TEST_ASSERT(copy != loaded);
	}

	TEST_FUNCTION(sortedAndLimits)
	{
		TEST_START;
		L lic;
		lic.setSchema(4);
		TEST_ASSERT(!lic.isNodeLocked());
		for (char c : { 'e', 'b', 'f', 'a', 'c' })
			TEST_ASSERT(lic.addSeat(hex64(c)));
		std::string order;
		for (const auto& s : lic.getSeats())
			order += s.hardwareId[0];
		TEST_ASSERT(order == "abcef");
		// duplicate replaces
		TEST_ASSERT(lic.addSeat(hex64('c'), appKey(), hex64('1')));
		TEST_ASSERT(lic.getSeats().size() == 5 && !lic.getSeats()[2].wrappedKey.empty());
		TEST_ASSERT(lic.addSeat(hex64('c')));
		TEST_ASSERT(lic.getSeats().size() == 5 && lic.getSeats()[2].wrappedKey.empty());
		// invalid input changes nothing
		TEST_ASSERT(!lic.addSeat(std::string(63, 'a')));
		TEST_ASSERT(!lic.addSeat(hex64('A')));
		TEST_ASSERT(!lic.addSeat(hex64('d'), appKey()));            // key without machine key
		TEST_ASSERT(!lic.addSeat(hex64('d'), std::string(), hex64('1')));
		TEST_ASSERT(!lic.addSeat(hex64('d'), "zz", hex64('1')));
		TEST_ASSERT(!lic.addSeat(hex64('d'), appKey(), "short"));
		TEST_ASSERT(lic.getSeats().size() == 5);
		// remove
		TEST_ASSERT(lic.removeSeat(hex64('f')) && !lic.removeSeat(hex64('f')) && lic.getSeats().size() == 4);
		// cap
		L big;
		big.setSchema(4);
		for (size_t i = 0; i < L::kMaxSeatEntries; ++i)
			TEST_ASSERT(big.addSeat(sha(std::to_string(i))));
		TEST_ASSERT(big.getSeats().size() == 1000 && L::kMaxSeatEntries == 1000);
		TEST_ASSERT(!big.addSeat(sha("one more")));
		TEST_ASSERT(big.addSeat(sha("5")));                          // replacing an existing one still works
		TEST_ASSERT(big.getSeats().size() == 1000);
		TEST_ASSERT(std::is_sorted(big.getSeats().begin(), big.getSeats().end(),
								   [](const L::SeatEntry& a, const L::SeatEntry& b) { return a.hardwareId < b.hardwareId; }));
	}

	TEST_FUNCTION(unwrapPerSeat)
	{
		TEST_START;
		std::string priv = L::generatePrivateKey();
		std::string pub = L::getPublicKeyFromPrivateKey(priv);
		// seat 'a' has no key, 'b' and 'd' have, 'c' has none
		L lic = makeLicense(priv, { { hex64('a'), "" }, { hex64('b'), hex64('1') }, { hex64('c'), "" }, { hex64('d'), hex64('2') } });
		L loaded;
		TEST_ASSERT(loaded.loadFromString(lic.saveToString()));
		TEST_ASSERT(loaded.unwrapAppKey(hex64('1')) == appKey());
		TEST_ASSERT(loaded.unwrapAppKey(hex64('2')) == appKey());
		TEST_ASSERT(loaded.unwrapAppKey(hex64('3')).empty());
		TEST_ASSERT(loaded.unwrapAppKey("1234").empty());
		const std::string s1 = loaded.deriveSecret(pub, hex64('1'), "ctx");
		TEST_ASSERT(!s1.empty() && s1 == loaded.deriveSecret(pub, hex64('2'), "ctx"));
		TEST_ASSERT(loaded.deriveSecret(pub, hex64('3'), "ctx").empty());
		TEST_ASSERT(loaded.deriveSecret(L::getPublicKeyFromPrivateKey(L::generatePrivateKey()), hex64('1'), "ctx").empty());
		// a license with no wrapped key at all: nothing to unwrap
		L plain = makeLicense(priv, { { hex64('a'), "" } });
		TEST_ASSERT(plain.unwrapAppKey(hex64('1')).empty());
	}

	TEST_FUNCTION(schemaRules)
	{
		TEST_START;
		std::string priv = L::generatePrivateKey();
		L lic;
		lic.setSchema(4);
		TEST_ASSERT(lic.getSchema() == 4);
		TEST_ASSERT(!lic.signLicense(priv));                         // no seats
		TEST_ASSERT(!lic.wrapAppKey(appKey(), hex64('1')));
		TEST_ASSERT(lic.getWrappedKey().empty());
		TEST_ASSERT(lic.addSeat(hex64('a')));
		TEST_ASSERT(lic.signLicense(priv));
		// hardware id and wrapped key of a schema 3 license are neither shown nor signed in schema 4
		L three;
		three.setHardwareId(hex64('a'));
		TEST_ASSERT(three.wrapAppKey(appKey(), hex64('1')));
		TEST_ASSERT(three.addSeat(hex64('a')) == false);              // schema 3: no seats
		three.setSchema(4);
		TEST_ASSERT(three.getHardwareId().empty() && three.getWrappedKey().empty());
		TEST_ASSERT(three.addSeat(hex64('b')));
		TEST_ASSERT(three.signLicense(priv));
		const QJsonObject p = payloadOf(three);
		TEST_ASSERT(!p.contains("hardwareId") && !p.contains("wrappedKey"));
		three.setSchema(3);
		TEST_ASSERT(three.getHardwareId() == hex64('a') && !three.getWrappedKey().empty());
		TEST_ASSERT(three.isNodeLocked());
		// TPM wrap refused (it needs a valid key, but the schema check comes first either way)
		L tpm;
		tpm.setSchema(4);
		tpm.addSeat(hex64('a'));
		TEST_ASSERT(!tpm.wrapAppKeyTpm(appKey(), "LM-key", "not a key", L::TpmPolicy::preferred));
		TEST_ASSERT(tpm.getTpmPolicy() == L::TpmPolicy::none);
		// other schema numbers are still ignored
		lic.setSchema(5);
		TEST_ASSERT(lic.getSchema() == 4);
		lic.setSchema(1);
		TEST_ASSERT(lic.getSchema() == 4);
	}

	TEST_FUNCTION(tamper)
	{
		TEST_START;
		std::string priv = L::generatePrivateKey();
		std::string pub = L::getPublicKeyFromPrivateKey(priv);
		L lic = makeLicense(priv, { { hex64('a'), hex64('1') }, { hex64('b'), hex64('2') }, { hex64('c'), "" } });
		const QJsonObject base = payloadOf(lic);
		const QJsonArray seats = base["seats"].toArray();
		TEST_ASSERT(seats.size() == 3);

		auto verdict = [&](const QJsonObject& p) {
			L l;
			if (!l.loadFromString(withPayload(lic, p)))
				return VR::malformed;
			return l.check(pub, hex64('a'));
		};
		TEST_ASSERT(verdict(base) == VR::valid);

		{   // add a PC
			QJsonObject p = base;
			QJsonArray s = seats;
			QJsonObject o;
			o["h"] = QString::fromStdString(hex64('d'));
			o["k"] = "";
			s.append(o);
			p["seats"] = s;
			TEST_ASSERT(verdict(p) == VR::invalidSignature);
		}
		{   // remove a PC
			QJsonObject p = base;
			QJsonArray s = seats;
			s.removeAt(2);
			p["seats"] = s;
			TEST_ASSERT(verdict(p) == VR::invalidSignature);
		}
		{   // change a hardware id (relabel a PC)
			QJsonObject p = base;
			QJsonArray s = seats;
			QJsonObject o = s[1].toObject();
			o["h"] = QString::fromStdString(std::string(63, 'b') + "c");   // still sorted, so only the signature catches it
			s[1] = o;
			p["seats"] = s;
			TEST_ASSERT(verdict(p) == VR::invalidSignature);
		}
		{   // swap the wrapped keys of two entries
			QJsonObject p = base;
			QJsonArray s = seats;
			QJsonObject o0 = s[0].toObject(), o1 = s[1].toObject();
			const QString k0 = o0["k"].toString(), k1 = o1["k"].toString();
			o0["k"] = k1;
			o1["k"] = k0;
			s[0] = o0;
			s[1] = o1;
			p["seats"] = s;
			TEST_ASSERT(verdict(p) == VR::invalidSignature);
		}
		{   // reorder: the list stops being strictly ascending, so it does not even load
			QJsonObject p = base;
			QJsonArray s;
			s.append(seats[1]);
			s.append(seats[0]);
			s.append(seats[2]);
			p["seats"] = s;
			L l;
			TEST_ASSERT(!l.loadFromString(withPayload(lic, p)));
			TEST_ASSERT(l.check(pub, hex64('a')) == VR::malformed);
		}
		{   // downgrade to schema 3 keeps the old signature: invalid (and no hardware id is bound)
			QJsonObject p = base;
			p["schema"] = 3;
			p["hardwareId"] = QString::fromStdString(hex64('a'));
			p["wrappedKey"] = "";
			p.remove("seats");
			TEST_ASSERT(verdict(p) == VR::invalidSignature);
		}
		{   // setter after load
			L l;
			TEST_ASSERT(l.loadFromString(lic.saveToString()));
			l.setName("Mallory");
			TEST_ASSERT(l.check(pub, hex64('a')) == VR::invalidSignature);
			TEST_ASSERT(l.loadFromString(lic.saveToString()));
			TEST_ASSERT(l.addSeat(hex64('d')));
			TEST_ASSERT(l.check(pub, hex64('d')) == VR::invalidSignature);
		}
	}

	TEST_FUNCTION(malformed)
	{
		TEST_START;
		std::string priv = L::generatePrivateKey();
		std::string pub = L::getPublicKeyFromPrivateKey(priv);
		const std::string a = hex64('a'), b = hex64('b'), k = validK();

		// sanity: the crafting helper produces a loadable license
		{
			L l;
			TEST_ASSERT(l.loadFromString(craft(priv, payloadWith("[" + seatJson(a, k) + "," + seatJson(b, "") + "]"))));
			TEST_ASSERT(l.getSchema() == 4 && l.check(pub, b) == VR::valid && l.check(pub, a) == VR::valid);
		}

		std::string many;
		for (int i = 0; i < 1001; ++i)
		{
			char buf[16];
			std::snprintf(buf, sizeof(buf), "%04x", i);
			many += (i ? "," : "") + seatJson(std::string(buf) + std::string(60, '0'), "");
		}
		const std::string kNonCanonical = k.substr(0, 40) + "\\n" + k.substr(40);
		const std::vector<std::string> bad = {
			payloadWith("[]"),                                                         // empty
			"{\"schema\":4,\"licenseId\":\"x\"}",                                      // no seats
			payloadWith("{}"),                                                         // not an array
			payloadWith("\"x\""),
			payloadWith("[" + many + "]"),                                             // 1001
			payloadWith("[" + seatJson(b, "") + "," + seatJson(a, "") + "]"),          // descending
			payloadWith("[" + seatJson(a, "") + "," + seatJson(a, "") + "]"),          // duplicate
			payloadWith("[" + seatJson(hex64('A'), "") + "]"),                         // uppercase
			payloadWith("[" + seatJson(std::string(63, 'a'), "") + "]"),               // short
			payloadWith("[" + seatJson(std::string(65, 'a'), "") + "]"),               // long
			payloadWith("[" + seatJson(std::string(64, 'g'), "") + "]"),               // not hex
			payloadWith("[" + seatJson(a, k.substr(4)) + "]"),                         // 57 bytes
			payloadWith("[" + seatJson(a, k + "AAAA") + "]"),                          // 63 bytes
			payloadWith("[" + seatJson(a, kNonCanonical) + "]"),                       // skipped character
			payloadWith("[" + seatJson(a, "!!!!") + "]"),
			payloadWith("[{\"h\":\"" + a + "\"}]"),                                    // k missing
			payloadWith("[{\"k\":\"\"}]"),                                             // h missing
			payloadWith("[{\"h\":\"" + a + "\",\"k\":\"\",\"x\":1}]"),                 // extra key
			payloadWith("[{\"h\":1,\"k\":\"\"}]"),
			payloadWith("[{\"h\":\"" + a + "\",\"k\":null}]"),
			payloadWith("[1]"),
			payloadWith("[" + seatJson(a, "") + "]", ",\"hardwareId\":\"\""),          // schema 3 fields must be absent
			payloadWith("[" + seatJson(a, "") + "]", ",\"hardwareId\":\"" + a + "\""),
			payloadWith("[" + seatJson(a, "") + "]", ",\"wrappedKey\":\"\""),
			payloadWith("[" + seatJson(a, "") + "]", ",\"tpmPolicy\":\"required\""),
			payloadWith("[" + seatJson(a, "") + "]", ",\"tpmKey\":\"x\""),
			payloadWith("[" + seatJson(a, "") + "]", ",\"tpmPub\":\"x\""),
			payloadWith("[" + seatJson(a, "") + "]", ",\"tpmWrapped\":\"x\""),
			payloadWith("[" + seatJson(a, "") + "]", ",\"tpmCommit\":\"x\""),
		};
		int i = 0;
		for (const std::string& p : bad)
		{
			TEST_MESSAGE("case " + std::to_string(i++));
			L l;
			TEST_ASSERT(!l.loadFromString(craft(priv, p)));
			TEST_ASSERT(l.getSchema() == 0 && l.getSeats().empty() && l.getLicenseId().empty());
			TEST_ASSERT(l.check(pub, a) == VR::malformed);
			TEST_ASSERT(!l.isNodeLocked());
		}
		// a failed load clears a previously loaded license
		L l;
		TEST_ASSERT(l.loadFromString(craft(priv, payloadWith("[" + seatJson(a, "") + "]"))));
		TEST_ASSERT(!l.loadFromString(craft(priv, bad[0])));
		TEST_ASSERT(l.getSeats().empty() && l.getSchema() == 0);
		// exactly 1000 loads
		std::string max;
		for (int j = 0; j < 1000; ++j)
		{
			char buf[16];
			std::snprintf(buf, sizeof(buf), "%04x", j);
			max += (j ? "," : "") + seatJson(std::string(buf) + std::string(60, '0'), "");
		}
		TEST_ASSERT(l.loadFromString(craft(priv, payloadWith("[" + max + "]"))));
		TEST_ASSERT(l.getSeats().size() == 1000);
		// unknown schema number
		L u;
		TEST_ASSERT(!u.loadFromString(craft(priv, "{\"schema\":5,\"seats\":[]}")));
		TEST_ASSERT(u.check(pub, a) == VR::malformed);
	}

	TEST_FUNCTION(neverALease)
	{
		TEST_START;
		std::string priv = L::generatePrivateKey();
		std::string pub = L::getPublicKeyFromPrivateKey(priv);
		L lic;
		lic.setSchema(4);
		lic.setLicenseId("lic-1");
		lic.setNonce("nonce-1");
		lic.setIssuedAt("2026-01-01T00:00:00");
		lic.setValidUntil("2999-12-31T00:00:00");
		TEST_ASSERT(lic.addSeat(hex64('c')));
		TEST_ASSERT(lic.signLicense(priv));

		using LS = LicenseManager::LicenseServer;
		for (const std::string& hw : { hex64('c'), std::string() })
		{
			LS::Config c;
			c.serverUrl = "http://127.0.0.1:9";
			c.licenseId = "lic-1";
			c.publicKey = pub;
			c.hardwareId = hw;
			c.timeoutMs = 2000;
			L out;
			TEST_ASSERT(LS::acceptLease(lic.saveToString(), c, "nonce-1", out) == LS::Result::badResponse);
			TEST_ASSERT(out.getSeats().empty() && out.getLicenseId().empty());
		}
		// the same fields as a schema 3 lease are accepted (the test setup is sound)
		L lease;
		lease.setLicenseId("lic-1");
		lease.setHardwareId(hex64('c'));
		lease.setNonce("nonce-1");
		lease.setIssuedAt("2026-01-01T00:00:00");
		lease.setValidUntil("2999-12-31T00:00:00");
		TEST_ASSERT(lease.signLicense(priv));
		LS::Config c;
		c.serverUrl = "http://127.0.0.1:9";
		c.licenseId = "lic-1";
		c.publicKey = pub;
		c.hardwareId = hex64('c');
		L out;
		TEST_ASSERT(LS::acceptLease(lease.saveToString(), c, "nonce-1", out) == LS::Result::ok);
	}

	TEST_FUNCTION(schema3Unchanged)
	{
		TEST_START;
		// a schema 3 license is byte-identical to before: no seats key, the payload keys in the old set
		std::string priv = L::generatePrivateKey();
		L lic;
		lic.setLicenseId("lic-3");
		lic.setHardwareId(hex64('a'));
		TEST_ASSERT(lic.signLicense(priv));
		const QJsonObject p = payloadOf(lic);
		TEST_ASSERT(p["schema"].toInt() == 3 && !p.contains("seats"));
		TEST_ASSERT(p.contains("hardwareId") && p.contains("wrappedKey"));
		TEST_ASSERT(p.keys().size() == 10);
		TEST_ASSERT(lic.getSeats().empty());
	}

	TEST_FUNCTION(thousandSeats)
	{
		TEST_START;
		std::string priv = L::generatePrivateKey();
		std::string pub = L::getPublicKeyFromPrivateKey(priv);
		const auto t0 = std::chrono::steady_clock::now();
		L lic;
		lic.setSchema(4);
		lic.setLicenseId("big");
		for (int i = 0; i < 1000; ++i)
			TEST_ASSERT(lic.addSeat(sha("pc" + std::to_string(i)), appKey(), sha("key" + std::to_string(i))));
		TEST_ASSERT(lic.signLicense(priv));
		const std::string text = lic.saveToString();
		L loaded;
		TEST_ASSERT(loaded.loadFromString(text));
		TEST_ASSERT(loaded == lic);
		for (int i : { 0, 499, 999 })
			TEST_ASSERT(loaded.check(pub, sha("pc" + std::to_string(i))) == VR::valid);
		TEST_ASSERT(loaded.check(pub, sha("pc1000")) == VR::wrongMachine);
		// the right PC is the last one tried at worst; an unrelated key tries all 1000 entries
		TEST_ASSERT(loaded.unwrapAppKey(sha("key999")) == appKey());
		TEST_ASSERT(loaded.unwrapAppKey(sha("nobody")).empty());
		const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
		TEST_MESSAGE("1000 seats: " + std::to_string(ms) + " ms, " + std::to_string(text.size()) + " bytes");
		TEST_ASSERT(ms < 5000);
		TEST_ASSERT(text.size() < 256 * 1024);
	}

	TEST_FUNCTION(fixture)
	{
		TEST_START;
		// committed file: loads and verifies with the committed public key (guards against format drift)
		L lic;
		TEST_ASSERT(lic.loadFromString(schema4Fixture_license));
		TEST_ASSERT(lic.getSchema() == 4);
		TEST_ASSERT(lic.getLicenseId() == "FIXTURE-SCHEMA4");
		TEST_ASSERT(lic.getSeats().size() == 3);
		TEST_ASSERT(lic.check(schema4Fixture_publicKey, hex64('1')) == VR::valid);
		TEST_ASSERT(lic.check(schema4Fixture_publicKey, hex64('5')) == VR::valid);
		TEST_ASSERT(lic.check(schema4Fixture_publicKey, hex64('a')) == VR::valid);
		TEST_ASSERT(lic.check(schema4Fixture_publicKey, hex64('b')) == VR::wrongMachine);
		TEST_ASSERT(lic.unwrapAppKey(hex64('e')) == appKey());     // seat '5'
		TEST_ASSERT(lic.unwrapAppKey(hex64('d')) == appKey());     // seat 'a'
		TEST_ASSERT(lic.unwrapAppKey(hex64('f')).empty());
		TEST_ASSERT(lic.getSeats()[0].wrappedKey.empty());          // seat '1' has no key
		// saving what was loaded gives the same payload bytes (no re-serialization)
		TEST_ASSERT(lic.saveToString().find("payload") != std::string::npos);
		L again;
		TEST_ASSERT(again.loadFromString(lic.saveToString()));
		TEST_ASSERT(again == lic && again.check(schema4Fixture_publicKey, hex64('5')) == VR::valid);
	}

	TEST_FUNCTION(requestOnline)
	{
		TEST_START;
		const std::uint32_t off = HW::Default, on = HW::CpuInfo | HW::MachineGuid;
		TEST_ASSERT(on != off);
		const std::string h = HW::generate(off, "salt-A"), k = HW::generateMachineKey(off, "salt-A");
		const std::string o = HW::generate(on, "salt-A");
		TEST_ASSERT(!h.empty() && !o.empty() && h != o);

		// without online components: no o / om, the old code bytes
		const std::string plain = HW::makeLicenseRequest(off, "salt-A");
		TEST_ASSERT(HW::makeLicenseRequest(off, "salt-A", 0) == plain);
		TEST_ASSERT(HW::makeLicenseRequest(off, "salt-A", off) == plain);
		HW::LicenseRequest r;
		TEST_ASSERT(HW::parseLicenseRequest(plain, r));
		TEST_ASSERT(r.hardwareId == h && r.machineKey == k && r.components == off);
		TEST_ASSERT(r.onlineHardwareId == h && r.onlineComponents == off);

		// with different online components
		const std::string code = HW::makeLicenseRequest(off, "salt-A", on);
		TEST_ASSERT(code != plain && code.rfind("LMREQ1:", 0) == 0);
		TEST_ASSERT(HW::parseLicenseRequest(code, r));
		TEST_ASSERT(r.hardwareId == h && r.machineKey == k && r.components == off);
		TEST_ASSERT(r.onlineHardwareId == o && r.onlineComponents == on);
		// the old overloads still parse it and see the offline identity
		std::string oh, ok;
		std::uint32_t comps = 0;
		Err err = Err::Malformed;
		TEST_ASSERT(HW::parseLicenseRequest(code, oh, ok, &err, &comps));
		TEST_ASSERT(oh == h && ok == k && comps == off && err == Err::None);
		TEST_ASSERT(code.size() < 512);

		// unavailable online components: no code
		TEST_ASSERT(HW::makeLicenseRequest(off, "salt-A", 0x80000000u).empty());
		TEST_ASSERT(HW::makeLicenseRequest(0, "x", on).empty());

		// hand made: o and om as numbers in range, om 0 and 2^32-1 accepted
		auto req = [&](const std::string& extra) {
			return withSum("LMREQ1:" + b64url("{\"h\":\"" + hex64('a') + "\",\"k\":\"" + hex64('b') + "\",\"m\":5" + extra + "}"));
		};
		TEST_ASSERT(HW::parseLicenseRequest(req(",\"o\":\"" + hex64('c') + "\",\"om\":9"), r));
		TEST_ASSERT(r.onlineHardwareId == hex64('c') && r.onlineComponents == 9);
		TEST_ASSERT(HW::parseLicenseRequest(req(",\"o\":\"" + hex64('c') + "\",\"om\":0"), r) && r.onlineComponents == 0);
		TEST_ASSERT(HW::parseLicenseRequest(req(",\"o\":\"" + hex64('c') + "\",\"om\":4294967295"), r) && r.onlineComponents == 4294967295u);
		TEST_ASSERT(HW::parseLicenseRequest(req(""), r) && r.onlineHardwareId == hex64('a') && r.onlineComponents == 5);
		// bare hardware id
		TEST_ASSERT(HW::parseLicenseRequest(hex64('a'), r, &err));
		TEST_ASSERT(r.hardwareId == hex64('a') && r.onlineHardwareId == hex64('a') && r.machineKey.empty() && err == Err::None);
		// an old library version without o / om still reads the new code
		TEST_ASSERT(HW::parseLicenseRequest(req(",\"o\":\"" + hex64('c') + "\",\"om\":9"), oh, ok) && oh == hex64('a'));
	}

	TEST_FUNCTION(requestOnlineRejects)
	{
		TEST_START;
		auto req = [&](const std::string& extra) {
			return withSum("LMREQ1:" + b64url("{\"h\":\"" + hex64('a') + "\",\"k\":\"" + hex64('b') + "\",\"m\":5" + extra + "}"));
		};
		const std::string o = ",\"o\":\"" + hex64('c') + "\"";
		const std::vector<std::string> bad = {
			o,                                                     // o without om
			",\"om\":9",                                           // om without o
			o + ",\"om\":-1",
			o + ",\"om\":4294967296",
			o + ",\"om\":1.5",
			o + ",\"om\":\"9\"",
			o + ",\"om\":null",
			",\"o\":null,\"om\":9",
			",\"o\":5,\"om\":9",
			",\"o\":\"" + hex64('C') + "\",\"om\":9",              // uppercase
			",\"o\":\"" + std::string(63, 'c') + "\",\"om\":9",
			",\"o\":\"" + std::string(65, 'c') + "\",\"om\":9",
			",\"o\":\"\",\"om\":9",
		};
		int i = 0;
		for (const std::string& extra : bad)
		{
			TEST_MESSAGE("case " + std::to_string(i++));
			HW::LicenseRequest r;
			r.hardwareId = "x";
			Err err = Err::None;
			TEST_ASSERT(!HW::parseLicenseRequest(req(extra), r, &err));
			TEST_ASSERT(err == Err::Malformed);
			TEST_ASSERT(r.hardwareId.empty() && r.machineKey.empty() && r.onlineHardwareId.empty() &&
						r.components == 0 && r.onlineComponents == 0);
			std::string h, k;
			TEST_ASSERT(!HW::parseLicenseRequest(req(extra), h, k) && h.empty() && k.empty());
		}
		// a typo in the code is still a checksum error
		std::string good = req(o + ",\"om\":9");
		good[12] = good[12] == 'A' ? 'B' : 'A';
		HW::LicenseRequest r;
		Err err = Err::None;
		TEST_ASSERT(!HW::parseLicenseRequest(good, r, &err) && err == Err::Checksum);
	}

	// Pads a request with an extra field until the code before the check suffix has the wanted size.
	static std::string codeOfSize(const std::string& prefix, const std::string& head, const std::string& tail, size_t size)
	{
		for (size_t n = 0; n < 2000; ++n)
		{
			const std::string code = prefix + b64url(head + std::string(n, 'p') + tail);
			if (code.size() == size)
				return code;
		}
		return std::string();
	}

	TEST_FUNCTION(requestLengths)
	{
		TEST_START;
		const std::string oFields = ",\"o\":\"" + hex64('c') + "\",\"om\":9";
		HW::LicenseRequest r;
		{   // LMREQ1, o / om present: 511 (+ '=' = 512) accepted, 513 rejected
			const std::string head = "{\"h\":\"" + hex64('a') + "\",\"k\":\"" + hex64('b') + "\",\"m\":5" + oFields + ",\"p\":\"";
			std::string at512 = codeOfSize("LMREQ1:", head, "\"}", 511) + "=";
			const std::string at513 = codeOfSize("LMREQ1:", head, "\"}", 513);
			TEST_ASSERT(at512.size() == 512 && !at513.empty());
			TEST_ASSERT(HW::parseLicenseRequest(withSum(at512), r) && r.onlineComponents == 9);
			TEST_ASSERT(!HW::parseLicenseRequest(withSum(at513), r));
			// the code of makeLicenseRequest with both id sets is far below
			TEST_ASSERT(HW::makeLicenseRequest(HW::Default, "salt-A", HW::CpuInfo | HW::MachineGuid).size() < 512 + 9);
		}
		{   // LMREQ2 with a real RSA-2048 key: 1023 (+ '=' = 1024) accepted, 1025 rejected
			EVP_PKEY* key = EVP_RSA_gen(2048);
			TEST_ASSERT(key != nullptr);
			unsigned char* buf = nullptr;
			const int n = i2d_PUBKEY(key, &buf);
			const std::string der = n > 0 ? std::string((const char*)buf, (size_t)n) : std::string();
			OPENSSL_free(buf);
			EVP_PKEY_free(key);
			TEST_ASSERT(!der.empty());
			const std::string head = "{\"h\":\"" + hex64('a') + "\",\"k\":\"" + hex64('b') + "\",\"n\":\"LM-abc\",\"t\":\"" + b64url(der) +
									 "\",\"m\":5" + oFields + ",\"p\":\"";
			const std::string c1023 = codeOfSize("LMREQ2:", head, "\"}", 1023);
			const std::string c1025 = codeOfSize("LMREQ2:", head, "\"}", 1025);
			TEST_ASSERT(!c1023.empty() && !c1025.empty());
			TEST_ASSERT(HW::parseLicenseRequest(withSum(c1023 + "="), r));
			TEST_ASSERT(r.tpmKeyName == "LM-abc" && r.tpmPublicKeyDer == der && r.onlineHardwareId == hex64('c') && r.onlineComponents == 9);
			TEST_ASSERT(!HW::parseLicenseRequest(withSum(c1025), r));
			// without the padding field the code with o / om fits with room to spare
			const std::string plain = "LMREQ2:" + b64url("{\"h\":\"" + hex64('a') + "\",\"k\":\"" + hex64('b') + "\",\"n\":\"LM-abc\",\"t\":\"" +
													   b64url(der) + "\",\"m\":5" + oFields + "}");
			TEST_ASSERT(plain.size() < 1024);
			TEST_ASSERT(HW::parseLicenseRequest(withSum(plain), r) && r.tpmKeyName == "LM-abc");
		}
	}
};

TEST_INSTANTIATE(TST_Schema4);

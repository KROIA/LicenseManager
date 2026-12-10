#pragma once
#include "UnitTest.h"
#include "LicenseManager.h"
#include <QByteArray>
#include <QFile>
#include <QCryptographicHash>
#include <string>
#include <chrono>
#include <thread>
#include <algorithm>
#include <map>
#include <functional>
#include <memory>
#include <QJsonDocument>
#include <QJsonObject>
#include <openssl/evp.h>
#include <openssl/bn.h>
#include <openssl/rsa.h>
#include <openssl/x509.h>
#include <openssl/crypto.h>

/*
    Tests for the opt-in TPM clock check (Tpm::readClock, AntiTamper::tpmClockFloor,
    ClockState::useTpmClock). The pure math runs everywhere; the live parts need a TPM 2.0
    and report "skipped" without one. Only a temp file store is used (no registry).
*/

class TST_Tpm : public UnitTest::Test
{
    TEST_CLASS(TST_Tpm)
public:
    TST_Tpm()
        : Test("TST_Tpm")
    {
        ADD_TEST(TST_Tpm::floorMath);
        ADD_TEST(TST_Tpm::liveClock);
        ADD_TEST(TST_Tpm::recordFormats);
        ADD_TEST(TST_Tpm::lmc2Replay);
        ADD_TEST(TST_Tpm::noDriftAndFailClosed);
        ADD_TEST(TST_Tpm::identity);
        ADD_TEST(TST_Tpm::requestParsing);
        ADD_TEST(TST_Tpm::requestChecksum);
        ADD_TEST(TST_Tpm::payloadUnchangedWithoutTpm);
        ADD_TEST(TST_Tpm::wrapRoundTrip);
        ADD_TEST(TST_Tpm::malformedTpmFields);
        ADD_TEST(TST_Tpm::missingKeyChecks);
        ADD_TEST(TST_Tpm::liveBinding);
    }

private:
    using AT = LicenseManager::AntiTamper;
    using CR = LicenseManager::AntiTamper::ClockResult;

    static constexpr const char* kFile = "TST_Tpm_state.bin";

    static AT::ClockState state(bool tpm)
    {
        AT::ClockState s;
        s.filePath = kFile;
        s.key = "tpm-test-key";
        s.useTpmClock = tpm;
        return s;
    }

    static QByteArray readState()
    {
        QFile f(kFile);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    }

    using L = LicenseManager::License;
    using HW = LicenseManager::HardwareId;
    using TP = LicenseManager::Tpm;
    using VR = LicenseManager::License::VerificationResult;
    using Pol = LicenseManager::License::TpmPolicy;

    static std::string hex64(char c) { return std::string(64, c); }

    static std::string b64url(const std::string& s)
    {
        QByteArray b = QByteArray::fromRawData(s.data(), (int)s.size())
                           .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
        return std::string(b.constData(), (size_t)b.size());
    }

    static std::string withSum(const std::string& code)
    {
        const std::string m = "LMREQCHK1\x1e" + code;
        const QByteArray d = QCryptographicHash::hash(QByteArray(m.data(), (int)m.size()), QCryptographicHash::Sha256).toHex();
        return code + "." + std::string(d.constData(), 8);
    }

    static std::string req2NoSum(const std::string& name, const std::string& der, const std::string& h = std::string(64, 'a'))
    {
        return "LMREQ2:" + b64url("{\"h\":\"" + h + "\",\"k\":\"" + hex64('b') + "\",\"n\":\"" + name +
                                 "\",\"t\":\"" + b64url(der) + "\",\"m\":5}");
    }

    static std::string req2(const std::string& name, const std::string& der, const std::string& h = std::string(64, 'a'))
    {
        return withSum(req2NoSum(name, der, h));
    }

    struct Key
    {
        EVP_PKEY* k = nullptr;
        ~Key() { EVP_PKEY_free(k); }
        std::string der() const
        {
            unsigned char* b = nullptr;
            int n = i2d_PUBKEY(k, &b);
            std::string r(n > 0 ? std::string((char*)b, (size_t)n) : std::string());
            OPENSSL_free(b);
            return r;
        }
    };

    static void genRsa(Key& key, unsigned bits, unsigned long e = 65537)
    {
        EVP_PKEY_CTX* c = EVP_PKEY_CTX_new_id(EVP_PKEY_RSA, nullptr);
        BIGNUM* be = BN_new();
        BN_set_word(be, e);
        EVP_PKEY_keygen_init(c);
        EVP_PKEY_CTX_set_rsa_keygen_bits(c, (int)bits);
        EVP_PKEY_CTX_set1_rsa_keygen_pubexp(c, be);
        EVP_PKEY_keygen(c, &key.k);
        BN_free(be);
        EVP_PKEY_CTX_free(c);
    }

    // The signed payload of a saved license as JSON.
    static QJsonObject payloadOf(const L& lic)
    {
        QJsonObject f = QJsonDocument::fromJson(QByteArray::fromStdString(lic.saveToString())).object();
        return QJsonDocument::fromJson(QByteArray::fromBase64(f["payload"].toString().toUtf8())).object();
    }

    // A license file whose payload is exactly `payload`, signed with priv.
    static bool loadSigned(L& lic, const QJsonObject& payload, const std::string& priv)
    {
        const std::string bytes = QJsonDocument(payload).toJson(QJsonDocument::Compact).toStdString();
        QJsonObject f;
        f["signature"] = QString::fromStdString(L::signMessage(priv, bytes));
        f["payload"] = QString::fromLatin1(QByteArray::fromRawData(bytes.data(), (int)bytes.size()).toBase64());
        return lic.loadFromString(QJsonDocument(f).toJson().toStdString());
    }

    // Issues a license for (name, key) and signs it.
    static bool issue(L& lic, const std::string& priv, const std::string& appKey, const std::string& name,
                      const std::string& der, Pol pol, const std::string& hw, const std::string& machineKey = std::string())
    {
        lic.setName("Tpm Customer");
        lic.setLicenseId("lic-tpm");
        lic.setNonce("n");
        lic.setHardwareId(hw);
        if (!machineKey.empty() && !lic.wrapAppKey(appKey, machineKey))
            return false;
        return lic.wrapAppKeyTpm(appKey, name, der, pol) && lic.signLicense(priv);
    }

    // Name makeLicenseRequestTpm gives the key of a salt: "LM-" + first 32 hex of SHA-256("LMTPMKEY1\x1e" + salt).
    static std::string keyNameForSalt(const std::string& salt)
    {
        const std::string in = "LMTPMKEY1\x1e" + salt;
        unsigned char d[EVP_MAX_MD_SIZE];
        unsigned int len = 0;
        EVP_Digest(in.data(), in.size(), d, &len, EVP_sha256(), nullptr);
        return "LM-" + QByteArray((const char*)d, (int)len).toHex().left(32).toStdString();
    }

    // Deletes the key on scope exit, also on failure paths.
    struct KeyGuard
    {
        std::string name;
        ~KeyGuard() { if (!name.empty()) TP::deleteKey(name); }
    };

    TEST_FUNCTION(requestChecksum)
    {
        TEST_START;
        using HW = LicenseManager::HardwareId;
        using Err = HW::RequestError;
        Key good;
        genRsa(good, 2048);
        const std::string der = good.der();
        const std::string v1 = HW::makeLicenseRequest(HW::Default, "salt-chk");
        TEST_ASSERT_M(!v1.empty() && v1[v1.size() - 9] == '.', "LMREQ1 code has a suffix");
        const std::string codes[] = { v1, req2("LM-x", der) };
        const std::string origH = HW::generate(HW::Default, "salt-chk");
        for (const std::string& code : codes)
        {
            std::string h, k;
            Err err;
            std::uint32_t m = 99;
            TEST_ASSERT_M(HW::parseLicenseRequest(code, h, k, &err, &m) && err == Err::None, "round trip");
            TEST_ASSERT_M(m == (code == v1 ? (std::uint32_t)HW::Default : 5u), "mask round trip");
            TEST_ASSERT_M(HW::parseLicenseRequest("  \r\n" + code + "\r\n\t ", h, k), "surrounding whitespace");
            std::string up = code;   // suffix is case-insensitive
            for (size_t i = code.size() - 8; i < code.size(); ++i) up[i] = (char)toupper(up[i]);
            TEST_ASSERT_M(HW::parseLicenseRequest(up, h, k), "upper case suffix");
            // every single substitution is rejected, never accepted
            int checksumRejects = 0;
            for (size_t i = 0; i < code.size(); ++i)
            {
                std::string bad = code;
                bad[i] = (char)tolower(bad[i]) == 'a' ? 'b' : 'a';
                std::string h2, k2;
                Err e2;
                const bool ok = HW::parseLicenseRequest(bad, h2, k2, &e2);
                TEST_ASSERT_M(!ok, "substitution at " + std::to_string(i));
                TEST_ASSERT_M(h2.empty() && k2.empty(), "outputs cleared");
                if (e2 == Err::Checksum) ++checksumRejects;
            }
            TEST_ASSERT_M(checksumRejects > (int)code.size() / 2, "most are reported as checksum errors");
        }
        // LMREQ1 without suffix accepted, LMREQ2 without suffix rejected
        std::string h, k, n, t;
        Err err;
        TEST_ASSERT_M(HW::parseLicenseRequest(v1.substr(0, v1.size() - 9), h, k, &err) && h == origH, "LMREQ1 without suffix");
        TEST_ASSERT_M(!HW::parseLicenseRequest(req2NoSum("LM-x", der), h, k, n, t, &err) && err == Err::Malformed, "LMREQ2 without suffix");
        TEST_ASSERT_M(!HW::parseLicenseRequest(v1 + "0", h, k, &err) && err == Err::Checksum, "wrong suffix length");
        TEST_ASSERT_M(!HW::parseLicenseRequest("LMREQ1:" + b64url("{\"h\":1}"), h, k, &err) && err == Err::Malformed, "malformed is not checksum");
        std::uint32_t m = 7;
        TEST_ASSERT_M(HW::parseLicenseRequest("LMREQ1:" + b64url("{\"h\":\"" + hex64('a') + "\",\"k\":\"" + hex64('b') + "\"}"), h, k, &err, &m) && m == 0, "absent mask is 0");
    }

    TEST_FUNCTION(requestParsing)
    {
        TEST_START;
        Key good, k1024, k4096, e3, ec;
        genRsa(good, 2048);
        genRsa(k1024, 1024);
        genRsa(k4096, 4096);
        genRsa(e3, 2048, 3);
        {
            EVP_PKEY_CTX* c = EVP_PKEY_CTX_new_id(EVP_PKEY_EC, nullptr);
            EVP_PKEY_keygen_init(c);
            EVP_PKEY_CTX_set_ec_paramgen_curve_nid(c, NID_X9_62_prime256v1);
            EVP_PKEY_keygen(c, &ec.k);
            EVP_PKEY_CTX_free(c);
        }
        std::string h, k, n, t;
        const std::string der = good.der();
        TEST_ASSERT_M(HW::parseLicenseRequest(req2("LM-abc_DEF-1", der), h, k, n, t), "valid LMREQ2");
        TEST_ASSERT_M(h == hex64('a') && k == hex64('b') && n == "LM-abc_DEF-1" && t == der, "outputs");
        TEST_ASSERT_M(HW::parseLicenseRequest(req2("LM-abc_DEF-1", der), h, k), "3-arg overload accepts LMREQ2");
        TEST_ASSERT_M(HW::parseLicenseRequest("LMREQ1:" + b64url("{\"h\":\"" + hex64('a') + "\",\"k\":\"" + hex64('b') + "\"}"), h, k, n, t) &&
                      n.empty() && t.empty(), "LMREQ1 still parses");
        TEST_ASSERT_M(HW::parseLicenseRequest("  " + req2("N", der) + "\n", h, k), "whitespace ignored");

        TEST_ASSERT_M(!HW::parseLicenseRequest(req2("N", k1024.der()), h, k, n, t) && h.empty() && n.empty() && t.empty(), "1024 bit");
        TEST_ASSERT_M(!HW::parseLicenseRequest(req2("N", k4096.der()), h, k, n, t), "4096 bit");
        TEST_ASSERT_M(!HW::parseLicenseRequest(req2("N", e3.der()), h, k, n, t), "e = 3");
        TEST_ASSERT_M(!HW::parseLicenseRequest(req2("N", ec.der()), h, k, n, t), "EC key");
        TEST_ASSERT_M(!HW::parseLicenseRequest(req2("N", der + std::string(1, '\0')), h, k, n, t), "trailing byte");
        TEST_ASSERT_M(!HW::parseLicenseRequest(req2("N", der.substr(0, der.size() - 1)), h, k, n, t), "truncated key");
        TEST_ASSERT_M(!HW::parseLicenseRequest(req2("bad name", der), h, k, n, t), "space in name");
        TEST_ASSERT_M(!HW::parseLicenseRequest(req2("", der), h, k, n, t), "empty name");
        TEST_ASSERT_M(!HW::parseLicenseRequest(req2(std::string(65, 'x'), der), h, k, n, t), "65 char name");
        TEST_ASSERT_M(HW::parseLicenseRequest(req2(std::string(64, 'x'), der), h, k, n, t), "64 char name");
        TEST_ASSERT_M(!HW::parseLicenseRequest(req2("N", der, std::string(64, 'A')), h, k, n, t), "upper case hex");
        TEST_ASSERT_M(!HW::parseLicenseRequest(req2("N", der) + std::string(1025, 'A'), h, k, n, t), "> 1024 chars");
        TEST_ASSERT_M(!HW::parseLicenseRequest("LMREQ2:" + b64url("{\"h\":\"" + hex64('a') + "\",\"k\":\"" + hex64('b') + "\"}"), h, k, n, t), "LMREQ2 without key");
        TEST_ASSERT_M(!HW::parseLicenseRequest("LMREQ3:" + b64url("{}"), h, k, n, t), "unknown version");
        TEST_ASSERT_M(!HW::parseLicenseRequest("LMREQ1:" + std::string(600, 'A'), h, k, n, t), "LMREQ1 stays at 512 chars");
        TEST_ASSERT_M(TP::isValidPublicKey(der) && !TP::isValidPublicKey(std::string()), "isValidPublicKey");
    }

    TEST_FUNCTION(payloadUnchangedWithoutTpm)
    {
        TEST_START;
        L lic;
        lic.setName("N");
        lic.setLicenseId("ID1");
        lic.setNonce("n");
        lic.setIssuedAt("2026-01-01 00:00:00");
        lic.setLicenseData({ { "a", "b" } });
        const char* expected = "{\"hardwareId\":\"\",\"issuedAt\":\"2026-01-01 00:00:00\",\"licenseData\":{\"a\":\"b\"},"
                               "\"licenseId\":\"ID1\",\"name\":\"N\",\"nonce\":\"n\",\"schema\":3,\"validFrom\":\"\","
                               "\"validUntil\":\"\",\"wrappedKey\":\"\"}";
        QJsonObject f = QJsonDocument::fromJson(QByteArray::fromStdString(lic.saveToString())).object();
        TEST_ASSERT_M(QByteArray::fromBase64(f["payload"].toString().toUtf8()) == expected, "non-TPM payload is byte-identical to the pre-TPM format");
        TEST_ASSERT_M(lic.getTpmPolicy() == Pol::none, "default policy none");
    }

    TEST_FUNCTION(wrapRoundTrip)
    {
        TEST_START;
        const std::string priv = L::generatePrivateKey(), pub = L::getPublicKeyFromPrivateKey(priv);
        Key key;
        genRsa(key, 2048);
        const std::string der = key.der(), appKey = L::generateAppKey();
        L lic;
        TEST_ASSERT_M(issue(lic, priv, appKey, "LMTest-offline", der, Pol::preferred, "hw1"), "issue preferred");
        QJsonObject p = payloadOf(lic);
        TEST_ASSERT_M(p["tpmPolicy"].toString() == "preferred" && p["tpmKey"].toString() == "LMTest-offline", "fields in payload");
        TEST_ASSERT_M(p["tpmPub"].toString().size() == 64 && p["tpmCommit"].toString().size() == 64, "pub / commit");

        // decrypt with the private half: OAEP-SHA256, plaintext = the app key bytes, commit matches
        const QByteArray ct = QByteArray::fromBase64(p["tpmWrapped"].toString().toUtf8());
        TEST_ASSERT_M(ct.size() == 256, "256 byte ciphertext");
        EVP_PKEY_CTX* c = EVP_PKEY_CTX_new(key.k, nullptr);
        unsigned char out[256];
        size_t outLen = sizeof(out);
        TEST_ASSERT(EVP_PKEY_decrypt_init(c) == 1 && EVP_PKEY_CTX_set_rsa_padding(c, RSA_PKCS1_OAEP_PADDING) == 1 &&
                    EVP_PKEY_CTX_set_rsa_oaep_md(c, EVP_sha256()) == 1 && EVP_PKEY_CTX_set_rsa_mgf1_md(c, EVP_sha256()) == 1);
        TEST_ASSERT_M(EVP_PKEY_decrypt(c, out, &outLen, (const unsigned char*)ct.constData(), (size_t)ct.size()) == 1, "OAEP-SHA256 decrypts");
        EVP_PKEY_CTX_free(c);
        TEST_ASSERT_M(outLen == 32 + 16, "plaintext = app key + 16 byte random r");
        TEST_ASSERT_M(QByteArray((const char*)out, 32).toHex().toStdString() == appKey, "plaintext starts with the app key");
        {
            const QByteArray pre = QByteArray("LMTPM2\x1e", 7) + QByteArray((const char*)out + 32, 16) + QByteArray((const char*)out, 32);
            TEST_ASSERT_M(QCryptographicHash::hash(pre, QCryptographicHash::Sha256).toHex() == p["tpmCommit"].toString().toUtf8(), "commit = sha256(LMTPM2 | r | appKey)");
            L again;
            TEST_ASSERT(issue(again, priv, appKey, "LMTest-offline", der, Pol::preferred, "hw1"));
            TEST_ASSERT_M(payloadOf(again)["tpmWrapped"] != p["tpmWrapped"] && payloadOf(again)["tpmCommit"] != p["tpmCommit"], "r is random per license");
        }

        // survives save / load
        L loaded;
        TEST_ASSERT(loaded.loadFromString(lic.saveToString()));
        TEST_ASSERT_M(loaded == lic && loaded.getTpmPolicy() == Pol::preferred && loaded.getTpmKeyName() == "LMTest-offline" &&
                      loaded.getTpmPublicKeyFingerprint() == p["tpmPub"].toString().toStdString(), "round trip + copy + ==");
        L copy(loaded);
        TEST_ASSERT_M(copy == loaded, "copy");
        copy.setHardwareId("other");
        TEST_ASSERT_M(copy != loaded, "differs after edit");
        L lic2;
        lic2 = loaded;
        TEST_ASSERT_M(lic2 == loaded && lic2.getTpmPolicy() == Pol::preferred, "assignment");
        loaded.loadFromString("{}");
        TEST_ASSERT_M(loaded.getTpmPolicy() == Pol::none && loaded.getTpmKeyName().empty(), "clear on load");

        // required: no machine-wrapped key, wrapAppKey refused
        L req;
        TEST_ASSERT_M(!req.wrapAppKeyTpm(appKey, "LMTest-offline", der, Pol::required), "TPM binding refused without a hardware id");
        req.setHardwareId("hw1");
        TEST_ASSERT(req.wrapAppKey(appKey, hex64('c')));
        TEST_ASSERT_M(!req.getWrappedKey().empty(), "machine key set");
        TEST_ASSERT_M(req.wrapAppKeyTpm(appKey, "LMTest-offline", der, Pol::required) && req.getWrappedKey().empty(), "required clears wrappedKey");
        TEST_ASSERT_M(!req.wrapAppKey(appKey, hex64('c')) && req.getWrappedKey().empty(), "wrapAppKey refused when required");
        // invalid inputs change nothing
        TEST_ASSERT_M(!req.wrapAppKeyTpm(appKey, "bad name", der, Pol::required), "bad name");
        TEST_ASSERT_M(!req.wrapAppKeyTpm(appKey, "N", der + "x", Pol::required), "bad key");
        TEST_ASSERT_M(!req.wrapAppKeyTpm(appKey, "N", der, Pol::none), "policy none");
        TEST_ASSERT_M(!req.wrapAppKeyTpm("zz", "N", der, Pol::required), "bad app key");
        TEST_ASSERT_M(req.getTpmPolicy() == Pol::required, "unchanged after failures");
        req.setHardwareId("");
        TEST_ASSERT_M(!req.signLicense(priv), "signing a TPM license without a hardware id is refused");
    }

    TEST_FUNCTION(malformedTpmFields)
    {
        TEST_START;
        const std::string priv = L::generatePrivateKey(), pub = L::getPublicKeyFromPrivateKey(priv);
        Key key;
        genRsa(key, 2048);
        L base;
        TEST_ASSERT(issue(base, priv, L::generateAppKey(), "LMTest-nokey-malformed", key.der(), Pol::preferred, "hwX", hex64('c')));
        const QJsonObject good = payloadOf(base);
        L ok;
        TEST_ASSERT_M(loadSigned(ok, good, priv) && ok.check(pub, "hwX") == VR::valid, "unmodified payload is valid (preferred, hardware id matches)");
        TEST_ASSERT_M(!ok.deriveSecret(pub, hex64('c'), "ctx").empty(), "unmodified payload: secret via the machine-wrapped key");

        auto expectMalformed = [&](const char* what, std::function<void(QJsonObject&)> edit) {
            QJsonObject p = good;
            edit(p);
            L l;
            TEST_ASSERT_M(loadSigned(l, p, priv), what);
            TEST_ASSERT_M(l.check(pub, "") == VR::malformed, what);
            TEST_ASSERT_M(l.deriveSecret(pub, hex64('c'), "ctx").empty(), what);
        };
        expectMalformed("TPM fields without hardware id", [](QJsonObject& p) { p["hardwareId"] = ""; });
        expectMalformed("unknown policy", [](QJsonObject& p) { p["tpmPolicy"] = "sometimes"; });
        expectMalformed("policy none string", [](QJsonObject& p) { p["tpmPolicy"] = "none"; });
        expectMalformed("policy not a string", [](QJsonObject& p) { p["tpmPolicy"] = 1; });
        expectMalformed("missing tpmWrapped", [](QJsonObject& p) { p.remove("tpmWrapped"); });
        expectMalformed("missing tpmCommit", [](QJsonObject& p) { p.remove("tpmCommit"); });
        expectMalformed("missing tpmKey", [](QJsonObject& p) { p.remove("tpmKey"); });
        expectMalformed("missing tpmPub", [](QJsonObject& p) { p.remove("tpmPub"); });
        expectMalformed("missing tpmPolicy", [](QJsonObject& p) { p.remove("tpmPolicy"); });
        expectMalformed("bad key name", [](QJsonObject& p) { p["tpmKey"] = "a b"; });
        expectMalformed("short wrapped", [](QJsonObject& p) { p["tpmWrapped"] = "AAAA"; });
        expectMalformed("wrapped not base64", [](QJsonObject& p) { p["tpmWrapped"] = std::string(344, '!').c_str(); });
        expectMalformed("bad commit", [](QJsonObject& p) { p["tpmCommit"] = "ABC"; });
        expectMalformed("bad pub", [](QJsonObject& p) { p["tpmPub"] = std::string(64, 'G').c_str(); });
        expectMalformed("required with machine key", [&](QJsonObject& p) { p["tpmPolicy"] = "required"; p["wrappedKey"] = "AAAA"; });
    }

    TEST_FUNCTION(missingKeyChecks)
    {
        TEST_START;
        const std::string priv = L::generatePrivateKey(), pub = L::getPublicKeyFromPrivateKey(priv);
        Key key;
        genRsa(key, 2048);
        const std::string der = key.der(), appKey = L::generateAppKey();
        const std::string name = "LMTest-nokey-" + L::generateAppKey().substr(0, 12);   // never created

        L req, pref;
        TEST_ASSERT(issue(req, priv, appKey, name, der, Pol::required, "hw1"));
        TEST_ASSERT(issue(pref, priv, appKey, name, der, Pol::preferred, "hw1"));
        TEST_ASSERT_M(req.check(pub, "hw1") == VR::tpmRequired, "required, key missing -> tpmRequired");
        TEST_ASSERT_M(req.check(pub, "") == VR::tpmRequired, "required: TPM failure comes first");
        TEST_ASSERT_M(L::toString(VR::tpmRequired) == "TPM key required", "toString");
        TEST_ASSERT_M(req.deriveSecret(pub, hex64('c'), "ctx").empty(), "required: no secret without the TPM");
        TEST_ASSERT_M(pref.check(pub, "hw1") == VR::valid, "preferred falls back to the hardware id");
        TEST_ASSERT_M(pref.check(pub, "hw2") == VR::wrongMachine, "preferred, wrong machine");
        TEST_ASSERT_M(pref.check(pub, "") == VR::wrongMachine, "preferred, no id");

        // signature still comes first; signed TPM fields cannot be edited
        L tampered;
        TEST_ASSERT(tampered.loadFromString(req.saveToString()));
        TEST_ASSERT_M(tampered.check(L::getPublicKeyFromPrivateKey(L::generatePrivateKey()), "hw1") == VR::invalidSignature, "other signer");
        std::string pt;
        TEST_ASSERT_M(!TP::decrypt(name, std::string(256, 'x'), pt) && pt.empty(), "decrypt of a missing key fails, creates nothing");
        TEST_ASSERT_M(!TP::decrypt("bad name", std::string(256, 'x'), pt), "decrypt rejects bad names");
        TEST_ASSERT_M(TP::ensureKey("bad name").empty(), "ensureKey rejects bad names");
    }

    TEST_FUNCTION(liveBinding)
    {
        TEST_START;
        if (!TP::isAvailable())
        {
            TEST_MESSAGE("skipped: no TPM 2.0 available");
            return;
        }
        const std::string rnd = L::generateAppKey().substr(0, 16);
        KeyGuard g1;
        g1.name = "LMTest-" + rnd;
        const std::string der = TP::ensureKey(g1.name);
        if (der.empty())
        {
            TEST_MESSAGE("skipped: TPM present but key creation failed (policy / privileges)");
            return;
        }
        TEST_ASSERT_M(TP::isValidPublicKey(der), "TPM key is RSA-2048");
        TEST_ASSERT_M(TP::ensureKey(g1.name) == der, "second ensureKey opens the same key");

        const std::string priv = L::generatePrivateKey(), pub = L::getPublicKeyFromPrivateKey(priv);
        const std::string appKey = L::generateAppKey(), mk = hex64('c');
        std::string h, k, n, t;
        TEST_ASSERT_M(HW::parseLicenseRequest(req2(g1.name, der, hex64('d')), h, k, n, t), "request with the live key");

        L pref, req, machine;
        TEST_ASSERT(issue(pref, priv, appKey, n, t, Pol::preferred, "hw-live", mk));
        TEST_ASSERT(issue(req, priv, appKey, n, t, Pol::required, "hw-live"));
        TEST_ASSERT(machine.wrapAppKey(appKey, mk));
        TEST_ASSERT(machine.signLicense(priv));
        TEST_ASSERT_M(pref.check(pub, "hw-live") == VR::valid && pref.check(pub, "hw-other") == VR::wrongMachine, "preferred: the hardware id is always compared");
        TEST_ASSERT_M(req.check(pub, "hw-live") == VR::valid, "required: valid");
        TEST_ASSERT_M(req.check(pub, "hw-other") == VR::wrongMachine && req.check(pub, "") == VR::wrongMachine, "required: TPM ok does not replace the hardware id");
        const std::string viaMachine = machine.deriveSecret(pub, mk, "ctx");
        TEST_ASSERT_M(!viaMachine.empty() && req.deriveSecret(pub, "", "ctx") == viaMachine, "required deriveSecret equals the machine path");
        TEST_ASSERT_M(pref.deriveSecret(pub, mk, "ctx") == viaMachine, "preferred deriveSecret equals the machine path");

        // commitment mismatch (signed path): TPM decrypts, but the result does not match tpmCommit
        {
            L badReq, badPref;
            QJsonObject pr = payloadOf(req), pp = payloadOf(pref);
            pr["tpmCommit"] = QString::fromStdString(hex64('e'));
            pp["tpmCommit"] = QString::fromStdString(hex64('e'));
            TEST_ASSERT(loadSigned(badReq, pr, priv) && loadSigned(badPref, pp, priv));
            TEST_ASSERT_M(badReq.check(pub, "hw-live") == VR::tpmRequired, "required: commitment mismatch -> tpmRequired");
            TEST_ASSERT_M(badPref.check(pub, "hw-other") == VR::wrongMachine && badPref.check(pub, "hw-live") == VR::valid, "preferred: commitment mismatch, hardware id decides");
            TEST_ASSERT_M(badReq.deriveSecret(pub, "", "ctx").empty(), "required: no secret on commitment mismatch");
            TEST_ASSERT_M(badPref.deriveSecret(pub, mk, "ctx") == viaMachine, "preferred: falls back to the machine-wrapped key");
        }

        // a swapped ciphertext of another key does not decrypt
        std::string pt;
        TEST_ASSERT_M(!TP::decrypt(g1.name, std::string(256, 'x'), pt) && pt.empty(), "garbage ciphertext fails");

        // LMREQ2 via makeLicenseRequestTpm (own salt -> own key, deleted below)
        KeyGuard g2;
        const std::string salt2 = "LMTest-salt-" + rnd;
        g2.name = keyNameForSalt(salt2);   // set before the call: the key is deleted even if the call fails half way
        const std::string code = HW::makeLicenseRequestTpm(HW::Default, salt2);
        TEST_ASSERT_M(HW::parseLicenseRequest(code, h, k, n, t) && n == g2.name, "request carries the derived key name");
        TEST_ASSERT_M(code.rfind("LMREQ2:", 0) == 0 && n.rfind("LM-", 0) == 0, "makeLicenseRequestTpm gives LMREQ2");

        // key gone: required -> tpmRequired, preferred -> hardware id again
        TEST_ASSERT_M(TP::deleteKey(g1.name), "deleteKey");
        g1.name.clear();
        TEST_ASSERT_M(TP::deleteKey("LMTest-" + rnd), "deleteKey of a missing key is fine");
        TEST_ASSERT_M(!TP::decrypt("LMTest-" + rnd, std::string(256, 'x'), pt), "decrypt does not create the key");
        TEST_ASSERT_M(req.check(pub, "hw-live") == VR::tpmRequired, "required after deleteKey");
        TEST_ASSERT_M(pref.check(pub, "hw-live") == VR::valid && pref.check(pub, "hw-other") == VR::wrongMachine, "preferred after deleteKey: hardware id only");
        TEST_ASSERT_M(req.deriveSecret(pub, mk, "ctx").empty(), "required deriveSecret empty after deleteKey");
        TEST_ASSERT_M(pref.deriveSecret(pub, mk, "ctx") == viaMachine, "preferred deriveSecret falls back to the machine-wrapped key");
    }

    TEST_FUNCTION(floorMath)
    {
        TEST_START;
        const std::int64_t W = 1800000000;
        // forward: 1000 s elapsed -> 97 % counted (3 % slack)
        TEST_ASSERT_M(AT::tpmClockFloor(W, 5000, 7, 5000 + 1000000, 7) == W + 970, "forward + slack");
        TEST_ASSERT_M(AT::tpmClockFloor(W, 5000, 7, 5000, 7) == W, "no time elapsed");
        // a normal reboot raises the reset counter: still usable
        TEST_ASSERT_M(AT::tpmClockFloor(W, 5000, 7, 5000 + 100000, 9) == W + 97, "reset count up is fine");
        // reset counter down, clock backwards, no anchor: unusable
        TEST_ASSERT_M(AT::tpmClockFloor(W, 5000, 7, 9000, 6) == 0, "reset going down");
        TEST_ASSERT_M(AT::tpmClockFloor(W, 5000, 7, 4999, 7) == 0, "clock going backwards");
        TEST_ASSERT_M(AT::tpmClockFloor(0, 5000, 7, 9000, 7) == 0, "no anchor wall time");
        // very large value must not overflow
        TEST_ASSERT_M(AT::tpmClockFloor(W, 0, 0, 0xFFFFFFFFFFFFULL, 0) > W, "large elapsed");
    }

    TEST_FUNCTION(liveClock)
    {
        TEST_START;
        if (!LicenseManager::Tpm::isAvailable())
        {
            TEST_MESSAGE("skipped: no TPM 2.0 available");
            return;
        }
        std::uint64_t a = 0, b = 0;
        std::uint32_t ra = 0, rb = 0;
        TEST_ASSERT_M(LicenseManager::Tpm::readClock(a, ra), "readClock must succeed");
        TEST_ASSERT_M(LicenseManager::Tpm::readClock(b, rb), "second readClock must succeed");
        TEST_ASSERT_M(a != 0 && b >= a && rb == ra, "clock must be non-zero and monotonic");
        TEST_MESSAGE("TPM clock read OK");
    }

    TEST_FUNCTION(identity)
    {
        TEST_START;
        unsigned char a[16], b[16];
        if (!LicenseManager::Tpm::isAvailable() || !LicenseManager::Tpm::readId(a))
        {
            TEST_MESSAGE("skipped: TPM identity (persistent EK) not readable");
            return;
        }
        TEST_ASSERT_M(LicenseManager::Tpm::readId(b) && std::equal(a, a + 16, b), "identity must be stable");
        TEST_MESSAGE("TPM identity read OK");
    }

    TEST_FUNCTION(lmc2Replay)
    {
        TEST_START;
        if (!LicenseManager::Tpm::isAvailable())
        {
            TEST_MESSAGE("skipped: no TPM 2.0 available");
            return;
        }
        QFile::remove(kFile);
        const std::int64_t T = AT::nowUnix();
        std::int64_t eff = 0;
        TEST_ASSERT_M(AT::checkClock(state(true), T, 0, &eff) == CR::ok, "write LMC2");
        QByteArray old = readState();
        TEST_ASSERT_M(old.size() == 72, "LMC2 written");
        std::this_thread::sleep_for(std::chrono::milliseconds(2500));
        auto restore = [&]() { QFile f(kFile); f.open(QIODevice::WriteOnly | QIODevice::Truncate); f.write(old); };
        restore();   // replay of the old state
        TEST_ASSERT_M(AT::checkClock(state(true), T, 0, &eff) == CR::ok && eff >= T + 1, "TPM floor beats the replayed state");
        // the stored wall mark must not contain the TPM contribution
        QByteArray now = readState();
        std::int64_t wall = 0;
        for (int i = 0; i < 8; ++i)
            wall |= static_cast<std::int64_t>(static_cast<unsigned char>(now[4 + i])) << (8 * i);
        TEST_ASSERT_M(wall == T, "stored wall = max(now, marks), without TPM floor");
        restore();
        TEST_ASSERT_M(AT::checkClock(state(false), T, 0, &eff) == CR::ok && eff == T, "without the flag the replay passes");
        QFile::remove(kFile);
    }

    TEST_FUNCTION(noDriftAndFailClosed)
    {
        TEST_START;
        // fast TPM clock (5 %): each check re-anchors at the real time, the floor never runs away
        const std::int64_t W0 = 1800000000;
        std::int64_t wall = W0, firstLead = 0, lastLead = 0;
        std::uint64_t ms = 1000;
        for (int i = 1; i <= 1000; ++i)
        {
            const std::int64_t realNow = W0 + i * 3600;
            const std::uint64_t tpmNow = ms + 3600ull * 1050;   // 1 h real = 1.05 h on the TPM
            std::int64_t floor = AT::tpmClockFloor(wall, ms, 1, tpmNow, 1);
            std::int64_t lead = floor > realNow ? floor - realNow : 0;
            if (i == 1) firstLead = lead;
            lastLead = lead;
            TEST_ASSERT_M(lead < AT::clockToleranceSeconds, "no false rollback");
            wall = realNow;   // stored mark: max(now, marks), no TPM contribution
            ms = tpmNow;
        }
        TEST_ASSERT_M(lastLead == firstLead, "lead does not accumulate");

        TEST_ASSERT_M(AT::tpmMustFailClosed(true, false, true), "opted in + LMC2 + TPM unreadable: fail closed");
        TEST_ASSERT_M(!AT::tpmMustFailClosed(true, false, false), "no LMC2 record: normal path");
        TEST_ASSERT_M(!AT::tpmMustFailClosed(true, true, true), "TPM readable");
        TEST_ASSERT_M(!AT::tpmMustFailClosed(false, false, true), "flag off");
    }

    TEST_FUNCTION(recordFormats)
    {
        TEST_START;
        QFile::remove(kFile);
        const std::int64_t T = AT::nowUnix();
        std::int64_t eff = 0;

        // flag off: byte-compatible LMC1 (44 bytes), flag on later reads it fine
        TEST_ASSERT_M(AT::checkClock(state(false), T, 0, &eff) == CR::ok, "plain write");
        QByteArray r1 = readState();
        TEST_ASSERT_M(r1.size() == 44 && r1.left(4) == "LMC1", "LMC1 when the flag is off");

        if (!LicenseManager::Tpm::isAvailable())
        {
            TEST_MESSAGE("skipped TPM part: no TPM 2.0 available");
            QFile::remove(kFile);
            return;
        }
        TEST_ASSERT_M(AT::checkClock(state(true), T, 0, &eff) == CR::ok, "LMC1 accepted with the flag on");
        QByteArray r2 = readState();
        TEST_ASSERT_M(r2.size() == 72 && r2.left(4) == "LMC2", "LMC2 when the flag is on");
        TEST_ASSERT_M(AT::checkClock(state(true), T + 60, 0, &eff) == CR::ok && eff >= T + 60, "LMC2 round trip");

        // an older reader / flag off still parses LMC2 (same library): ok, and rewrites LMC1
        TEST_ASSERT_M(AT::checkClock(state(false), T + 120, 0, &eff) == CR::ok, "flag off reads LMC2");
        TEST_ASSERT_M(readState().left(4) == "LMC1", "flag off writes LMC1 again");

        // far-back clock with the flag on is still rolled back
        TEST_ASSERT_M(AT::checkClock(state(true), T - 10 * 86400, 0, &eff) == CR::rolledBack, "rollback detected");

        // tampered TPM fields in an LMC2 record -> HMAC fails -> tampered
        TEST_ASSERT_M(AT::checkClock(state(true), T + 180, 0, &eff) == CR::ok, "rewrite LMC2");
        QByteArray r3 = readState();
        TEST_ASSERT_M(r3.size() == 72, "LMC2 again");
        r3[14] = static_cast<char>(r3[14] ^ 0x01);   // flip a bit in tpmMs
        {
            QFile f(kFile);
            TEST_ASSERT_M(f.open(QIODevice::WriteOnly), "open for tamper");
            f.write(r3);
        }
        TEST_ASSERT_M(AT::checkClock(state(true), T + 240, 0, &eff) == CR::tampered, "tampered LMC2");
        TEST_ASSERT_M(AT::checkClock(state(false), T + 240, 0, &eff) == CR::tampered, "tampered LMC2, flag off");
        QFile::remove(kFile);
    }
};

TEST_INSTANTIATE(TST_Tpm);

#pragma once

#include "UnitTest.h"
#include "LicenseManager.h"
#include <QDateTime>
#include <QFile>
#include <string>

/*
    Tests for LicenseServer without a real network: response validation
    (acceptLease), argument validation, and the offline behaviour of checkLease
    against an address nothing listens on.
*/

class TST_LicenseServer : public UnitTest::Test
{
    TEST_CLASS(TST_LicenseServer)
public:
    TST_LicenseServer()
        : Test("TST_LicenseServer")
    {
        ADD_TEST(TST_LicenseServer::acceptLease);
        ADD_TEST(TST_LicenseServer::requestLeaseArguments);
        ADD_TEST(TST_LicenseServer::requestLeaseUnreachable);
        ADD_TEST(TST_LicenseServer::checkLeaseOffline);
        ADD_TEST(TST_LicenseServer::cachedLeaseConditions);
        ADD_TEST(TST_LicenseServer::revokedToString);
        ADD_TEST(TST_LicenseServer::releaseInfo);
        ADD_TEST(TST_LicenseServer::mapError);
        ADD_TEST(TST_LicenseServer::licenseValidUntil);
    }

private:
    using L = LicenseManager::License;
    using LS = LicenseManager::LicenseServer;
    using SR = LicenseManager::LicenseServer::Result;
    using VR = LicenseManager::License::VerificationResult;

    static std::string hwId() { return std::string(64, 'c'); }

    static std::string isoIn(int days)
    {
        return QDateTime::currentDateTimeUtc().addDays(days).toString("yyyy-MM-ddTHH:mm:ss").toStdString();
    }

    static L makeLease(const std::string& priv, const std::string& licenseId, const std::string& hw,
                       const std::string& nonce, const std::string& issuedAt, const std::string& validUntil,
                       int schema = 3)
    {
        L lic;
        lic.setSchema(schema);
        lic.setLicenseId(licenseId);
        lic.setHardwareId(hw);
        lic.setNonce(nonce);
        lic.setIssuedAt(issuedAt);
        lic.setValidUntil(validUntil);
        lic.signLicense(priv);
        return lic;
    }

    static LS::Config config(const std::string& pub)
    {
        LS::Config c;
        c.serverUrl = "http://127.0.0.1:9";   // nothing listens here
        c.licenseId = "lic-1";
        c.publicKey = pub;
        c.hardwareId = hwId();
        c.timeoutMs = 2000;
        return c;
    }

    TEST_FUNCTION(acceptLease)
    {
        TEST_START;
        std::string priv = L::generatePrivateKey();
        std::string pub = L::getPublicKeyFromPrivateKey(priv);
        std::string otherPriv = L::generatePrivateKey();
        LS::Config c = config(pub);
        L out;

        std::string good = makeLease(priv, "lic-1", hwId(), "nonce-1", isoIn(0), isoIn(10)).saveToString();
        TEST_ASSERT(LS::acceptLease(good, c, "nonce-1", out) == SR::ok);
        TEST_ASSERT(out.getLicenseId() == "lic-1");

        TEST_ASSERT(LS::acceptLease(good, c, "nonce-2", out) == SR::badResponse);
        TEST_ASSERT(LS::acceptLease(makeLease(priv, "lic-1", std::string(64, 'd'), "nonce-1", isoIn(0), isoIn(10)).saveToString(),
                                    c, "nonce-1", out) == SR::badResponse);
        TEST_ASSERT(LS::acceptLease(makeLease(priv, "lic-2", hwId(), "nonce-1", isoIn(0), isoIn(10)).saveToString(),
                                    c, "nonce-1", out) == SR::badResponse);
        TEST_ASSERT(LS::acceptLease(makeLease(otherPriv, "lic-1", hwId(), "nonce-1", isoIn(0), isoIn(10)).saveToString(),
                                    c, "nonce-1", out) == SR::badResponse);
        TEST_ASSERT(LS::acceptLease("this is not a license", c, "nonce-1", out) == SR::badResponse);
        TEST_ASSERT(LS::acceptLease(makeLease(priv, "lic-1", hwId(), "nonce-1", isoIn(0), isoIn(10), 2).saveToString(),
                                    c, "nonce-1", out) == SR::badResponse);
    }

    TEST_FUNCTION(requestLeaseArguments)
    {
        TEST_START;
        std::string pub = L::getPublicKeyFromPrivateKey(L::generatePrivateKey());
        L out;
        LS::Config c = config(pub);

        c.serverUrl = "http://example.com";
        TEST_ASSERT(LS::requestLease(c, out) == SR::badRequest);
        c.serverUrl = "ftp://x";
        TEST_ASSERT(LS::requestLease(c, out) == SR::badRequest);
        c.serverUrl = "";
        TEST_ASSERT(LS::requestLease(c, out) == SR::badRequest);
        c = config(pub);
        c.licenseId = "";
        TEST_ASSERT(LS::requestLease(c, out) == SR::badRequest);
    }

    TEST_FUNCTION(releaseInfo)
    {
        TEST_START;
        LS::ReleaseInfo info;
        LS::parseReleaseInfo("{\"released\":true,\"releasesLeft\":2,\"releaseLimit\":3}", info);
        TEST_ASSERT(info.left == 2 && info.limit == 3 && info.nextReleaseAt.empty());
        LS::parseReleaseInfo("{\"error\":\"too_many_releases\",\"releasesLeft\":0,\"releaseLimit\":3,\"nextReleaseAt\":\"2026-01-02T03:04:05Z\"}", info);
        TEST_ASSERT(info.left == 0 && info.limit == 3 && info.nextReleaseAt == "2026-01-02T03:04:05Z");
        LS::parseReleaseInfo("{\"released\":true}", info);   // older server: nothing sent
        TEST_ASSERT(info.left == -1 && info.limit == -1 && info.nextReleaseAt.empty());
        LS::parseReleaseInfo("{\"releasesLeft\":\"x\",\"releaseLimit\":4}", info);   // wrong type counts as missing
        TEST_ASSERT(info.left == -1 && info.limit == 4);
        LS::parseReleaseInfo("not json", info);
        TEST_ASSERT(info.left == -1 && info.limit == -1);
        TEST_ASSERT(LS::toString(SR::tooManyReleases) == "too many releases");

        // arguments are validated before any network access; info is reset
        std::string pub = L::getPublicKeyFromPrivateKey(L::generatePrivateKey());
        LS::Config c = config(pub);
        c.serverUrl = "http://example.com";   // not https, not localhost
        info.left = 5;
        TEST_ASSERT(LS::releaseStatus(c, info) == SR::badRequest && info.left == -1);
        TEST_ASSERT(LS::release(c, &info) == SR::badRequest);
        TEST_ASSERT(LS::release(c) == SR::badRequest);
    }

    TEST_FUNCTION(mapError)
    {
        TEST_START;
        TEST_ASSERT(LS::mapError("{\"error\":\"no_seats\",\"reason\":\"not_listed\"}") == SR::notListed);
        TEST_ASSERT(LS::mapError("{\"error\":\"no_seats\"}") == SR::noSeats);   // full license / old server
        TEST_ASSERT(LS::mapError("{\"error\":\"no_seats\",\"reason\":\"other\"}") == SR::noSeats);
        TEST_ASSERT(LS::mapError("{\"error\":\"revoked\"}") == SR::revoked);
        TEST_ASSERT(LS::mapError("garbage") == SR::unreachable);
        TEST_ASSERT(!LS::toString(SR::notListed).empty() && LS::toString(SR::notListed) != "unknown");
    }

    TEST_FUNCTION(licenseValidUntil)
    {
        TEST_START;
        std::string priv = L::generatePrivateKey();
        std::string pub = L::getPublicKeyFromPrivateKey(priv);
        LS::Config c = config(pub);
        L out;

        // lease without the field (older server): accepted, getter empty
        std::string plain = makeLease(priv, "lic-1", hwId(), "n1", isoIn(0), isoIn(10)).saveToString();
        TEST_ASSERT(LS::acceptLease(plain, c, "n1", out) == SR::ok);
        TEST_ASSERT(out.getLicenseValidUntil().empty());

        // lease with the field: accepted, getter returns it, check() unaffected
        L withEnd = makeLease(priv, "lic-1", hwId(), "n2", isoIn(0), isoIn(10));
        withEnd.setLicenseValidUntil("2099-12-31T23:59:59");
        withEnd.signLicense(priv);
        TEST_ASSERT(LS::acceptLease(withEnd.saveToString(), c, "n2", out) == SR::ok);
        TEST_ASSERT(out.getLicenseValidUntil() == "2099-12-31T23:59:59");
        TEST_ASSERT(out.isVerified(pub));
    }

    TEST_FUNCTION(requestLeaseUnreachable)
    {
        TEST_START;
        std::string pub = L::getPublicKeyFromPrivateKey(L::generatePrivateKey());
        L out;
        TEST_ASSERT(LS::requestLease(config(pub), out) == SR::unreachable);
    }

    // Each case uses its own lease file: the per-process request table is keyed by it.
    static LS::Config configFor(const std::string& pub, const std::string& file)
    {
        LS::Config c = config(pub);
        c.leaseFilePath = file;
        QFile::remove(QString::fromStdString(file));
        return c;
    }

    TEST_FUNCTION(checkLeaseOffline)
    {
        TEST_START;
        std::string priv = L::generatePrivateKey();
        std::string pub = L::getPublicKeyFromPrivateKey(priv);
        L lease;
        SR sr = SR::ok;

        // (c) no cached lease
        LS::Config cc = configFor(pub, "TST_LicenseServer_c.lic");
        TEST_ASSERT(LS::checkLease(cc, lease, &sr) != VR::valid);
        TEST_ASSERT(sr == SR::unreachable);

        // (a) valid cached lease: the first check of the process asks the server
        // (unreachable, keeps working offline), the next ones are skipped until
        // the retry interval has passed, unless renewAfterHours = 0.
        LS::Config ca = configFor(pub, "TST_LicenseServer_a.lic");
        TEST_ASSERT(makeLease(priv, "lic-1", hwId(), "n", isoIn(0), isoIn(10)).saveToFile(ca.leaseFilePath));
        TEST_ASSERT(LS::checkLease(ca, lease, &sr) == VR::valid);
        TEST_ASSERT(sr == SR::unreachable);
        TEST_ASSERT(LS::checkLease(ca, lease, &sr) == VR::valid);
        TEST_ASSERT(sr == SR::skipped);
        ca.renewAfterHours = 0;
        TEST_ASSERT(LS::checkLease(ca, lease, &sr) == VR::valid);
        TEST_ASSERT(sr == SR::unreachable);

        // (d) lease ran out
        LS::Config cd = configFor(pub, "TST_LicenseServer_d.lic");
        TEST_ASSERT(makeLease(priv, "lic-1", hwId(), "n", isoIn(-20), isoIn(-10)).saveToFile(cd.leaseFilePath));
        TEST_ASSERT(LS::checkLease(cd, lease, &sr) == VR::expired);
        TEST_ASSERT(sr == SR::unreachable);

        // (e) cached lease of another license id
        LS::Config ce = configFor(pub, "TST_LicenseServer_e.lic");
        TEST_ASSERT(makeLease(priv, "lic-other", hwId(), "n", isoIn(0), isoIn(10)).saveToFile(ce.leaseFilePath));
        TEST_ASSERT(LS::checkLease(ce, lease, &sr) != VR::valid);

        for (const char* f : { "c", "a", "d", "e" })
            QFile::remove(QString::fromStdString(std::string("TST_LicenseServer_") + f + ".lic"));
    }

    // A cached lease must meet the same conditions as a received one.
    TEST_FUNCTION(cachedLeaseConditions)
    {
        TEST_START;
        std::string priv = L::generatePrivateKey();
        std::string pub = L::getPublicKeyFromPrivateKey(priv);
        L lease;
        SR sr = SR::ok;

        LS::Config c1 = configFor(pub, "TST_LicenseServer_g1.lic");   // no nonce
        TEST_ASSERT(makeLease(priv, "lic-1", hwId(), "", isoIn(0), isoIn(10)).saveToFile(c1.leaseFilePath));
        TEST_ASSERT(LS::checkLease(c1, lease, &sr) != VR::valid);

        LS::Config c2 = configFor(pub, "TST_LicenseServer_g2.lic");   // no validUntil
        TEST_ASSERT(makeLease(priv, "lic-1", hwId(), "n", isoIn(0), "").saveToFile(c2.leaseFilePath));
        TEST_ASSERT(LS::checkLease(c2, lease, &sr) != VR::valid);

        LS::Config c3 = configFor(pub, "TST_LicenseServer_g3.lic");   // other hardware id
        TEST_ASSERT(makeLease(priv, "lic-1", std::string(64, 'd'), "n", isoIn(0), isoIn(10)).saveToFile(c3.leaseFilePath));
        TEST_ASSERT(LS::checkLease(c3, lease, &sr) != VR::valid);

        // acceptLease: a response without validUntil is rejected
        L out;
        TEST_ASSERT(LS::acceptLease(makeLease(priv, "lic-1", hwId(), "n", isoIn(0), "").saveToString(),
                                    config(pub), "n", out) == SR::badResponse);

        for (const char* f : { "g1", "g2", "g3" })
            QFile::remove(QString::fromStdString(std::string("TST_LicenseServer_") + f + ".lic"));
    }

    TEST_FUNCTION(revokedToString)
    {
        TEST_START;
        TEST_ASSERT(L::toString(VR::revoked) == "revoked");
    }
};

TEST_INSTANTIATE(TST_LicenseServer);

#pragma once
#include <ctime>

#include "UnitTest.h"
#include "LicenseManager.h"
#include <QByteArray>
#include <QFile>
#include <string>

#ifdef _WIN32
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <windows.h>
#endif

/*
    Tests for the clock rollback protection (AntiTamper::checkClock and
    License::check with a ClockState). All times are explicit; nothing depends on
    the real clock. Each test removes its temp file and registry key.
*/

class TST_Clock : public UnitTest::Test
{
    TEST_CLASS(TST_Clock)
public:
    TST_Clock()
        : Test("TST_Clock")
    {
        ADD_TEST(TST_Clock::basicRules);
        ADD_TEST(TST_Clock::forgedFile);
        ADD_TEST(TST_Clock::fileDeletedRegistryPresent);
        ADD_TEST(TST_Clock::absentAndLegacy);
        ADD_TEST(TST_Clock::wrongKey);
        ADD_TEST(TST_Clock::trustedTime);
        ADD_TEST(TST_Clock::wrapper);
        ADD_TEST(TST_Clock::licenseClamping);
        ADD_TEST(TST_Clock::licenseIssuedAtFloor);
        ADD_TEST(TST_Clock::undatedSkipsClock);
        ADD_TEST(TST_Clock::licenseSchema2);
        ADD_TEST(TST_Clock::farFutureClock);
        ADD_TEST(TST_Clock::fileTimeAhead);
        ADD_TEST(TST_Clock::malformedBoundsAndForms);
    }

private:
    using AT = LicenseManager::AntiTamper;
    using CR = LicenseManager::AntiTamper::ClockResult;
    using L = LicenseManager::License;
    using VR = LicenseManager::License::VerificationResult;

    static constexpr std::int64_t T = 1800000000;   // arbitrary fixed "now"
    static constexpr std::int64_t H = 3600;
    static constexpr std::int64_t DAY = 86400;

    // Removes the temp file and the registry key when the test ends.
    struct Store
    {
        AT::ClockState state;
        explicit Store(const std::string& name, bool useRegistry, const std::string& key = "key-A")
        {
            state.filePath = "TST_Clock_" + name + ".bin";
            state.key = key;
#ifdef _WIN32
            if (useRegistry)
                state.registryPath = "Software\\LicenseManagerUnitTest\\" + name;
#else
            (void)useRegistry;
#endif
            cleanup();
        }
        ~Store() { cleanup(); }
        void cleanup()
        {
            QFile::remove(QString::fromStdString(state.filePath));
#ifdef _WIN32
            if (!state.registryPath.empty())
            {
                RegDeleteKeyW(HKEY_CURRENT_USER, std::wstring(state.registryPath.begin(), state.registryPath.end()).c_str());
                RegDeleteKeyW(HKEY_CURRENT_USER, L"Software\\LicenseManagerUnitTest");   // only succeeds when empty
            }
#endif
        }
        AT::ClockState fileOnly() const
        {
            AT::ClockState s = state;
            s.registryPath.clear();
            return s;
        }
        AT::ClockState registryOnly() const
        {
            AT::ClockState s = state;
            s.filePath.clear();
            return s;
        }
    };

    TEST_FUNCTION(basicRules)
    {
        TEST_START;
        Store st("basic", true);
        std::int64_t eff = 0;
        TEST_ASSERT(AT::checkClock(st.state, T, 0, &eff) == CR::ok);
        TEST_ASSERT(eff == T);
        TEST_ASSERT(AT::checkClock(st.state, T + 5 * H, 0, &eff) == CR::ok);
        TEST_ASSERT(eff == T + 5 * H);
        std::int64_t mark = T + 5 * H;
        TEST_ASSERT(AT::checkClock(st.state, mark - 25 * H, 0, &eff) == CR::rolledBack);
        TEST_ASSERT(eff == mark);
        TEST_ASSERT(AT::checkClock(st.state, mark - 1 * H, 0, &eff) == CR::ok);
        TEST_ASSERT(eff == mark);
        // floor raises the mark
        TEST_ASSERT(AT::checkClock(st.state, mark, mark + 2 * DAY, &eff) == CR::rolledBack);
    }

    TEST_FUNCTION(forgedFile)
    {
        TEST_START;
        Store st("forged", false);
        TEST_ASSERT(AT::checkClock(st.state, T) == CR::ok);
        QFile f(QString::fromStdString(st.state.filePath));
        TEST_ASSERT(f.open(QIODevice::ReadWrite));
        QByteArray data = f.readAll();
        TEST_ASSERT(data.size() == 44);
        data[6] = (char)(data[6] ^ 0x01);
        f.seek(0);
        f.write(data);
        f.close();
        TEST_ASSERT(AT::checkClock(st.state, T + DAY) == CR::tampered);
    }

    TEST_FUNCTION(fileDeletedRegistryPresent)
    {
#ifdef _WIN32
        TEST_START;
        Store st("filedel", true);
        TEST_ASSERT(AT::checkClock(st.state, T) == CR::ok);
        QFile::remove(QString::fromStdString(st.state.filePath));
        TEST_ASSERT(AT::checkClock(st.state, T - 25 * H) == CR::rolledBack);
        TEST_ASSERT(AT::checkClock(st.state, T + 1) == CR::ok);
        // The file was repaired and holds a valid record again.
        TEST_ASSERT(QFile::exists(QString::fromStdString(st.state.filePath)));
        TEST_ASSERT(AT::checkClock(st.fileOnly(), T - 25 * H) == CR::rolledBack);
#else
        TEST_START;
#endif
    }

    TEST_FUNCTION(absentAndLegacy)
    {
        TEST_START;
        Store st("legacy", true);
        TEST_ASSERT(AT::checkClock(st.state, T) == CR::ok);   // both absent = fresh
        st.cleanup();

        // Legacy 8-byte XOR file is treated as absent and replaced.
        QFile f(QString::fromStdString(st.state.filePath));
        TEST_ASSERT(f.open(QIODevice::WriteOnly));
        f.write(QByteArray(8, '\x42'));
        f.close();
        TEST_ASSERT(AT::checkClock(st.fileOnly(), T) == CR::ok);
        TEST_ASSERT(QFile(QString::fromStdString(st.state.filePath)).size() == 44);
        TEST_ASSERT(AT::checkClock(st.fileOnly(), T - 25 * H) == CR::rolledBack);
    }

    TEST_FUNCTION(wrongKey)
    {
        TEST_START;
        Store st("wrongkey", true, "key-A");
        TEST_ASSERT(AT::checkClock(st.state, T) == CR::ok);
        AT::ClockState other = st.state;
        other.key = "key-B";
        TEST_ASSERT(AT::checkClock(other, T) == CR::tampered);
    }

    TEST_FUNCTION(trustedTime)
    {
        TEST_START;
        Store st("trusted", true);
        TEST_ASSERT(AT::checkClock(st.state, T + 365 * DAY) == CR::ok);
        TEST_ASSERT(AT::checkClock(st.state, T) == CR::rolledBack);
        AT::setTrustedTime(st.state, T);
        TEST_ASSERT(AT::checkClock(st.state, T) == CR::ok);
    }

    TEST_FUNCTION(wrapper)
    {
        TEST_START;
        Store st("wrapper", false);
        TEST_ASSERT(AT::checkAndRecordTime(st.state.filePath, "k", T));
        TEST_ASSERT(AT::checkAndRecordTime(st.state.filePath, "k", T + DAY));
        TEST_ASSERT(!AT::checkAndRecordTime(st.state.filePath, "k", T + DAY - 25 * H));
    }

    static L makeLicense(const std::string& priv, int schema, const std::string& validFrom,
                         const std::string& validUntil, const std::string& issuedAt)
    {
        L lic;
        lic.setSchema(schema);
        lic.setValidFrom(validFrom);
        lic.setValidUntil(validUntil);
        if (schema == 3)
            lic.setIssuedAt(issuedAt);
        lic.signLicense(priv);
        return lic;
    }

    TEST_FUNCTION(licenseClamping)
    {
        TEST_START;
        std::string priv = L::generatePrivateKey();
        std::string pub = L::getPublicKeyFromPrivateKey(priv);
        Store st("licclamp", true);
        L lic = makeLicense(priv, 3, "", "2030-01-10T00:00:00", "2000-01-01T00:00:00");

        TEST_ASSERT(lic.check(pub, "", st.state, "2030-01-10T02:00:00") == VR::expired);
        // Inside the tolerance: clamped to the mark, so still expired.
        TEST_ASSERT(lic.check(pub, "", st.state, "2030-01-09T23:00:00") == VR::expired);
        // Beyond the tolerance.
        TEST_ASSERT(lic.check(pub, "", st.state, "2030-01-08T18:00:00") == VR::clockTampering);
        TEST_ASSERT(lic.check(pub, "", st.state, "not a time") == VR::malformed);
    }

    TEST_FUNCTION(licenseIssuedAtFloor)
    {
        TEST_START;
        std::string priv = L::generatePrivateKey();
        std::string pub = L::getPublicKeyFromPrivateKey(priv);
        L lic = makeLicense(priv, 3, "", "2031-01-01", "2030-01-01T12:00:00");
        AT::ClockState none;
        TEST_ASSERT(lic.check(pub, "", none, "2029-12-31T06:00:00") == VR::clockTampering);
        TEST_ASSERT(lic.check(pub, "", none, "2030-01-01T11:00:00") == VR::valid);
        // The three-argument overload behaves the same.
        TEST_ASSERT(lic.check(pub, "", "2029-12-31T06:00:00") == VR::clockTampering);
    }

    TEST_FUNCTION(undatedSkipsClock)
    {
        TEST_START;
        std::string priv = L::generatePrivateKey();
        std::string pub = L::getPublicKeyFromPrivateKey(priv);
        Store st("undated", false);
        L lic = makeLicense(priv, 3, "", "", "2030-01-01T12:00:00");
        TEST_ASSERT(lic.check(pub, "", st.state, "2029-01-01T00:00:00") == VR::valid);
        TEST_ASSERT(!QFile::exists(QString::fromStdString(st.state.filePath)));
        L dated = makeLicense(priv, 3, "", "2031-01-01", "2030-01-01T12:00:00");
        TEST_ASSERT(dated.check(pub, "", st.state, "2029-01-01T00:00:00") == VR::clockTampering);
    }

    TEST_FUNCTION(fileTimeAhead)
    {
        TEST_START;
        Store st("filetime", false);
        std::int64_t realNow = AT::nowUnix();
        TEST_ASSERT(!AT::fileTimeAhead(st.state, realNow));   // file missing
        TEST_ASSERT(AT::checkClock(st.state, realNow) == CR::ok);
        TEST_ASSERT(!AT::fileTimeAhead(st.state, realNow));
        TEST_ASSERT(AT::fileTimeAhead(st.state, realNow - 2 * DAY));
        TEST_ASSERT(!AT::fileTimeAhead(AT::ClockState(), realNow - 2 * DAY));   // empty path
    }

    TEST_FUNCTION(farFutureClock)
    {
        TEST_START;
        std::string priv = L::generatePrivateKey();
        std::string pub = L::getPublicKeyFromPrivateKey(priv);
        L lic = makeLicense(priv, 3, "", "2026-12-24", "2000-01-01T00:00:00");
        TEST_ASSERT(lic.check(pub, "", "3001-01-02T00:00:00") == VR::expired);
        TEST_ASSERT(lic.check(pub, "", "9999-12-31T23:59:59") == VR::expired);
        TEST_ASSERT(lic.check(pub, "", "10000-01-01T00:00:00") == VR::malformed);

        Store st("farfuture", true);
        TEST_ASSERT(lic.check(pub, "", st.state, "3001-01-02T00:00:00") == VR::expired);
        TEST_ASSERT(lic.check(pub, "", st.state, "2026-12-20T00:00:00") == VR::clockTampering);
    }

    TEST_FUNCTION(malformedBoundsAndForms)
    {
        TEST_START;
        std::string priv = L::generatePrivateKey();
        std::string pub = L::getPublicKeyFromPrivateKey(priv);
        const std::string issued = "2000-01-01T00:00:00";

        TEST_ASSERT(makeLicense(priv, 3, "", "soon", issued).check(pub, "", "2026-06-01") == VR::malformed);
        TEST_ASSERT(makeLicense(priv, 3, "2026-13-45", "", issued).check(pub, "", "2026-06-01") == VR::malformed);

        // date-only and space-separated forms keep working
        L lic = makeLicense(priv, 3, "2026-07-01 00:00:00", "2026-12-24", issued);
        TEST_ASSERT(lic.check(pub, "", "2026-06-01") == VR::notYetValid);
        TEST_ASSERT(lic.check(pub, "", "2026-08-01 12:00:00") == VR::valid);
        // a date-only validUntil is inclusive: the whole day is valid, the next second is not
        TEST_ASSERT(lic.check(pub, "", "2026-12-24T00:00:01") == VR::valid);
        TEST_ASSERT(lic.check(pub, "", "2026-12-24T23:59:59") == VR::valid);
        TEST_ASSERT(lic.check(pub, "", "2026-12-25T00:00:00") == VR::expired);
        // a date-only validFrom still starts at 00:00:00
        TEST_ASSERT(makeLicense(priv, 3, "2026-07-01", "", issued).check(pub, "", "2026-07-01T00:00:00") == VR::valid);
        TEST_ASSERT(makeLicense(priv, 3, "2026-07-01", "", issued).check(pub, "", "2026-06-30T23:59:59") == VR::notYetValid);
        // validUntil = today (real clock) is still valid today
        {
            std::time_t t = std::time(nullptr);
            std::tm tmv;
#ifdef _WIN32
            gmtime_s(&tmv, &t);
#else
            gmtime_r(&t, &tmv);
#endif
            char day[16];
            std::strftime(day, sizeof(day), "%Y-%m-%d", &tmv);
            AT::ClockState none;
            TEST_ASSERT(makeLicense(priv, 3, "", day, issued).check(pub, "", none) == VR::valid);
        }
    }

    TEST_FUNCTION(licenseSchema2)
    {
        TEST_START;
        std::string priv = L::generatePrivateKey();
        std::string pub = L::getPublicKeyFromPrivateKey(priv);
        L lic = makeLicense(priv, 2, "2025-01-01", "2025-12-31", "");
        AT::ClockState none;
        TEST_ASSERT(lic.check(pub, "", none, "2024-06-01") == VR::notYetValid);
        TEST_ASSERT(lic.check(pub, "", none, "2026-06-01") == VR::expired);
        TEST_ASSERT(lic.check(pub, "", none, "2025-06-01") == VR::valid);
    }
};

TEST_INSTANTIATE(TST_Clock);

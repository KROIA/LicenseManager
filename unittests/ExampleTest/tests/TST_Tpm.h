#pragma once
#include "UnitTest.h"
#include "LicenseManager.h"
#include <QByteArray>
#include <QFile>
#include <string>
#include <chrono>
#include <thread>
#include <algorithm>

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

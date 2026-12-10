#pragma once
#include "LicenseManager_base.h"
#include <string>
#include <cstdint>

/*
    AntiTamper
    ==========
    Best-effort runtime protections that raise the cost of cracking a locally
    validated license. NONE of these are unbreakable: an attacker who fully
    controls the machine can defeat any of them given enough effort. Their value
    is to make a quick patch-and-crack noticeably harder and to give you signals
    you can react to.

    Guidelines for using these effectively:
      - Call the checks from *several* places, not one central function, so there
        is no single point to patch.
      - Prefer feeding results into computations the program needs (see
        guardToken / License::deriveSecret) instead of a lone `if (cracked)`.
      - Delay and diffuse your reaction to a detected tamper; do not fail loudly
        right where you detected it.
*/

namespace LicenseManager
{
    class LICENSE_MANAGER_API AntiTamper
    {
    public:
        // True if a user-mode debugger is attached to this process.
        // Combines several independent Windows signals.
        static bool isDebuggerPresent();

        // Simple wall-clock timing probe: runs a trivial loop and reports true
        // if it took implausibly long (single-stepping / heavy instrumentation).
        // thresholdMicroseconds: report tampering above this budget.
        static bool isSingleStepped(std::uint64_t thresholdMicroseconds = 50000);

        // FNV-1a (64 bit, not cryptographic) checksum over a memory range; 0 if begin
        // is null or size is 0. Use it to checksum a code region at runtime and compare
        // against a reference value you capture yourself by calling this function on
        // the same region of a known good build and hard-coding the result (it changes
        // with every rebuild). The region must not contain relocations or data that
        // changes at run time.
        static std::uint64_t checksumRange(const void* begin, std::size_t size);

        // --- Clock rollback protection ---------------------------------------
        // A high-water mark of the time is kept in up to two stores (a file and a
        // registry value under HKEY_CURRENT_USER), authenticated with HMAC-SHA256.
        struct ClockState
        {
            std::string filePath;      // "" = no file store
            std::string registryPath;  // key path under HKCU, e.g. "Software\\MyCompany\\MyApp"; "" = none (Windows only)
            std::string key;           // secret mixed into the HMAC, e.g. HardwareId::generateMachineKey()
            // Opt-in: also anchor the mark to the TPM 2.0 clock (Tpm::readClock), so replaying an
            // older state file / restoring a VM snapshot of it cannot lower the mark. Falls back to
            // the normal check if the TPM was cleared (reset counter / clock went down). Once an LMC2
            // record exists, an unreadable TPM fails closed (see tpmMustFailClosed). Records written with this
            // flag (LMC2) are read as `tampered` by older library versions.
            bool useTpmClock = false;
        };
        enum class ClockResult { ok, rolledBack, tampered };

        // Clocks may legitimately jump by hours; going back less than this is
        // clamped (see checkClock), so it gains an attacker nothing.
        static constexpr std::int64_t clockToleranceSeconds = 24 * 3600;

        // Share of the TPM-elapsed time that is NOT counted (the TPM clock may run fast).
        // An attacker gains at most this share of the time the PC was on.
        static constexpr int tpmClockSlackPercent = 3;

        // Lower bound of "now" derived from a TPM anchor: anchorWall + elapsed TPM time minus
        // the slack. 0 (unusable, no floor) if the reset counter or the clock went down
        // (TPM cleared / replaced) or anchorWall <= 0. A normal reboot raises resetCount
        // and is fine. Pure function.
        static std::int64_t tpmClockFloor(std::int64_t anchorWall, std::uint64_t anchorMs, std::uint32_t anchorReset,
                                          std::uint64_t nowMs, std::uint32_t nowReset);

        // Fail-closed rule of the TPM clock: true if the state opted in, a valid LMC2 record exists
        // but the TPM cannot be read now. checkClock then returns rolledBack and writes nothing
        // (an LMC2 store is never downgraded to LMC1). Pure function.
        static bool tpmMustFailClosed(bool useTpmClock, bool tpmReadable, bool anyLmc2Record);

        // Checks nowUnix against the stored mark and floorUnix (signed evidence
        // that a time has passed, e.g. a license's issuedAt) and records the new
        // mark. effectiveUnix (optional) = the time to use for expiry decisions.
        //   tampered   : a store exists but none holds a valid record (nothing written)
        //   rolledBack : nowUnix < mark - clockToleranceSeconds (nothing lowered)
        //   ok         : effective = max(nowUnix, mark) is written to all stores
        static ClockResult checkClock(const ClockState& state, std::int64_t nowUnix,
                                      std::int64_t floorUnix = 0, std::int64_t* effectiveUnix = nullptr);

        // Kernel time witness: true if the file store's last-modified time is more than
        // clockToleranceSeconds after nowUnix. The filesystem stamps the file with the
        // kernel's time, which per-process date-faking tools do not change.
        // false if state.filePath is empty or the file does not exist.
        static bool fileTimeAhead(const ClockState& state, std::int64_t nowUnix);

        // Overwrites the mark in all configured stores with a time from a trusted
        // source (e.g. a fresh signed server response). May lower the mark.
        static void setTrustedTime(const ClockState& state, std::int64_t trustedUnix);

        // Thin wrapper: checkClock({stateFilePath, "", obfuscationKey}, nowUnix) == ok.
        // obfuscationKey is the HMAC secret; use a per-machine value.
        static bool checkAndRecordTime(const std::string& stateFilePath,
                                       const std::string& obfuscationKey,
                                       std::int64_t nowUnix);

        // Current time as seconds since the Unix epoch (UTC).
        static std::int64_t nowUnix();

        // Combine an application secret with the live tamper state into an opaque
        // token. When the environment is clean the token equals
        //   hash(seed | context)
        // and when a debugger is detected it is deliberately different, so code
        // that *uses* the token (as a key/offset/seed) silently misbehaves under
        // analysis instead of branching on a boolean the attacker can flip.
        static std::uint64_t guardToken(std::uint64_t seed, const std::string& context);
    };
}

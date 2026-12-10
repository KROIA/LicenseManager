#pragma once
#include "LicenseManager_base.h"
#include <cstdint>

/*
    Tpm
    ===
    Minimal read-only access to the machine's TPM 2.0 through the Windows TPM Base
    Services (TBS). Used by the opt-in TPM clock check (AntiTamper::ClockState::useTpmClock).
    On non-Windows builds, or without a TPM, every function returns false.
*/

namespace LicenseManager
{
    class LICENSE_MANAGER_API Tpm
    {
    public:
        // True if a TPM 2.0 is reachable through TBS.
        static bool isAvailable();

        // TPM2_ReadClock: milliseconds the TPM has been powered (persists across
        // reboots, only TPM2_Clear resets it) and the TPM reset counter (rises on every
        // normal reboot). Returns false if the TPM cannot be read or answers badly.
        static bool readClock(std::uint64_t& clockMs, std::uint32_t& resetCount);
    };
}

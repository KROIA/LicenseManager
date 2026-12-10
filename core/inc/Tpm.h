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

        // 16-byte identity of this TPM: truncated SHA-256 of TPM2_ReadPublic of the persistent
        // EK (handle 0x81010001); readable without admin rights. false if that EK is not
        // provisioned / readable (then records are not bound to a TPM).
        static bool readId(unsigned char id[16]);
    };
}

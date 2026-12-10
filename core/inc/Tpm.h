#pragma once
#include "LicenseManager_base.h"
#include <cstdint>
#include <string>

/*
    Tpm
    ===
    Minimal access to the machine's TPM 2.0, used by two opt-in features:
      - Clock anchor (AntiTamper::ClockState::useTpmClock): readClock() / readId() only
        read through the Windows TPM Base Services (TBS), nothing is written to the TPM.
      - Key binding (LM-29): ensureKey() creates a persistent, user-scope, non-exportable
        RSA-2048 key in the Microsoft Platform Crypto Provider; decrypt() uses it,
        deleteKey() removes it. isValidKeyName() / isValidPublicKey() need no TPM.
    On non-Windows builds, or without a TPM, the TPM functions fail (false / empty string).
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

        // --- Opt-in TPM key binding (LM-29) --------------------------------------------
        // Key names must match [A-Za-z0-9_-]{1,64}.
        static bool isValidKeyName(const std::string& name);

        // True if der is exactly one DER SubjectPublicKeyInfo of an RSA-2048 key (e = 65537, odd
        // modulus, passes EVP_PKEY_public_check) with no trailing bytes. Plain OpenSSL, works everywhere.
        static bool isValidPublicKey(const std::string& der);

        // Opens or creates the user-scope, non-exportable RSA-2048 key `name` in the Microsoft
        // Platform Crypto Provider and returns its DER SubjectPublicKeyInfo; "" on any failure.
        // Creating a key can take seconds.
        static std::string ensureKey(const std::string& name);

        // Deletes the key. true if it is gone afterwards (also if it never existed).
        static bool deleteKey(const std::string& name);

        // RSA-OAEP-SHA256 decryption inside the TPM. Only opens the key, never creates it.
        // pt is empty on failure. The caller should wipe pt (OPENSSL_cleanse) after use.
        static bool decrypt(const std::string& name, const std::string& ct, std::string& pt);
    };
}

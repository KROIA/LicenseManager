#pragma once
#include "LicenseManager_base.h"
#include <string>
#include <vector>
#include <cstdint>

/*
    HardwareId
    ==========
    Builds a stable machine fingerprint from a set of hardware/OS identifiers
    that the *user of the library* selects.

    A license can be bound to the fingerprint (node-locking) so that a valid
    license file only works on the machine it was issued for. Copying the file
    to another machine then fails validation.

    Usage (choose the components you trust to be stable for your users):

        using HW = LicenseManager::HardwareId;
        std::uint32_t components = HW::Default;   // or pick your own set
        std::string id = HW::generate(components, "MyApp-2026");   // salt is app specific

    Notes / trade-offs per component:
      - VolumeSerial : changes if the system drive is reformatted.
      - MachineGuid  : stable across reinstalls of *apps*, changes on OS reinstall.
      - ComputerName : user can rename the machine.
      - MacAddress   : changes with the network adapter / docking stations / VPNs.
      - CpuInfo      : model+feature signature, NOT a unique per-chip serial, but
                       stable and shared across many machines of the same model,
                       so use it only as one factor among several.
      - BiosInfo     : baseboard/BIOS identifiers from the registry.
      - UserName     : current OS user.
      - SystemUuid   : SMBIOS system UUID (firmware); survives OS reinstall and disk
                       swaps. Unavailable on boards that ship a placeholder UUID.
                       Part of Default.
      - DiskSerial   : serial of the physical disk holding the system volume;
                       changes if that disk is replaced. May be unavailable (e.g.
                       some virtual disks). Part of Default.

    Combine several components so a single hardware change does not lock a user
    out. For tolerance against minor hardware changes, see generatePerComponent()
    and countMatching(). The library has no built-in K-of-N policy: you store the
    per-component hashes yourself, compute countMatching(stored, current) at run
    time and compare the count with your own threshold K. Components that are
    unavailable (empty hash) never count as a match. Note that License::check()
    and matches() compare the combined fingerprint exactly; the fuzzy match is
    done by the application, outside License::check().
*/

namespace LicenseManager
{
    class LICENSE_MANAGER_API HardwareId
    {
    public:
        enum Component : std::uint32_t
        {
            None         = 0,
            VolumeSerial = 1u << 0,   // System drive volume serial number
            MachineGuid  = 1u << 1,   // Windows installation GUID (registry)
            ComputerName = 1u << 2,   // NetBIOS computer name
            MacAddress   = 1u << 3,   // First physical network adapter MAC
            CpuInfo      = 1u << 4,   // CPUID vendor + feature signature
            BiosInfo     = 1u << 5,   // Baseboard / BIOS identifiers (registry)
            UserName     = 1u << 6,   // Current OS user name
            SystemUuid   = 1u << 7,   // SMBIOS system UUID (firmware table)
            DiskSerial   = 1u << 8,   // Serial of the physical disk with the system volume

            // Convenience presets. Default includes SystemUuid and DiskSerial since
            // LM-27: this changes the fingerprint of every install that uses Default,
            // so licenses issued with the old Default (VolumeSerial | MachineGuid |
            // CpuInfo) must be re-issued. All is unchanged.
            Default      = VolumeSerial | MachineGuid | CpuInfo | SystemUuid | DiskSerial,
            All          = VolumeSerial | MachineGuid | ComputerName | MacAddress
                         | CpuInfo | BiosInfo | UserName
        };

        // Raw value of a single component on this machine. Empty if unavailable.
        static std::string getComponent(Component component);

        // True for empty / all-zero / all-FF / vendor placeholder values
        // ("To be filled by O.E.M.", "Default string", "None").
        static bool isPlaceholderValue(const std::string& value);

        // Ordered list of the components encoded in a mask (stable order).
        static std::vector<Component> componentList(std::uint32_t mask);

        // Combined fingerprint (hex SHA-256) built from the selected components.
        // The component mask and salt are mixed in, so the same machine yields
        // different fingerprints for different selections / applications.
        // Components that are unavailable on this machine are skipped; if none of
        // the selected components are available an empty string is returned.
        static std::string generate(std::uint32_t components = Default,
                                    const std::string& salt = std::string());

        // Secret key material for wrapping an application key (see
        // License::wrapAppKey): 64 lowercase hex chars, "" if none of the selected
        // components is available. Built from the same material as generate() but
        // with a different domain prefix, so it is unrelated to the public hardware
        // id. Never store it in a license file.
        static std::string generateMachineKey(std::uint32_t components = Default,
                                              const std::string& salt = std::string());

        // Why parseLicenseRequest failed: Checksum = the check suffix does not match (typo / mis-copied code).
        enum class RequestError { None, Malformed, Checksum };

        // Request code "LMREQ1:<base64url, no padding, of {"h":"<hardwareId>","k":"<machineKey>","m":<components>}>"
        // + "." + first 8 hex chars of SHA-256("LMREQCHK1\x1e" + text before the dot) for this machine; "" if none of the components is available.
        static std::string makeLicenseRequest(std::uint32_t components = Default,
                                              const std::string& salt = std::string());

        // Like makeLicenseRequest, plus a TPM key (LM-29): "LMREQ2:<base64url, no padding, of
        // {"h":..,"k":..,"n":"<TPM key name>","t":"<base64url DER SubjectPublicKeyInfo>","m":<components>}>" + the same check suffix. The key
        // (user scope, non-exportable RSA-2048, name derived from the salt) is created on first use,
        // which can take seconds. Falls back to the LMREQ1 code if there is no TPM / the key
        // cannot be created. "" if none of the components is available.
        static std::string makeLicenseRequestTpm(std::uint32_t components = Default,
                                                 const std::string& salt = std::string());

        // Same, plus the online hardware id (LM-53): "o" = generate(onlineComponents, salt) and "om" = onlineComponents
        // are written only if onlineComponents != 0 and differs from components (both keys or neither).
        // Seats bound to PCs use "h" offline, the online server identifies the PC by "o".
        static std::string makeLicenseRequest(std::uint32_t components, const std::string& salt,
                                              std::uint32_t onlineComponents);
        static std::string makeLicenseRequestTpm(std::uint32_t components, const std::string& salt,
                                                 std::uint32_t onlineComponents);

        // Everything a request code carries. onlineHardwareId / onlineComponents default to
        // hardwareId / components when the code has no "o" / "om".
        struct LicenseRequest
        {
            std::string hardwareId;
            std::string machineKey;
            std::string tpmKeyName;
            std::string tpmPublicKeyDer;
            std::uint32_t components = 0;
            std::string onlineHardwareId;
            std::uint32_t onlineComponents = 0;
        };
        // Same rules as below. "o" (64 lowercase hex) and "om" (integer 0..2^32-1) must both be present or both absent,
        // otherwise Malformed. A bare hardware id gives onlineHardwareId = hardwareId. false -> out is cleared.
        static bool parseLicenseRequest(const std::string& text, LicenseRequest& out, RequestError* err = nullptr);

        // Parses untrusted text: a request code (LMREQ1 <= 512 chars, LMREQ2 <= 1024 chars, h and k 64
        // lowercase hex, check suffix verified before decoding: required for LMREQ2, optional for LMREQ1 codes of
        // older library versions) or a bare hardware id (64 lowercase hex; machineKey is then empty). Surrounding
        // whitespace is ignored. false -> all outputs are cleared. LMREQ2 additionally needs a valid key name
        // and a Tpm::isValidPublicKey() key; tpmKeyName / tpmPublicKeyDer are empty for the other forms.
        static bool parseLicenseRequest(const std::string& text, std::string& hardwareId,
                                        std::string& machineKey, std::string& tpmKeyName,
                                        std::string& tpmPublicKeyDer, RequestError* err = nullptr,
                                        std::uint32_t* components = nullptr);
        // Same, without the TPM outputs (accepts LMREQ1 and LMREQ2). err (optional) tells a checksum mismatch from
        // a malformed code; components (optional) gets the "m" component mask, 0 if absent.
        static bool parseLicenseRequest(const std::string& text, std::string& hardwareId,
                                        std::string& machineKey, RequestError* err = nullptr,
                                        std::uint32_t* components = nullptr);

        // One fingerprint hash per selected component (same order as
        // componentList), salted like generate(). A component that is unavailable on
        // this machine yields an empty string at its position (the vector keeps its
        // length). Use together with countMatching() for fuzzy matching.
        static std::vector<std::string> generatePerComponent(std::uint32_t components = Default,
                                                             const std::string& salt = std::string());

        // Exact match of the combined fingerprint against a stored value.
        static bool matches(const std::string& expected,
                            std::uint32_t components = Default,
                            const std::string& salt = std::string());

        // Fuzzy match helper: number of positions where both hashes are equal and
        // non-empty (an unavailable component never counts). Both vectors must come
        // from generatePerComponent with the same mask and salt; if the sizes differ,
        // only the first min(a.size(), b.size()) positions are compared. The caller
        // applies the threshold K.
        static unsigned int countMatching(const std::vector<std::string>& a,
                                          const std::vector<std::string>& b);

        // How many of the selected components are currently readable.
        static unsigned int availableComponentCount(std::uint32_t components);

    private:
        static std::string buildHash(const char* domain, std::uint32_t components, const std::string& salt);
        static std::string sha256Hex(const std::string& data);
        static std::string requestChecksum(const std::string& code);
        static std::string componentTag(Component component);
    };
}

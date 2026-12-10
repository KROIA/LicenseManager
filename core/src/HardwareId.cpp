#include "HardwareId.h"
#include "Tpm.h"

#include <openssl/evp.h>

#include <QByteArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <array>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <algorithm>
#include <cctype>
#include <cmath>

#ifdef _WIN32
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <windows.h>
    #include <intrin.h>
    #include <iphlpapi.h>
    #include <winioctl.h>
    #pragma comment(lib, "iphlpapi.lib")
    #pragma comment(lib, "advapi32.lib")
#endif

namespace LicenseManager
{
#ifdef _WIN32
    // Read a REG_SZ value from HKEY_LOCAL_MACHINE (forcing the 64-bit view so a
    // 32-bit build reads the same keys as a 64-bit one).
    static std::string readRegistryString(const wchar_t* subKey, const wchar_t* valueName)
    {
        HKEY hKey = nullptr;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, subKey, 0,
                          KEY_READ | KEY_WOW64_64KEY, &hKey) != ERROR_SUCCESS)
            return std::string();

        wchar_t buffer[512];
        DWORD size = sizeof(buffer);
        DWORD type = 0;
        LONG res = RegQueryValueExW(hKey, valueName, nullptr, &type,
                                    reinterpret_cast<LPBYTE>(buffer), &size);
        RegCloseKey(hKey);

        if (res != ERROR_SUCCESS || type != REG_SZ)
            return std::string();

        int chars = static_cast<int>(size / sizeof(wchar_t));
        while (chars > 0 && buffer[chars - 1] == L'\0')
            --chars;

        if (chars <= 0)
            return std::string();

        int needed = WideCharToMultiByte(CP_UTF8, 0, buffer, chars, nullptr, 0, nullptr, nullptr);
        std::string out(static_cast<size_t>(needed), '\0');
        WideCharToMultiByte(CP_UTF8, 0, buffer, chars, out.data(), needed, nullptr, nullptr);
        return out;
    }

    static std::string getVolumeSerial()
    {
        wchar_t systemPath[MAX_PATH] = {0};
        if (GetWindowsDirectoryW(systemPath, MAX_PATH) == 0)
            return std::string();

        // Keep only the drive root, e.g. "C:\".
        wchar_t root[4] = { systemPath[0], L':', L'\\', L'\0' };

        DWORD serial = 0;
        if (!GetVolumeInformationW(root, nullptr, 0, &serial, nullptr, nullptr, nullptr, 0))
            return std::string();

        char buf[16];
        std::snprintf(buf, sizeof(buf), "%08lX", static_cast<unsigned long>(serial));
        return std::string(buf);
    }

    static std::string getComputerNameStr()
    {
        wchar_t name[MAX_COMPUTERNAME_LENGTH + 1] = {0};
        DWORD size = MAX_COMPUTERNAME_LENGTH + 1;
        if (!GetComputerNameW(name, &size))
            return std::string();
        int needed = WideCharToMultiByte(CP_UTF8, 0, name, static_cast<int>(size), nullptr, 0, nullptr, nullptr);
        std::string out(static_cast<size_t>(needed), '\0');
        WideCharToMultiByte(CP_UTF8, 0, name, static_cast<int>(size), out.data(), needed, nullptr, nullptr);
        return out;
    }

    static std::string getUserNameStr()
    {
        wchar_t name[256] = {0};
        DWORD size = 256;
        if (!GetUserNameW(name, &size) || size == 0)
            return std::string();
        int needed = WideCharToMultiByte(CP_UTF8, 0, name, static_cast<int>(size) - 1, nullptr, 0, nullptr, nullptr);
        std::string out(static_cast<size_t>(needed), '\0');
        WideCharToMultiByte(CP_UTF8, 0, name, static_cast<int>(size) - 1, out.data(), needed, nullptr, nullptr);
        return out;
    }

    static std::string getMacAddress()
    {
        ULONG bufLen = 0;
        if (GetAdaptersInfo(nullptr, &bufLen) != ERROR_BUFFER_OVERFLOW || bufLen == 0)
            return std::string();

        std::vector<unsigned char> buffer(bufLen);
        IP_ADAPTER_INFO* adapters = reinterpret_cast<IP_ADAPTER_INFO*>(buffer.data());
        if (GetAdaptersInfo(adapters, &bufLen) != ERROR_SUCCESS)
            return std::string();

        for (IP_ADAPTER_INFO* a = adapters; a != nullptr; a = a->Next)
        {
            // Only consider ethernet/wifi adapters with a 6-byte hardware address
            // and skip obviously virtual/loopback ones (address all zero).
            if (a->AddressLength != 6)
                continue;
            bool allZero = true;
            for (UINT i = 0; i < a->AddressLength; ++i)
                if (a->Address[i] != 0) { allZero = false; break; }
            if (allZero)
                continue;

            char buf[18];
            std::snprintf(buf, sizeof(buf), "%02X%02X%02X%02X%02X%02X",
                          a->Address[0], a->Address[1], a->Address[2],
                          a->Address[3], a->Address[4], a->Address[5]);
            return std::string(buf);
        }
        return std::string();
    }

    static std::string getCpuInfo()
    {
        int regs[4] = {0};
        char vendor[13] = {0};

        __cpuid(regs, 0);
        std::memcpy(vendor + 0, &regs[1], 4);   // EBX
        std::memcpy(vendor + 4, &regs[3], 4);   // EDX
        std::memcpy(vendor + 8, &regs[2], 4);   // ECX

        __cpuid(regs, 1);   // feature / signature info in EAX, feature bits in ECX/EDX

        char buf[64];
        std::snprintf(buf, sizeof(buf), "%s-%08X-%08X-%08X",
                      vendor, static_cast<unsigned>(regs[0]),
                      static_cast<unsigned>(regs[2]), static_cast<unsigned>(regs[3]));
        return std::string(buf);
    }

    static std::string getBiosInfo()
    {
        const wchar_t* biosKey = L"HARDWARE\\DESCRIPTION\\System\\BIOS";
        std::string manufacturer = readRegistryString(biosKey, L"SystemManufacturer");
        std::string product      = readRegistryString(biosKey, L"SystemProductName");
        std::string board        = readRegistryString(biosKey, L"BaseBoardProduct");
        std::string biosVersion  = readRegistryString(biosKey, L"BIOSVersion");
        std::string combined = manufacturer + "|" + product + "|" + board + "|" + biosVersion;
        if (combined == "|||")
            return std::string();
        return combined;
    }

    // SMBIOS system UUID (type 1 structure) via the raw firmware table.
    // Readable without admin rights.
    static std::string getSystemUuid()
    {
        const DWORD sig = 'RSMB';
        UINT size = GetSystemFirmwareTable(sig, 0, nullptr, 0);
        if (size < 8)
            return std::string();
        std::vector<unsigned char> raw(size);
        if (GetSystemFirmwareTable(sig, 0, raw.data(), size) != size)
            return std::string();

        // RawSMBIOSData: Used20CallingMethod, Major, Minor, DmiRevision, DWORD Length, data
        DWORD len = 0;
        std::memcpy(&len, raw.data() + 4, 4);
        const unsigned char* p = raw.data() + 8;
        size_t avail = std::min<size_t>(len, raw.size() - 8);
        const bool mixedEndian = raw[1] > 2 || (raw[1] == 2 && raw[2] >= 6);   // SMBIOS >= 2.6

        size_t pos = 0;
        while (pos + 4 <= avail)
        {
            unsigned char type = p[pos];
            unsigned char slen = p[pos + 1];
            if (slen < 4 || pos + slen > avail)
                break;
            if (type == 1 && slen >= 0x19)
            {
                const unsigned char* u = p + pos + 8;
                static const int order[16] = {3,2,1,0, 5,4, 7,6, 8,9,10,11,12,13,14,15};
                char buf[40];
                size_t o = 0;
                for (int i = 0; i < 16; ++i)
                    o += std::snprintf(buf + o, sizeof(buf) - o, "%02X", mixedEndian ? u[order[i]] : u[i]);
                return std::string(buf);
            }
            if (type == 127)
                break;
            // skip formatted area and the string set (ends with a double NUL)
            pos += slen;
            while (pos + 1 < avail && !(p[pos] == 0 && p[pos + 1] == 0))
                ++pos;
            pos += 2;
        }
        return std::string();
    }

    // Serial of the physical disk holding the system volume. Opens the device
    // with access 0 (query only), so no admin rights are needed.
    static std::string getDiskSerial()
    {
        wchar_t winDir[MAX_PATH] = {0};
        if (GetWindowsDirectoryW(winDir, MAX_PATH) == 0)
            return std::string();
        wchar_t volPath[] = { L'\\', L'\\', L'.', L'\\', winDir[0], L':', L'\0' };

        HANDLE vol = CreateFileW(volPath, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                 OPEN_EXISTING, 0, nullptr);
        if (vol == INVALID_HANDLE_VALUE)
            return std::string();
        alignas(8) unsigned char extBuf[sizeof(VOLUME_DISK_EXTENTS) + 8 * sizeof(DISK_EXTENT)] = {0};
        DWORD ret = 0;
        BOOL ok = DeviceIoControl(vol, IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS, nullptr, 0,
                                  extBuf, sizeof(extBuf), &ret, nullptr);
        CloseHandle(vol);
        auto* ext = reinterpret_cast<VOLUME_DISK_EXTENTS*>(extBuf);
        if (!ok || ext->NumberOfDiskExtents == 0)
            return std::string();

        wchar_t diskPath[64];
        std::swprintf(diskPath, 64, L"\\\\.\\PhysicalDrive%lu", static_cast<unsigned long>(ext->Extents[0].DiskNumber));
        HANDLE disk = CreateFileW(diskPath, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                  OPEN_EXISTING, 0, nullptr);
        if (disk == INVALID_HANDLE_VALUE)
            return std::string();

        STORAGE_PROPERTY_QUERY q = {};
        q.PropertyId = StorageDeviceProperty;
        q.QueryType = PropertyStandardQuery;
        alignas(8) unsigned char buf[1024] = {0};
        ok = DeviceIoControl(disk, IOCTL_STORAGE_QUERY_PROPERTY, &q, sizeof(q),
                             buf, sizeof(buf), &ret, nullptr);
        CloseHandle(disk);
        if (!ok)
            return std::string();

        auto* d = reinterpret_cast<STORAGE_DEVICE_DESCRIPTOR*>(buf);
        if (d->SerialNumberOffset == 0 || d->SerialNumberOffset >= sizeof(buf))
            return std::string();
        const char* sn = reinterpret_cast<const char*>(buf) + d->SerialNumberOffset;
        std::string out(sn, strnlen(sn, sizeof(buf) - d->SerialNumberOffset));
        size_t b = out.find_first_not_of(" \t\r\n");
        size_t e = out.find_last_not_of(" \t\r\n");
        return b == std::string::npos ? std::string() : out.substr(b, e - b + 1);
    }
#endif // _WIN32

    bool HardwareId::isPlaceholderValue(const std::string& value)
    {
        std::string v;
        for (char c : value)
            if (!std::isspace(static_cast<unsigned char>(c)))
                v += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        if (v.empty() || v == "TOBEFILLEDBYO.E.M." || v == "DEFAULTSTRING" || v == "NONE")
            return true;
        // all-zero / all-F (UUIDs, serials), ignoring dashes, underscores and dots
        std::string h;
        for (char c : v)
            if (c != '-' && c != '_' && c != '.')
                h += c;
        // shared UUID of many AMI/Gigabyte boards (03000200-0400-0500-0006-000700080009)
        return h.empty() || h == "03000200040005000006000700080009" || h == "00020003000400050006000700080009" ||
               h.find_first_not_of('0') == std::string::npos ||
               h.find_first_not_of('F') == std::string::npos;
    }

    std::string HardwareId::sha256Hex(const std::string& data)
    {
        unsigned char digest[EVP_MAX_MD_SIZE];
        unsigned int digestLen = 0;

        EVP_MD_CTX* ctx = EVP_MD_CTX_new();
        if (!ctx)
            return std::string();

        std::string out;
        if (EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr) == 1 &&
            EVP_DigestUpdate(ctx, data.data(), data.size()) == 1 &&
            EVP_DigestFinal_ex(ctx, digest, &digestLen) == 1)
        {
            static const char* hex = "0123456789abcdef";
            out.reserve(digestLen * 2);
            for (unsigned int i = 0; i < digestLen; ++i)
            {
                out.push_back(hex[(digest[i] >> 4) & 0xF]);
                out.push_back(hex[digest[i] & 0xF]);
            }
        }
        EVP_MD_CTX_free(ctx);
        return out;
    }

    std::string HardwareId::componentTag(Component component)
    {
        switch (component)
        {
            case VolumeSerial: return "VOL";
            case MachineGuid:  return "GUID";
            case ComputerName: return "HOST";
            case MacAddress:   return "MAC";
            case CpuInfo:      return "CPU";
            case BiosInfo:     return "BIOS";
            case UserName:     return "USER";
            case SystemUuid:   return "SUUID";
            case DiskSerial:   return "DISK";
            default:           return "";
        }
    }

    std::string HardwareId::getComponent(Component component)
    {
#ifdef _WIN32
        switch (component)
        {
            case VolumeSerial: return getVolumeSerial();
            case MachineGuid:  return readRegistryString(L"SOFTWARE\\Microsoft\\Cryptography", L"MachineGuid");
            case ComputerName: return getComputerNameStr();
            case MacAddress:   return getMacAddress();
            case CpuInfo:      return getCpuInfo();
            case BiosInfo:     return getBiosInfo();
            case UserName:     return getUserNameStr();
            case SystemUuid:   { std::string v = getSystemUuid(); return isPlaceholderValue(v) ? std::string() : v; }
            case DiskSerial:   { std::string v = getDiskSerial();  return isPlaceholderValue(v) ? std::string() : v; }
            default:           return std::string();
        }
#else
        (void)component;
        return std::string();
#endif
    }

    std::vector<HardwareId::Component> HardwareId::componentList(std::uint32_t mask)
    {
        static const Component ordered[] = {
            VolumeSerial, MachineGuid, ComputerName, MacAddress, CpuInfo, BiosInfo, UserName, SystemUuid, DiskSerial
        };
        std::vector<Component> list;
        for (Component c : ordered)
            if (mask & static_cast<std::uint32_t>(c))
                list.push_back(c);
        return list;
    }

    std::string HardwareId::buildHash(const char* domain, std::uint32_t components, const std::string& salt)
    {
        std::string material = std::string(domain) + "\x1e" + salt + "\x1e";
        material += std::to_string(components);
        material += "\x1e";

        bool any = false;
        for (Component c : componentList(components))
        {
            std::string value = getComponent(c);
            if (value.empty())
                continue;   // skip unavailable components deterministically
            any = true;
            material += componentTag(c);
            material += ':';
            material += value;
            material += '\x1f';
        }

        if (!any)
            return std::string();

        return sha256Hex(material);
    }

    std::string HardwareId::generate(std::uint32_t components, const std::string& salt)
    {
        return buildHash("LMHWID", components, salt);
    }

    std::string HardwareId::generateMachineKey(std::uint32_t components, const std::string& salt)
    {
        return buildHash("LMWRAP1", components, salt);
    }

    static bool isHex64(const std::string& s)
    {
        if (s.size() != 64)
            return false;
        for (char c : s)
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
                return false;
        return true;
    }

    // First 8 hex chars of SHA-256("LMREQCHK1\x1e" + code), appended as ".<8 hex>".
    std::string HardwareId::requestChecksum(const std::string& code)
    {
        return sha256Hex("LMREQCHK1\x1e" + code).substr(0, 8);
    }

    // ",\"o\":..,\"om\":.." for the online hardware id, "" unless it differs from the offline one.
    static std::string onlineJson(std::uint32_t components, const std::string& salt, std::uint32_t onlineComponents)
    {
        if (onlineComponents == 0 || onlineComponents == components)
            return std::string();
        const std::string o = HardwareId::generate(onlineComponents, salt);
        if (o.empty())
            return std::string("!");   // marker: online id not available
        return ",\"o\":\"" + o + "\",\"om\":" + std::to_string(onlineComponents);
    }

    std::string HardwareId::makeLicenseRequest(std::uint32_t components, const std::string& salt)
    {
        return makeLicenseRequest(components, salt, 0);
    }

    std::string HardwareId::makeLicenseRequest(std::uint32_t components, const std::string& salt,
                                               std::uint32_t onlineComponents)
    {
        std::string h = generate(components, salt), k = generateMachineKey(components, salt);
        const std::string on = onlineJson(components, salt, onlineComponents);
        if (h.empty() || k.empty() || on == "!")
            return std::string();
        std::string json = "{\"h\":\"" + h + "\",\"k\":\"" + k + "\",\"m\":" + std::to_string(components) + on + "}";
        QByteArray b = QByteArray::fromRawData(json.data(), (int)json.size())
                           .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
        const std::string code = "LMREQ1:" + std::string(b.constData(), (size_t)b.size());
        return code + "." + requestChecksum(code);
    }

    std::string HardwareId::makeLicenseRequestTpm(std::uint32_t components, const std::string& salt)
    {
        return makeLicenseRequestTpm(components, salt, 0);
    }

    std::string HardwareId::makeLicenseRequestTpm(std::uint32_t components, const std::string& salt,
                                                  std::uint32_t onlineComponents)
    {
        std::string h = generate(components, salt), k = generateMachineKey(components, salt);
        const std::string on = onlineJson(components, salt, onlineComponents);
        if (h.empty() || k.empty() || on == "!")
            return std::string();
        const std::string name = "LM-" + sha256Hex("LMTPMKEY1\x1e" + salt).substr(0, 32);
        const std::string der = Tpm::ensureKey(name);
        if (der.empty())
            return makeLicenseRequest(components, salt, onlineComponents);
        QByteArray t = QByteArray::fromRawData(der.data(), (int)der.size())
                           .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
        std::string json = "{\"h\":\"" + h + "\",\"k\":\"" + k + "\",\"n\":\"" + name + "\",\"t\":\"" +
                           std::string(t.constData(), (size_t)t.size()) + "\",\"m\":" +
                           std::to_string(components) + on + "}";
        QByteArray b = QByteArray::fromRawData(json.data(), (int)json.size())
                           .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
        const std::string code = "LMREQ2:" + std::string(b.constData(), (size_t)b.size());
        return code + "." + requestChecksum(code);
    }

    bool HardwareId::parseLicenseRequest(const std::string& text, std::string& hardwareId, std::string& machineKey,
                                         RequestError* err, std::uint32_t* components)
    {
        std::string n, t;
        return parseLicenseRequest(text, hardwareId, machineKey, n, t, err, components);
    }

    // Strict base64url (no padding needed, padding accepted): decoded bytes in out, false if malformed.
    static bool decodeBase64Url(std::string body, QByteArray& out)
    {
        while (!body.empty() && body.back() == '=')
            body.pop_back();
        if (body.empty() || body.size() % 4 == 1)
            return false;
        for (char c : body)
            if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_'))
                return false;
        out = QByteArray::fromBase64(QByteArray::fromRawData(body.data(), (int)body.size()),
                                     QByteArray::Base64UrlEncoding);
        return true;
    }

    bool HardwareId::parseLicenseRequest(const std::string& text, std::string& hardwareId,
                                         std::string& machineKey, std::string& tpmKeyName,
                                         std::string& tpmPublicKeyDer, RequestError* err,
                                         std::uint32_t* components)
    {
        LicenseRequest r;
        const bool ok = parseLicenseRequest(text, r, err);
        hardwareId = r.hardwareId;
        machineKey = r.machineKey;
        tpmKeyName = r.tpmKeyName;
        tpmPublicKeyDer = r.tpmPublicKeyDer;
        if (components)
            *components = r.components;
        return ok;
    }

    bool HardwareId::parseLicenseRequest(const std::string& text, LicenseRequest& out, RequestError* err)
    {
        if (err)
            *err = RequestError::Malformed;
        out = LicenseRequest();
        std::string& hardwareId = out.hardwareId;
        auto isWs = [](char c) { return c == ' ' || (c >= 9 && c <= 13); };
        size_t b = 0, e = text.size();
        while (b < e && isWs(text[b])) ++b;
        while (e > b && isWs(text[e - 1])) --e;
        if (e - b > 1024 + 9)
            return false;
        std::string t = text.substr(b, e - b);
        if (isHex64(t))
        {
            hardwareId = t;
            out.onlineHardwareId = t;
            if (err)
                *err = RequestError::None;
            return true;
        }
        static const std::string prefix1 = "LMREQ1:", prefix2 = "LMREQ2:";
        const bool v2 = t.compare(0, prefix2.size(), prefix2) == 0;
        if (!v2 && t.compare(0, prefix1.size(), prefix1) != 0)
            return false;
        // Check suffix ".<8 hex>" (case-insensitive), verified before anything is decoded. LMREQ1 without
        // one is accepted (older library versions), LMREQ2 needs it.
        const size_t dot = t.rfind('.');
        if (dot != std::string::npos)
        {
            std::string sum = t.substr(dot + 1);
            t.resize(dot);
            for (char& c : sum)
                if (c >= 'A' && c <= 'F')
                    c = char(c - 'A' + 'a');
            if (sum != requestChecksum(t))
            {
                if (err)
                    *err = RequestError::Checksum;
                return false;
            }
        }
        else if (v2)
            return false;
        if (t.size() > (v2 ? 1024u : 512u))
            return false;
        QByteArray raw;
        if (!decodeBase64Url(t.substr(prefix1.size()), raw))
            return false;
        QJsonParseError perr;
        QJsonDocument doc = QJsonDocument::fromJson(raw, &perr);
        if (perr.error != QJsonParseError::NoError || !doc.isObject())
            return false;
        QJsonValue h = doc.object().value("h"), k = doc.object().value("k");
        if (!h.isString() || !k.isString())
            return false;
        std::string hs = h.toString().toStdString(), ks = k.toString().toStdString();
        if (!isHex64(hs) || !isHex64(ks))
            return false;
        std::string name, der;
        if (v2)
        {
            QJsonValue n = doc.object().value("n"), tv = doc.object().value("t");
            QByteArray derRaw;
            if (!n.isString() || !tv.isString())
                return false;
            name = n.toString().toStdString();
            const std::string tb = tv.toString().toStdString();
            if (!Tpm::isValidKeyName(name) || tb.find('=') != std::string::npos || !decodeBase64Url(tb, derRaw))
                return false;
            der.assign(derRaw.constData(), (size_t)derRaw.size());
            if (!Tpm::isValidPublicKey(der))
                return false;
        }
        // Online identity: both keys or neither.
        const QJsonValue ov = doc.object().value("o"), omv = doc.object().value("om");
        std::string os;
        double od = 0;
        const bool hasO = !ov.isUndefined(), hasOm = !omv.isUndefined();
        if (hasO != hasOm)
            return false;
        if (hasO)
        {
            od = omv.toDouble(-1);
            if (!ov.isString() || !omv.isDouble() || od < 0 || od > 4294967295.0 || od != std::floor(od))
                return false;
            os = ov.toString().toStdString();
            if (!isHex64(os))
                return false;
        }
        out.hardwareId = hs;
        out.machineKey = ks;
        out.tpmKeyName = name;
        out.tpmPublicKeyDer = der;
        {
            const QJsonValue m = doc.object().value("m");
            const double d = m.toDouble(-1);
            out.components = (m.isDouble() && d >= 0 && d <= 4294967295.0 && d == std::floor(d)) ? (std::uint32_t)d : 0;
        }
        out.onlineHardwareId = hasO ? os : hs;
        out.onlineComponents = hasO ? (std::uint32_t)od : out.components;
        if (err)
            *err = RequestError::None;
        return true;
    }

    std::vector<std::string> HardwareId::generatePerComponent(std::uint32_t components,
                                                              const std::string& salt)
    {
        std::vector<std::string> hashes;
        for (Component c : componentList(components))
        {
            std::string value = getComponent(c);
            if (value.empty())
            {
                hashes.push_back(std::string());
                continue;
            }
            hashes.push_back(sha256Hex("LMHWID1\x1e" + salt + "\x1e" + componentTag(c) + ":" + value));
        }
        return hashes;
    }

    bool HardwareId::matches(const std::string& expected, std::uint32_t components, const std::string& salt)
    {
        std::string current = generate(components, salt);
        if (current.empty() || expected.empty())
            return false;
        // constant-time-ish comparison to avoid trivial early-out timing
        if (current.size() != expected.size())
            return false;
        unsigned char diff = 0;
        for (size_t i = 0; i < current.size(); ++i)
            diff |= static_cast<unsigned char>(current[i] ^ expected[i]);
        return diff == 0;
    }

    unsigned int HardwareId::countMatching(const std::vector<std::string>& a,
                                           const std::vector<std::string>& b)
    {
        unsigned int count = 0;
        size_t n = (a.size() < b.size()) ? a.size() : b.size();
        for (size_t i = 0; i < n; ++i)
            if (!a[i].empty() && a[i] == b[i])
                ++count;
        return count;
    }

    unsigned int HardwareId::availableComponentCount(std::uint32_t components)
    {
        unsigned int count = 0;
        for (Component c : componentList(components))
            if (!getComponent(c).empty())
                ++count;
        return count;
    }
}

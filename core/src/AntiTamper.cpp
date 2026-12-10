#include "AntiTamper.h"

#include <chrono>
#include <string>

#include <QByteArray>
#include <QFile>
#include <QFileInfo>
#include <QDateTime>
#include <QSaveFile>
#include <QString>

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>

#ifdef _WIN32
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <windows.h>
    #include <intrin.h>
    #pragma comment(lib, "advapi32.lib")
#endif

namespace LicenseManager
{
    static std::uint64_t fnv1a(const unsigned char* data, std::size_t size, std::uint64_t hash = 0xcbf29ce484222325ULL)
    {
        for (std::size_t i = 0; i < size; ++i)
        {
            hash ^= static_cast<std::uint64_t>(data[i]);
            hash *= 0x100000001b3ULL;
        }
        return hash;
    }

    bool AntiTamper::isDebuggerPresent()
    {
#ifdef _WIN32
        if (::IsDebuggerPresent())
            return true;

        BOOL remote = FALSE;
        if (::CheckRemoteDebuggerPresent(::GetCurrentProcess(), &remote) && remote)
            return true;

        // Read the BeingDebugged flag directly from the PEB. On x64 the PEB is at
        // gs:[0x60]; the BeingDebugged byte is at offset 0x02.
    #if defined(_M_X64)
        auto peb = reinterpret_cast<const unsigned char*>(__readgsqword(0x60));
        if (peb && peb[0x02] != 0)
            return true;
    #elif defined(_M_IX86)
        auto peb = reinterpret_cast<const unsigned char*>(__readfsdword(0x30));
        if (peb && peb[0x02] != 0)
            return true;
    #endif
        return false;
#else
        return false;
#endif
    }

    bool AntiTamper::isSingleStepped(std::uint64_t thresholdMicroseconds)
    {
        auto start = std::chrono::steady_clock::now();

        // Cheap, side-effecting work the optimizer cannot elide entirely.
        volatile std::uint64_t acc = 0x1234567;
        for (int i = 0; i < 1000; ++i)
            acc = acc * 6364136223846793005ULL + 1442695040888963407ULL;

        auto end = std::chrono::steady_clock::now();
        auto us = std::chrono::duration_cast<std::chrono::microseconds>(end - start).count();
        (void)acc;
        return static_cast<std::uint64_t>(us) > thresholdMicroseconds;
    }

    std::uint64_t AntiTamper::checksumRange(const void* begin, std::size_t size)
    {
        if (!begin || size == 0)
            return 0;
        return fnv1a(reinterpret_cast<const unsigned char*>(begin), size);
    }

    std::int64_t AntiTamper::nowUnix()
    {
        return static_cast<std::int64_t>(
            std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::system_clock::now().time_since_epoch()).count());
    }

    // --- Clock state ------------------------------------------------------
    // Record = "LMC1" + int64 LE timestamp + HMAC-SHA256(magic + timestamp).
    namespace
    {
        const std::size_t kRecordSize = 4 + 8 + 32;
        enum class StoreRead { absent, invalid, valid };

        std::string hmacKey(const std::string& key)
        {
            std::string in = "LMSTATE1\x1e" + key;
            unsigned char d[EVP_MAX_MD_SIZE];
            unsigned int len = 0;
            if (EVP_Digest(in.data(), in.size(), d, &len, EVP_sha256(), nullptr) != 1)
                return std::string();
            return std::string(reinterpret_cast<char*>(d), len);
        }

        std::string makeRecord(const std::string& key, std::int64_t t)
        {
            std::string rec = "LMC1";
            std::uint64_t v = static_cast<std::uint64_t>(t);
            for (int i = 0; i < 8; ++i)
                rec.push_back(static_cast<char>((v >> (8 * i)) & 0xFF));
            std::string k = hmacKey(key);
            if (k.empty())
                return std::string();
            unsigned char mac[EVP_MAX_MD_SIZE];
            unsigned int macLen = 0;
            if (!HMAC(EVP_sha256(), k.data(), static_cast<int>(k.size()),
                      reinterpret_cast<const unsigned char*>(rec.data()), rec.size(), mac, &macLen) ||
                macLen != 32)
                return std::string();
            rec.append(reinterpret_cast<char*>(mac), macLen);
            return rec;
        }

        bool parseRecord(const std::string& key, const std::string& rec, std::int64_t& t)
        {
            if (rec.size() != kRecordSize)
                return false;
            std::uint64_t v = 0;
            for (int i = 0; i < 8; ++i)
                v |= static_cast<std::uint64_t>(static_cast<unsigned char>(rec[4 + i])) << (8 * i);
            std::string expected = makeRecord(key, static_cast<std::int64_t>(v));
            if (rec.compare(0, 4, "LMC1") != 0)
                return false;
            if (expected.size() != kRecordSize)
                return false;
            if (CRYPTO_memcmp(expected.data(), rec.data(), kRecordSize) != 0)
                return false;
            t = static_cast<std::int64_t>(v);
            return true;
        }

        StoreRead readFileStore(const AntiTamper::ClockState& st, std::int64_t& t)
        {
            if (st.filePath.empty())
                return StoreRead::absent;
            QFile f(QString::fromUtf8(st.filePath.c_str()));
            if (!f.exists() || !f.open(QIODevice::ReadOnly))
                return StoreRead::absent;
            QByteArray data = f.readAll();
            f.close();
            if (data.size() == 8)   // legacy XOR format: ignore, will be overwritten
                return StoreRead::absent;
            return parseRecord(st.key, data.toStdString(), t) ? StoreRead::valid : StoreRead::invalid;
        }

        void writeFileStore(const AntiTamper::ClockState& st, const std::string& rec)
        {
            if (st.filePath.empty())
                return;
            QSaveFile f(QString::fromUtf8(st.filePath.c_str()));
            if (f.open(QIODevice::WriteOnly))
            {
                f.write(rec.data(), static_cast<qint64>(rec.size()));
                f.commit();
            }
        }

#ifdef _WIN32
        std::wstring widen(const std::string& s)
        {
            return QString::fromUtf8(s.c_str()).toStdWString();
        }

        StoreRead readRegStore(const AntiTamper::ClockState& st, std::int64_t& t)
        {
            if (st.registryPath.empty())
                return StoreRead::absent;
            HKEY h = nullptr;
            if (RegOpenKeyExW(HKEY_CURRENT_USER, widen(st.registryPath).c_str(), 0, KEY_READ, &h) != ERROR_SUCCESS)
                return StoreRead::absent;
            unsigned char buf[256];
            DWORD size = sizeof(buf), type = 0;
            LONG r = RegQueryValueExW(h, L"s", nullptr, &type, buf, &size);
            RegCloseKey(h);
            if (r == ERROR_FILE_NOT_FOUND)
                return StoreRead::absent;
            if (r != ERROR_SUCCESS || type != REG_BINARY)
                return StoreRead::invalid;
            return parseRecord(st.key, std::string(reinterpret_cast<char*>(buf), size), t)
                       ? StoreRead::valid : StoreRead::invalid;
        }

        void writeRegStore(const AntiTamper::ClockState& st, const std::string& rec)
        {
            if (st.registryPath.empty())
                return;
            HKEY h = nullptr;
            if (RegCreateKeyExW(HKEY_CURRENT_USER, widen(st.registryPath).c_str(), 0, nullptr, 0,
                                KEY_WRITE, nullptr, &h, nullptr) != ERROR_SUCCESS)
                return;
            RegSetValueExW(h, L"s", 0, REG_BINARY, reinterpret_cast<const BYTE*>(rec.data()),
                           static_cast<DWORD>(rec.size()));
            RegCloseKey(h);
        }
#else
        StoreRead readRegStore(const AntiTamper::ClockState&, std::int64_t&) { return StoreRead::absent; }
        void writeRegStore(const AntiTamper::ClockState&, const std::string&) {}
#endif

        // false (nothing written) if the record cannot be authenticated.
        bool writeAll(const AntiTamper::ClockState& st, std::int64_t t)
        {
            std::string rec = makeRecord(st.key, t);
            if (rec.size() != kRecordSize)
                return false;
            writeFileStore(st, rec);
            writeRegStore(st, rec);
            return true;
        }
    }

    AntiTamper::ClockResult AntiTamper::checkClock(const ClockState& state, std::int64_t nowUnix,
                                                   std::int64_t floorUnix, std::int64_t* effectiveUnix)
    {
        std::int64_t mark = 0;
        bool anyValid = false, anyInvalid = false;
        StoreRead results[2];
        std::int64_t values[2] = { 0, 0 };
        results[0] = readFileStore(state, values[0]);
        results[1] = readRegStore(state, values[1]);
        for (int i = 0; i < 2; ++i)
        {
            if (results[i] == StoreRead::valid)
            {
                anyValid = true;
                if (values[i] > mark)
                    mark = values[i];
            }
            else if (results[i] == StoreRead::invalid)
                anyInvalid = true;
        }
        if (anyInvalid && !anyValid)
            return ClockResult::tampered;

        if (floorUnix > mark)
            mark = floorUnix;

        if (nowUnix < mark - clockToleranceSeconds)
        {
            if (effectiveUnix)
                *effectiveUnix = mark;
            return ClockResult::rolledBack;
        }

        std::int64_t effective = nowUnix > mark ? nowUnix : mark;
        if (!writeAll(state, effective))
            return ClockResult::tampered;
        if (effectiveUnix)
            *effectiveUnix = effective;
        return ClockResult::ok;
    }

    bool AntiTamper::fileTimeAhead(const ClockState& state, std::int64_t nowUnix)
    {
        if (state.filePath.empty())
            return false;
        QFileInfo fi(QString::fromUtf8(state.filePath.c_str()));
        if (!fi.exists())
            return false;
        std::int64_t mtime = static_cast<std::int64_t>(fi.lastModified().toMSecsSinceEpoch() / 1000);
        return mtime > nowUnix + clockToleranceSeconds;
    }

    void AntiTamper::setTrustedTime(const ClockState& state, std::int64_t trustedUnix)
    {
        writeAll(state, trustedUnix);
    }

    bool AntiTamper::checkAndRecordTime(const std::string& stateFilePath,
                                        const std::string& obfuscationKey,
                                        std::int64_t nowUnix)
    {
        return checkClock({ stateFilePath, std::string(), obfuscationKey }, nowUnix) == ClockResult::ok;
    }

    std::uint64_t AntiTamper::guardToken(std::uint64_t seed, const std::string& context)
    {
        std::uint64_t h = fnv1a(reinterpret_cast<const unsigned char*>(context.data()), context.size(),
                                0xcbf29ce484222325ULL ^ seed);
        // Fold the live tamper state in. When clean this is a no-op; under a
        // debugger it perturbs the token so downstream users of the token break
        // without an obvious boolean to patch.
        if (isDebuggerPresent())
            h ^= 0x9e3779b97f4a7c15ULL;
        return h;
    }
}

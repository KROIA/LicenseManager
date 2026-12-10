#include "Tpm.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

#include <openssl/evp.h>
#include <openssl/bn.h>
#include <openssl/core_names.h>
#include <openssl/crypto.h>
#include <openssl/err.h>
#include <openssl/param_build.h>
#include <openssl/x509.h>

#ifdef _WIN32
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <windows.h>
    #include <tbs.h>
    #include <ncrypt.h>
    #pragma comment(lib, "tbs.lib")
    #pragma comment(lib, "ncrypt.lib")
#endif

namespace LicenseManager
{
    bool Tpm::isValidKeyName(const std::string& name)
    {
        if (name.empty() || name.size() > 64)
            return false;
        for (char c : name)
            if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
                return false;
        return true;
    }

    bool Tpm::isValidPublicKey(const std::string& der)
    {
        if (der.empty() || der.size() > 1024)
            return false;
        const unsigned char* p = reinterpret_cast<const unsigned char*>(der.data());
        EVP_PKEY* k = d2i_PUBKEY(nullptr, &p, static_cast<long>(der.size()));
        if (!k)
        {
            ERR_clear_error();
            return false;
        }
        bool ok = p == reinterpret_cast<const unsigned char*>(der.data()) + der.size() &&
                  EVP_PKEY_base_id(k) == EVP_PKEY_RSA && EVP_PKEY_bits(k) == 2048;
        BIGNUM* n = nullptr;
        BIGNUM* e = nullptr;
        if (ok)
            ok = EVP_PKEY_get_bn_param(k, OSSL_PKEY_PARAM_RSA_N, &n) == 1 &&
                 EVP_PKEY_get_bn_param(k, OSSL_PKEY_PARAM_RSA_E, &e) == 1 &&
                 BN_is_odd(n) && BN_is_word(e, 65537);
        if (ok)
        {
            EVP_PKEY_CTX* c = EVP_PKEY_CTX_new_from_pkey(nullptr, k, nullptr);
            ok = c && EVP_PKEY_public_check(c) == 1;
            EVP_PKEY_CTX_free(c);
        }
        BN_free(n);
        BN_free(e);
        EVP_PKEY_free(k);
        ERR_clear_error();
        return ok;
    }

#ifdef _WIN32
    namespace
    {
        std::uint64_t be(const unsigned char* p, int n)
        {
            std::uint64_t v = 0;
            for (int i = 0; i < n; ++i)
                v = (v << 8) | p[i];
            return v;
        }

        // Closes the TBS context on scope exit.
        struct Ctx
        {
            TBS_HCONTEXT h = nullptr;
            ~Ctx() { if (h) Tbsip_Context_Close(h); }
        };

        bool open(Ctx& c)
        {
            TBS_CONTEXT_PARAMS2 p = {};
            p.version = TBS_CONTEXT_VERSION_TWO;
            p.includeTpm20 = 1;
            return Tbsi_Context_Create(reinterpret_cast<PCTBS_CONTEXT_PARAMS>(&p), &c.h) == TBS_SUCCESS;
        }
    }

    bool Tpm::isAvailable()
    {
        Ctx c;
        if (!open(c))
            return false;
        TPM_DEVICE_INFO info = {};
        return Tbsi_GetDeviceInfo(sizeof(info), &info) == TBS_SUCCESS && info.tpmVersion == TPM_VERSION_20;
    }

    bool Tpm::readClock(std::uint64_t& clockMs, std::uint32_t& resetCount)
    {
        Ctx c;
        if (!open(c))
            return false;
        // TPM2_ReadClock: tag NO_SESSIONS, size 10, CC 0x181
        const unsigned char cmd[10] = { 0x80, 0x01, 0, 0, 0, 10, 0, 0, 0x01, 0x81 };
        unsigned char rsp[64] = {};
        // Transient TPM answers (TPM_RC_RETRY 0x922, TESTING 0x90A, YIELDED 0x908) are retried.
        for (int attempt = 0;; ++attempt)
        {
            UINT32 rspSize = sizeof(rsp);
            if (Tbsip_Submit_Command(c.h, TBS_COMMAND_LOCALITY_ZERO, TBS_COMMAND_PRIORITY_NORMAL,
                                     cmd, sizeof(cmd), rsp, &rspSize) != TBS_SUCCESS || rspSize < 10)
                return false;
            const std::uint64_t rc = be(rsp + 6, 4);
            if ((rc == 0x922 || rc == 0x90A || rc == 0x908) && attempt < 4)
            {
                Sleep(50);
                continue;
            }
            // header(10) + TPMS_TIME_INFO: time u64, clock u64, resetCount u32, restartCount u32, safe u8
            if (rspSize < 35 || be(rsp, 2) != 0x8001 || rc != 0)
                return false;
            break;
        }
        clockMs = be(rsp + 18, 8);
        resetCount = static_cast<std::uint32_t>(be(rsp + 26, 4));
        return true;
    }

    bool Tpm::readId(unsigned char id[16])
    {
        Ctx c;
        if (!open(c))
            return false;
        // TPM2_ReadPublic(0x81010001): tag NO_SESSIONS, size 14, CC 0x173
        const unsigned char cmd[14] = { 0x80, 0x01, 0, 0, 0, 14, 0, 0, 0x01, 0x73, 0x81, 0x01, 0x00, 0x01 };
        unsigned char rsp[1024] = {};
        UINT32 rspSize = sizeof(rsp);
        if (Tbsip_Submit_Command(c.h, TBS_COMMAND_LOCALITY_ZERO, TBS_COMMAND_PRIORITY_NORMAL,
                                 cmd, sizeof(cmd), rsp, &rspSize) != TBS_SUCCESS)
            return false;
        if (rspSize <= 10 || rspSize > sizeof(rsp) || be(rsp, 2) != 0x8001 || be(rsp + 6, 4) != 0)
            return false;
        unsigned char d[EVP_MAX_MD_SIZE];
        unsigned int len = 0;
        if (EVP_Digest(rsp + 10, rspSize - 10, d, &len, EVP_sha256(), nullptr) != 1 || len < 16)
            return false;
        std::copy(d, d + 16, id);
        return true;
    }

    namespace
    {
        // Frees a CNG provider / key handle on scope exit.
        struct NHandle
        {
            NCRYPT_HANDLE h = 0;
            ~NHandle() { if (h) NCryptFreeObject(h); }
        };

        std::wstring wname(const std::string& name) { return std::wstring(name.begin(), name.end()); } // ASCII only (validated)

        // Provider handle + opened key. create=false: fails if the key does not exist.
        SECURITY_STATUS openKey(NHandle& prov, NHandle& key, const std::string& name)
        {
            if (!Tpm::isValidKeyName(name))
                return NTE_INVALID_PARAMETER;
            SECURITY_STATUS st = NCryptOpenStorageProvider(&prov.h, MS_PLATFORM_CRYPTO_PROVIDER, 0);
            if (st != ERROR_SUCCESS)
                return st;
            return NCryptOpenKey(prov.h, &key.h, wname(name).c_str(), 0, NCRYPT_SILENT_FLAG);
        }

        // BCRYPT_RSAPUBLIC_BLOB -> DER SubjectPublicKeyInfo
        std::string blobToDer(const std::vector<unsigned char>& blob)
        {
            if (blob.size() < sizeof(BCRYPT_RSAKEY_BLOB))
                return std::string();
            BCRYPT_RSAKEY_BLOB hdr;
            std::memcpy(&hdr, blob.data(), sizeof(hdr));
            const size_t rest = blob.size() - sizeof(hdr);   // no overflow: compare against what is left
            if (hdr.Magic != BCRYPT_RSAPUBLIC_MAGIC || hdr.cbPublicExp == 0 || hdr.cbModulus == 0 ||
                hdr.cbPublicExp > rest || hdr.cbModulus != rest - hdr.cbPublicExp)
                return std::string();
            const unsigned char* e = blob.data() + sizeof(hdr);
            const unsigned char* n = e + hdr.cbPublicExp;
            BIGNUM* bn = BN_bin2bn(n, static_cast<int>(hdr.cbModulus), nullptr);
            BIGNUM* be = BN_bin2bn(e, static_cast<int>(hdr.cbPublicExp), nullptr);
            std::string der;
            OSSL_PARAM_BLD* bld = OSSL_PARAM_BLD_new();
            if (bn && be && bld && OSSL_PARAM_BLD_push_BN(bld, OSSL_PKEY_PARAM_RSA_N, bn) == 1 &&
                OSSL_PARAM_BLD_push_BN(bld, OSSL_PKEY_PARAM_RSA_E, be) == 1)
            {
                OSSL_PARAM* params = OSSL_PARAM_BLD_to_param(bld);
                EVP_PKEY_CTX* ctx = EVP_PKEY_CTX_new_from_name(nullptr, "RSA", nullptr);
                EVP_PKEY* pkey = nullptr;
                if (params && ctx && EVP_PKEY_fromdata_init(ctx) == 1 &&
                    EVP_PKEY_fromdata(ctx, &pkey, EVP_PKEY_PUBLIC_KEY, params) == 1)
                {
                    unsigned char* buf = nullptr;
                    int len = i2d_PUBKEY(pkey, &buf);
                    if (len > 0 && buf)
                        der.assign(reinterpret_cast<char*>(buf), static_cast<size_t>(len));
                    OPENSSL_free(buf);
                }
                EVP_PKEY_free(pkey);
                EVP_PKEY_CTX_free(ctx);
                OSSL_PARAM_free(params);
            }
            OSSL_PARAM_BLD_free(bld);
            BN_free(bn);
            BN_free(be);
            ERR_clear_error();
            return der;
        }
    }

    std::string Tpm::ensureKey(const std::string& name)
    {
        if (!isValidKeyName(name))
            return std::string();
        NHandle prov, key;
        SECURITY_STATUS st = openKey(prov, key, name);
        if (st != ERROR_SUCCESS)
        {
            if (!prov.h)
                return std::string();
            // Not there: create. No export policy (not exportable), decrypt usage only.
            DWORD bits = 2048, noExport = 0, usage = NCRYPT_ALLOW_DECRYPT_FLAG;
            auto setProp = [&](LPCWSTR prop, DWORD& v) {
                const SECURITY_STATUS r = NCryptSetProperty(key.h, prop, reinterpret_cast<PBYTE>(&v), sizeof(v), NCRYPT_PERSIST_FLAG);
                return r == ERROR_SUCCESS || r == NTE_NOT_SUPPORTED;
            };
            if (NCryptCreatePersistedKey(prov.h, &key.h, BCRYPT_RSA_ALGORITHM, wname(name).c_str(), 0, 0) != ERROR_SUCCESS ||
                NCryptSetProperty(key.h, NCRYPT_LENGTH_PROPERTY, reinterpret_cast<PBYTE>(&bits), sizeof(bits), NCRYPT_PERSIST_FLAG) != ERROR_SUCCESS ||
                !setProp(NCRYPT_EXPORT_POLICY_PROPERTY, noExport) || !setProp(NCRYPT_KEY_USAGE_PROPERTY, usage) ||
                NCryptFinalizeKey(key.h, NCRYPT_SILENT_FLAG) != ERROR_SUCCESS)
            {
                if (key.h && NCryptDeleteKey(key.h, 0) == ERROR_SUCCESS)   // no half-made key left behind
                    key.h = 0;
                return std::string();
            }
        }
        DWORD size = 0;
        if (NCryptExportKey(key.h, 0, BCRYPT_RSAPUBLIC_BLOB, nullptr, nullptr, 0, &size, 0) != ERROR_SUCCESS || size == 0 || size > 1024)
            return std::string();
        std::vector<unsigned char> blob(size);
        if (NCryptExportKey(key.h, 0, BCRYPT_RSAPUBLIC_BLOB, nullptr, blob.data(), size, &size, 0) != ERROR_SUCCESS)
            return std::string();
        blob.resize(size);
        std::string der = blobToDer(blob);
        return isValidPublicKey(der) ? der : std::string();
    }

    bool Tpm::deleteKey(const std::string& name)
    {
        NHandle prov, key;
        const SECURITY_STATUS st = openKey(prov, key, name);
        if (st == NTE_BAD_KEYSET || st == NTE_NO_KEY)
            return isValidKeyName(name);
        if (st != ERROR_SUCCESS)
            return false;
        if (NCryptDeleteKey(key.h, 0) != ERROR_SUCCESS)
            return false;
        key.h = 0;   // NCryptDeleteKey freed the handle
        return true;
    }

    bool Tpm::decrypt(const std::string& name, const std::string& ct, std::string& pt)
    {
        pt.clear();
        if (ct.size() != 256)
            return false;
        NHandle prov, key;
        if (openKey(prov, key, name) != ERROR_SUCCESS)
            return false;
        BCRYPT_OAEP_PADDING_INFO pad = { BCRYPT_SHA256_ALGORITHM, nullptr, 0 };
        unsigned char buf[256] = {};
        DWORD got = 0;
        const SECURITY_STATUS st = NCryptDecrypt(key.h, reinterpret_cast<PBYTE>(const_cast<char*>(ct.data())),
                                                 static_cast<DWORD>(ct.size()), &pad, buf, sizeof(buf), &got,
                                                 NCRYPT_PAD_OAEP_FLAG | NCRYPT_SILENT_FLAG);
        if (st == ERROR_SUCCESS && got > 0 && got <= sizeof(buf))
            pt.assign(reinterpret_cast<char*>(buf), got);
        OPENSSL_cleanse(buf, sizeof(buf));
        return !pt.empty();
    }
#else
    std::string Tpm::ensureKey(const std::string&) { return std::string(); }
    bool Tpm::deleteKey(const std::string&) { return false; }
    bool Tpm::decrypt(const std::string&, const std::string&, std::string& pt) { pt.clear(); return false; }
    bool Tpm::readId(unsigned char[16]) { return false; }
    bool Tpm::isAvailable() { return false; }
    bool Tpm::readClock(std::uint64_t&, std::uint32_t&) { return false; }
#endif
}

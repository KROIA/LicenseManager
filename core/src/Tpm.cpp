#include "Tpm.h"

#ifdef _WIN32
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <windows.h>
    #include <tbs.h>
    #pragma comment(lib, "tbs.lib")
    #pragma comment(lib, "ncrypt.lib")
#endif

namespace LicenseManager
{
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
        UINT32 rspSize = sizeof(rsp);
        if (Tbsip_Submit_Command(c.h, TBS_COMMAND_LOCALITY_ZERO, TBS_COMMAND_PRIORITY_NORMAL,
                                 cmd, sizeof(cmd), rsp, &rspSize) != TBS_SUCCESS)
            return false;
        // header(10) + TPMS_TIME_INFO: time u64, clock u64, resetCount u32, restartCount u32, safe u8
        if (rspSize < 35 || be(rsp, 2) != 0x8001 || be(rsp + 6, 4) != 0)
            return false;
        clockMs = be(rsp + 18, 8);
        resetCount = static_cast<std::uint32_t>(be(rsp + 26, 4));
        return true;
    }
#else
    bool Tpm::isAvailable() { return false; }
    bool Tpm::readClock(std::uint64_t&, std::uint32_t&) { return false; }
#endif
}

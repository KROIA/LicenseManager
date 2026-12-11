# Getting started

How to add the library to your application and license it, offline or online. Function details are in [API.md](API.md).

## Overview
* [Two programs](#two-programs)
* [Add the library to a CMake project](#add-the-library-to-a-cmake-project)
* [Link and deploy](#link-and-deploy)
* [Online licensing, step by step](#online-licensing-step-by-step)
* [Offline licensing in short](#offline-licensing-in-short)
* [Where to go next](#where-to-go-next)

---
## Two programs
* **Your application** links the library and checks the license. It holds only public data (public keys, server URL).
* **The License Management Tool** (`examples/LicenseManagerTool`, installer on the Releases page) is for you, the vendor. It keeps the private keys, creates licenses, deploys the license server and generates the header `LicenseConfig.h` for your application. See its [README](../examples/LicenseManagerTool/README.md).

## Add the library to a CMake project
Requirements: C++17, Qt (Core), OpenSSL 3 (see the [README](../README.md#dependencies)). The library also fetches its own dependencies (`Logger`, `easy_profiler`) at configure time, and builds Logger's Qt GUI part too (so Qt Gui and Widgets DLLs are needed at run time).

```cmake
include(FetchContent)
FetchContent_Declare(LicenseManager
    GIT_REPOSITORY https://github.com/KROIA/LicenseManager.git
    GIT_TAG        v2.2.0)
# Only the library: skip the examples (they include the tool) and the unit tests.
set(LicenseManager_NO_EXAMPLES   ON CACHE BOOL "" FORCE)
set(LicenseManager_NO_UNITTESTS  ON CACHE BOOL "" FORCE)
set(QT_DEPLOY OFF CACHE BOOL "" FORCE)         # the library's own windeployqt step fails when it is not the top-level project
# set(QT_MAJOR_VERSION 6)                      # only for Qt 6 (default 5)
FetchContent_MakeAvailable(LicenseManager)

find_package(Qt5 COMPONENTS Core REQUIRED)   # or Qt6
add_executable(MyApp main.cpp)
target_compile_definitions(MyApp PRIVATE BUILD_STATIC)   # required: selects the static (no dllimport) declarations of the headers
target_link_libraries(MyApp PRIVATE LicenseManager_static Qt5::Core)
```

Use a tag, not a branch, so a build does not change under you. Configure with `-DCMAKE_PREFIX_PATH=<Qt root>` (for example `C:/Qt/5.15.2/msvc2019_64`), otherwise your own `find_package(Qt5)` fails, even though the library finds Qt itself under `C:/Qt`. The OpenSSL location is found automatically on Windows; otherwise pass `-DOPENSSL_ROOT_DIR=<path>` when configuring your project. Use the MSVC x64 toolchain (a Developer prompt or `vcvarsall.bat x64` for Ninja).

Then `#include "LicenseManager.h"` (umbrella header) or `LicenseConfig.h` (generated, see below).

## Link and deploy
* Link `LicenseManager_static`, not `LicenseManager_shared`. With the DLL, an attacker can swap `LicenseManager.dll` for a forged one that accepts every license ([Hardening, layer 12](Hardening.md#12-link-statically-no-dll-swap)).
* **OpenSSL static** (recommended): `LICENSE_MANAGER_OPENSSL_STATIC` is `ON` by default. If `-DOPENSSL_ROOT_DIR=<root>` points to an OpenSSL with `lib/VC/x64/{MD,MDd}/libcrypto_static.lib` (or `MT`/`MTd` for a static C runtime), `libcrypto` is linked into your exe and you ship no OpenSSL DLL. Without such a library, configuration falls back to the DLL with a warning, and you must ship `libcrypto-3-x64.dll` next to your exe. How to build a static OpenSSL: [Hardening, layer 12](Hardening.md#12-link-statically-no-dll-swap). Check with `dumpbin /dependents MyApp.exe`.
* **Qt**: ship the Qt Core DLL(s) your build uses (`windeployqt MyApp.exe`), or build Qt statically.
* Online licensing uses WinHTTP (Windows). On other systems the server counts as unreachable.

## Online licensing, step by step
The application asks your license server for a short-lived lease (a signed license bound to the PC), caches it and works offline until the lease ends. Details and protocol: [OnlineLicensing.md](OnlineLicensing.md).

**1. Install and start the tool.** Run `LicenseManagerTool-Setup-<version>.exe` (per user, includes Node.js). Online use needs a free Cloudflare account.

**2. New project.** Start page, New project, pick the online mode, name your application, choose a project file and a password. The file holds all keys and licenses; there is no password recovery, so make a backup (Project menu, export backup).

**3. Server page.** Log in to Cloudflare (your browser opens), then set up / deploy. The tool creates the Worker, the database, the key pair and uploads the secrets. On the first deploy Cloudflare may ask you to register a `workers.dev` subdomain; the tool tells you when. After deploy the page shows the server URL and the connection test turns green. Lease days, the release limit and the request log size are set on the same page. Note: one server per application.

**4. Checks page.** Choose which checks your licenses use: time range, hardware binding and its components, clock check, TPM key (opt-in), online identity. With nothing selected the library only verifies the signature. The generated code and the issued licenses follow these settings. Components and salt are locked once a bound offline license exists, and changing the online components later makes every machine take a new seat.

**5. Code page.** Generate `LicenseConfig.h` and add it to your project. It contains public data only (no private key, no application key, no license id). Do not edit it; generate it again after a change.

**6. Application code.** `checkOnline` takes the product key the user typed, a path for the cached lease and a path for the clock state (both writable, for example under the user's app data folder).

```cpp
#include "LicenseConfig.h"

using VR = LicenseManager::License::VerificationResult;
using SR = LicenseManager::LicenseServer::Result;

bool startLicensed(const std::string& typedKey, const std::string& appData)
{
    LicenseManager::License lease;
    SR server = SR::skipped;

    // Blocks while the server is contacted (timeouts, at most 20 s by default).
    VR vr = AppLicense::checkOnline(typedKey, appData + "/lease.lic", appData + "/lease.clock", lease, &server);

    if (vr != VR::valid)
    {
        // Text for the user, for example "revoked", "no seats", "unreachable".
        showMessage(LicenseManager::License::toString(vr) + " (" + LicenseManager::LicenseServer::toString(server) + ")");
        return false;
    }

    // Features from the license properties (one typed function per property, defined on the Properties page; a license without the value reads as false, 0 or "").
    bool pro = AppLicense::editionPro(lease);

    // Non-boolean use: only after the check returned valid.
    std::string key = AppLicense::deriveSecret(lease, "premium-feature");
    return !key.empty();
}
```

How to handle the results:

| `VerificationResult` | Typical reaction |
|---|---|
| `valid` | Start. Use `deriveSecret` and the properties. |
| `wrongMachine` | With `serverResult == noSeats`: the license is used on another PC. Ask the user to release it there, or free the seat in the tool. |
| `revoked` | The license was revoked or is unknown. Ask for a valid key. |
| `expired`, `notYetValid` | Outside the validity window. |
| `clockTampering` | The system clock was set back. Ask the user to correct it, then retry (a fresh lease resets the clock state). |
| `malformed`, `invalidSignature` | No usable lease (nothing cached and the server was not reached, or an answer from another key). Check `serverResult`: `unreachable` means no connection. |

With an unreachable server a cached lease keeps working until it expires. Call `checkOnline` at startup, from a worker thread if the UI must not block, and again from time to time (hourly); repeated calls are cheap (`skipped`). The secret of `deriveSecret` depends on the context text, so use the same text wherever you need the same secret.

**7. Create a license.** Tool, Licenses page, online view: "Refresh from server", then add a license. The tool shows the product key (`XXXXX-XXXXX-XXXXX-XXXXX-XXXXX`) and a delivery text to copy to your customer. Set seats, validity and properties per license or for all.

**8. Test.** Run your application with the product key. First start: `serverResult == ok`, `valid`. Second start of the process: the first check of every process asks the server again; within a process, later calls return `skipped`. Start it on a second PC (or with another hardware id): `noSeats`. Release the seat: call `LicenseManager::LicenseServer::release(AppLicense::makeServerConfig(key, leasePath, clockPath))` in your application (for a "move license" menu entry), or free it in the tool (Licenses page, online view, "free seats"). The example `examples/OnlineExample` runs these steps against a server and prints the result of each.

Optional "Release this PC" button, showing the releases left (the generated header has thin wrappers):

```cpp
LicenseManager::LicenseServer::ReleaseInfo info;
if (AppLicense::releaseStatus(key, leasePath, clockPath, info) == LicenseManager::LicenseServer::Result::ok && info.left >= 0)
    button->setText(QString("Release this PC (%1 of %2 left)").arg(info.left).arg(info.limit));
// on click:
auto r = AppLicense::releaseSeat(key, leasePath, clockPath, &info);
if (r == LicenseManager::LicenseServer::Result::tooManyReleases)
    showMessage("No releases left. Next possible at " + info.nextReleaseAt);   // UTC, ISO
```

`info.left == -1` means an older server that does not report it.

Test with a throw-away license; the release limit (3 per 30 days per license by default) also counts your tests.

## Offline licensing in short
1. The customer's application shows the request code: `AppLicense::makeLicenseRequest()` (`LMREQ1:...`, or `LMREQ2:...` with a TPM key if the profile has TPM binding). A mistyped code is rejected by its checksum.
2. In the tool: Licenses page, offline, issue a license, paste the request code. The tool signs the license with the project's private key and saves the `.lic` file. Send the file to the customer.
3. The application checks it:

```cpp
LicenseManager::License license;
if (AppLicense::checkLicenseFile(licensePath, license, clockStatePath) == LicenseManager::License::VerificationResult::valid)
{
    bool pro = AppLicense::editionPro(license);
    std::string key = AppLicense::deriveSecret(license, "premium-feature");   // "" for an unbound license
}
```

Without the tool, the same can be done with the library directly: [LicenseFile.md](LicenseFile.md) shows how to create and verify a license in code.

## One license for several PCs (e.g. a school)
Instead of one license file per PC you can issue one file that works on a named list of PCs.
1. Make sure the project's hardware binding is on (Checks page).
2. Each PC shows its request code (`AppLicense::makeLicenseRequest()`). Collect the codes.
3. In the tool: Licenses page, issue an offline license, tick "Bind seats to PCs", and add every PC with a name (for you, e.g. "Room 12 PC 3") and its request code. At most 250 PCs per license in the tool. The names stay in your project; they are not in the file and never sent to a server.
4. Send the one `.lic` file to the customer. It works on the listed PCs only; any other PC gets `wrongMachine`.
5. To add or remove PCs later, re-issue the license and change its PC list. PCs that stay keep working with their keys. A removed PC keeps working with the old file until its end date, because an offline file cannot be revoked.

An online license works the same way: choose "Bind seats to PCs" when you create it, and later use "Edit PCs...". The server then lets only these PCs take a seat. This needs a server that was redeployed after the update; until then the tool does not send lists. Licenses for several PCs have no TPM key. Details: [LicenseFile.md](LicenseFile.md#one-license-for-several-pcs-schema-4).

## Where to go next
* [API.md](API.md): every public class and function.
* [OnlineLicensing.md](OnlineLicensing.md): protocol, limits, server administration.
* [Hardening.md](Hardening.md): the layers, and what to add in your application (probes, guard token, static linking).
* [Security.md](Security.md): threat model.
* [LicenseFile.md](LicenseFile.md): file format and request codes.

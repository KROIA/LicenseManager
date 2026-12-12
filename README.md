# LicenseManager

C++17 library that adds a license check to your application, plus the **License Management Tool**, the vendor program that creates the keys and licenses and generates the header for your application.

## Overview
* [What the library offers](#what-the-library-offers)
* [License Management Tool](#license-management-tool)
* [Workflow](#workflow)
* [Hello world](#hello-world)
* [Documentation](#documentation)
* [Dependencies](#dependencies)
* [Download](#download)
* [Features](#features)
* [Concept](#concept)
* [License](#license)
* [Changelog](#changelog)

---
## What the library offers
* **Signed licenses**: RSA-2048 / SHA-256 over the whole license, so name, validity, hardware binding and properties cannot be edited.
* **Offline or online**, chosen per product: signed license files without network code, or short-lived leases from a license server with seats, revocation and trusted time (a Cloudflare Worker on the free plan is included).
* **Hardware binding** with components you choose, request codes with a checksum, a clock rollback check, optional TPM binding.
* **Typed license properties** (`bool`, number, text) for editions and features.
* **Crack resistance** beyond one `if`: derived secrets (`deriveSecret`), obfuscated constants, anti-tamper helpers, static linking.

## License Management Tool
<div style="text-align: center;">
    <img src="documentation/images/LicenseManagerTool.png" alt="License Management Tool, Licenses page" width="900">
</div>

One Windows program (installer on the Releases page, Node.js included) for everything on the vendor side. All data lives in one password-encrypted project file (`.lmproj`) per application.
* **Overview**: counts, licenses that need attention, expiry list, backup reminder.
* **Customers** and **Licenses**: issue offline license files from a request code, create online licenses with product keys, seats, validity, block, free seats, history per license.
* **Properties and templates**: the typed properties of your product and license templates (for example "Pro, 1 year").
* **Checks**: which checks your licenses use (time range, hardware binding and its components, clock check, TPM key, online identity).
* **Server**: log in to Cloudflare, deploy, configure and test your license server.
* **Code**: generates `LicenseConfig.h` for your application.
* **Diagnostics**: support lookup, license file and lease check, connection test.
* **Request log**: the server's request log (license, hardware id, result; no IP address) downloaded when the project opens, stored encrypted next to the project (`<project>.lmlog`), cleared on the server; filters and a per-license summary for abuse checks. The size cap (rows, 0 = off) is set on the Server page.

Details: [Tool README](examples/LicenseManagerTool/README.md).

## Workflow
1. **Add the library** to your CMake project (see [Hello world](#hello-world)) and link `LicenseManager_static`.
2. **Open the tool.** Install `LicenseManagerTool-Setup-<version>.exe` from the Releases page and start it.
3. **Create a project.** Start page, *New project*: application name, modes (offline license files and/or online license server), project file and password. There is no password recovery: keep a backup (*Project*, *Export backup*).
4. **Configure it.** *Properties and templates*: add the properties your application reads (e.g. `edition.pro`). *Checks*: choose the checks. Hardware components and salt are locked once a bound offline license exists, so decide them first.
5. **Deploy the server** (online mode only). *Server* page: log in to Cloudflare (free account), *Set up / deploy*. The tool creates the Worker, the database and the keys; the connection test turns green when it runs. One server per application.
6. **Generate the header.** *Code* page: header name and namespace (default `LicenseConfig.h`, `AppLicense`), then *Save to...* into your project's source folder. It contains public data only. Do not edit it; generate it again after a change on the Checks, Properties or Server page.
7. **Use the header** in your application (see below) and build.
8. **Issue licenses.** Offline: the customer sends the request code of the PC (`AppLicense::makeLicenseRequest()`), you issue a `.lic` file on the *Licenses* page and send it. Online: create a license on the *Licenses* page and send the product key.

The full walkthrough with the result tables: [Getting started](documentation/GettingStarted.md).

## Hello world
`CMakeLists.txt` of your application:

```cmake
include(FetchContent)
FetchContent_Declare(LicenseManager
    GIT_REPOSITORY https://github.com/KROIA/LicenseManager.git
    GIT_TAG        v2.3.0)
set(LicenseManager_NO_EXAMPLES  ON CACHE BOOL "" FORCE)
set(LicenseManager_NO_UNITTESTS ON CACHE BOOL "" FORCE)
set(QT_DEPLOY OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(LicenseManager)

find_package(Qt5 COMPONENTS Core REQUIRED)
add_executable(MyApp main.cpp)                       # LicenseConfig.h from the tool next to main.cpp
target_compile_definitions(MyApp PRIVATE BUILD_STATIC)
target_link_libraries(MyApp PRIVATE LicenseManager_static Qt5::Core)
```

`main.cpp`, offline license file:

```cpp
#include "LicenseConfig.h"
#include <iostream>

int main()
{
    using VR = LicenseManager::License::VerificationResult;

    LicenseManager::License license;
    VR result = AppLicense::checkLicenseFile("license.lic", license, "license.clock");
    if (result != VR::valid)
    {
        std::cout << "No valid license: " << LicenseManager::License::toString(result) << "\n"
                  << "Send this code to the vendor: " << AppLicense::makeLicenseRequest() << "\n";
        return 1;
    }

    std::cout << "Hello, licensed world!\n";
    if (AppLicense::editionPro(license))   // one typed function per property of the Properties page
        std::cout << "Pro edition\n";
    return 0;
}
```

Online, the check is `AppLicense::checkOnline(productKey, leasePath, clockPath, lease)` with the same result type; see [Getting started](documentation/GettingStarted.md#online-licensing-step-by-step).

## Documentation
* [Getting started](documentation/GettingStarted.md)
  * [Add the library to a CMake project](documentation/GettingStarted.md#add-the-library-to-a-cmake-project)
  * [Link and deploy](documentation/GettingStarted.md#link-and-deploy)
  * [Online licensing, step by step](documentation/GettingStarted.md#online-licensing-step-by-step)
  * [Offline licensing in short](documentation/GettingStarted.md#offline-licensing-in-short)
  * [One license for several PCs](documentation/GettingStarted.md#one-license-for-several-pcs-eg-a-school)
* [API reference](documentation/API.md)
  * [License](documentation/API.md#license): verification results, checking, properties, derived secret, product keys, issuing
  * [LicenseServer](documentation/API.md#licenseserver): online leases, release, results
  * [HardwareId](documentation/API.md#hardwareid): components, request codes
  * [AntiTamper](documentation/API.md#antitamper): debugger, timing, checksum, clock state
  * [Tpm (opt-in)](documentation/API.md#tpm-opt-in)
  * [EncryptedConstant](documentation/API.md#encryptedconstant)
  * [Generated header (LicenseConfig.h)](documentation/API.md#generated-header-licenseconfigh)
* [License file](documentation/LicenseFile.md): format, creation and validation in code, request codes
* [Online licensing](documentation/OnlineLicensing.md): protocol, seats, releasing, example server, custom domain
  * [License server (Cloudflare Worker)](server/cloudflare/README.md)
* [License Management Tool](examples/LicenseManagerTool/README.md)
* [Security](documentation/Security.md): threat model
* [Hardening](documentation/Hardening.md): every protection layer and how to use it

## Dependencies
* **C++17**, **Qt** (Core module) for JSON and file I/O.
* **OpenSSL 3.0 or newer** (3.x / 4.x). The library uses the modern EVP API and
  is no longer compatible with OpenSSL 1.1.x.
  * Windows: install either the Shining Light "Win64 OpenSSL v3.x" package
    (full, not Light — the Light variant ships no headers) into
    `C:/Program Files/OpenSSL-Win64`, or the "OpenSSL 3.x Toolkit" component
    from the Qt Maintenance Tool (installs to `C:/Qt/Tools/OpenSSLv3/Win_x64`).
    Both locations are auto-detected by `dependencies/OpenSSL.cmake`. To use a
    different location, pass `-DOPENSSL_ROOT_DIR=<path>` when configuring.
  * **Static libcrypto** (recommended): the CMake option
    `LICENSE_MANAGER_OPENSSL_STATIC` (default `ON`) links a static
    `libcrypto_static.lib` (`lib/VC/x64/{MD,MDd,MT,MTd}/`, from the full Shining
    Light package or your own build, found in the standard locations or under
    `OPENSSL_ROOT_DIR`). Then no `libcrypto-*.dll` is shipped or can be swapped.
    Without such a library the build falls back to the DLL and prints a warning.
    See [Hardening, layer 12](documentation/Hardening.md#12-link-statically-no-dll-swap).
  * Linux / macOS: install the system package (`libssl-dev` on Debian/Ubuntu,
    `openssl@3` via Homebrew).

## Download

The installer of the License Management Tool (Windows, per user, with Node.js included) is published on the Releases page of this repository.

## Features
* Signed licenses (schema 3): RSA-2048 / SHA-256 via the OpenSSL EVP interface over the whole payload, so license data, name, hardware binding and validity window are tamper-protected. Schema-2 files still load.
* Hardware binding (node-locking) with a **composable** fingerprint: you choose the components (volume serial, machine GUID, CPU, SMBIOS UUID, disk serial, ...) and a salt.
* Request codes (`LMREQ1` / `LMREQ2`) with a checksum: the customer sends one code, typos are detected, and the vendor issues a license bound to that machine.
* Signed validity window and an authenticated **clock rollback check** (`clockTampering`), with an optional **TPM clock anchor** (opt-in).
* Optional **TPM key binding** (opt-in): the application key is wrapped for a key inside the customer's TPM 2.0.
* Non-boolean verification (`deriveSecret`) with an application key wrapped for the customer's machine, so cracking cannot be reduced to flipping one `if`.
* Anti-tamper helpers: debugger detection, timing probe, code checksum, guard token.
* Compile-time XOR obfuscation of constant strings (public key, server URL) in the binary.
* **Online licensing** (optional): short-lived leases from a license server with seats, revocation and trusted time. A Cloudflare Worker (free plan) is included as an example server, see [Online licensing](documentation/OnlineLicensing.md).
* **License Management Tool**: one program (with an installer) for keys, customers, licenses, the check profile (Checks page), the Cloudflare server and the generated application header (`LicenseConfig.h`). See its [README](examples/LicenseManagerTool/README.md).

See [Hardening](documentation/Hardening.md) for each protection layer.

### Offline or online
The developer of the protected application chooses per product. **Offline**
licenses are signed files, as described below, and involve no network code.
**Online** licenses are optional: the application asks a license server for a
short-lived lease, caches it and keeps working offline until it ends. Both end in
the same `License` object and the same `License::check` result. See
[Online licensing](documentation/OnlineLicensing.md).

## Concept
<div style="text-align: center;">
    <img src="documentation/images/CenceptOverview.png" alt="Concept overview" width="500">
</div>

The [License Management Tool](examples/LicenseManagerTool/README.md) is an external tool to generate the private and public keys for the application that needs a license.<br>
The public key needs to be embedded in the application.
The tool generates and signs the created license files.<br>
The validation functionality needs to be implemented in the application that needs a license.<br>
See [License file](documentation/LicenseFile.md) for more information about the implementation.

## License
MIT, see the [LICENSE](LICENSE) file.

## Changelog
| Version | Date | Summary |
|---|---|---|
| [2.3.0](changelogs/2.3.0.md) | 2026-12-12 | Server request log, Request log and Log analysis pages in the tool, per-installation opt-out of hardware id logging (`noLog`). |
| [2.2.0](changelogs/2.2.0.md) | 2026-12-11 | Lease carries the license end (`licenseValidUntil`), `Result::notListed`, sortable license list with seats bar, date picker in the tool. |
| [2.1.0](changelogs/2.1.0.md) | 2026-12-10 | Seat binding to PCs (license files and server), licenses store only enabled values, tool improvements. |
| [2.0.1](changelogs/2.0.1.md) | 2026-12-10 | Server backup and restore, double-click to open .lmproj files, Server page layout fix. |
| [2.0.0](changelogs/2.0.0.md) | 2026-12-10 | Hardened license format, optional online licensing and TPM binding, new License Manager Tool. Licenses from 1.x must be re-issued. |

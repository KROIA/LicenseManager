# LicenseManager

## Overview
* [About](#about)
* [Quick start](#quick-start)
* [Features](#features)
* [Dependencies](#dependencies)
* [Download](#download)
* [Concept](#concept)
* [License](#license)
* [Getting started](documentation/GettingStarted.md)
* [API reference](documentation/API.md)
* [License Management Tool](examples/LicenseManagerTool/README.md)
* [License file](documentation/LicenseFile.md)
* [Security](documentation/Security.md)
* [Hardening — crack-safety methods](documentation/Hardening.md)
* [Online licensing (optional)](documentation/OnlineLicensing.md)

---
## About
This library is used to add a license check for an application.<br>
A user can only use the application if a valid license is available.

## Quick start
1. Add the library to your CMake project with `FetchContent` (tag `v2.0.0`) and link `LicenseManager_static`.
2. Install the [License Management Tool](examples/LicenseManagerTool/README.md), create a project, choose offline and/or online licensing and generate `LicenseConfig.h` on the Code page.
3. In your application call `AppLicense::checkLicenseFile(...)` (offline) or `AppLicense::checkOnline(...)` (online) and act on the `VerificationResult`.

Step by step, including the online setup with the Cloudflare Worker: [Getting started](documentation/GettingStarted.md). Every function: [API reference](documentation/API.md).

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
| [2.2.0](changelogs/2.2.0.md) | 2026-12-11 | Lease carries the license end (`licenseValidUntil`), `Result::notListed`, sortable license list with seats bar, date picker in the tool. |
| [2.1.0](changelogs/2.1.0.md) | 2026-12-10 | Seat binding to PCs (license files and server), licenses store only enabled values, tool improvements. |
| [2.0.1](changelogs/2.0.1.md) | 2026-12-10 | Server backup and restore, double-click to open .lmproj files, Server page layout fix. |
| [2.0.0](changelogs/2.0.0.md) | 2026-12-10 | Hardened license format, optional online licensing and TPM binding, new License Manager Tool. Licenses from 1.x must be re-issued. |

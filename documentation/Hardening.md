# Hardening — how the library resists cracking

This document describes every mechanism the library uses to make an application
harder to crack, what specific attack each one raises the cost of, its
limitations, and how to use it. Read [Security.md](Security.md) first for the
threat model.

## The golden rule
A license check that runs entirely on a machine the attacker controls can **never
be made uncrackable** — only more expensive to crack. Each mechanism below is a
*layer*. None is a wall. Their value is cumulative: an attacker must defeat all
the layers you enable, and the layers are designed so that the easy attacks
(copying a file, editing a field, replacing a key, flipping a jump) are the ones
that are blocked.

## Layers at a glance

| # | Mechanism | Attack it raises the cost of | Where |
|---|-----------|------------------------------|-------|
| 1 | Full-payload digital signature (schema 3) | Forging or editing a license | `License::signLicense` / `check` |
| 2 | Public-key obfuscation | Replacing the embedded key; `strings` search | `EncryptedConstant` |
| 3 | Node-locking (hardware binding) | Copying one license to many machines | `HardwareId` |
| 4 | Fuzzy node-locking (helper only, not usable with signed licenses) | False lockouts *and* trivial spoofing | `HardwareId::generatePerComponent` |
| 5 | Signed validity window | Using a time-limited license forever | `setValidFrom` / `setValidUntil` |
| 6 | Anti-rollback clock check | Turning the clock back to beat expiry | `License::check(..., clockState)` / `AntiTamper::checkClock` |
| 7 | Debugger detection | Live reverse engineering | `AntiTamper::isDebuggerPresent` |
| 8 | Timing probe | Single-stepping / instrumentation | `AntiTamper::isSingleStepped` |
| 9 | Code checksum | Patching the binary | `AntiTamper::checksumRange` |
| 10 | Derived-secret (non-boolean) check, machine-wrapped key | Flipping the `if (valid)` jump; license copied to another machine | `License::deriveSecret` / `wrapAppKey` |
| 11 | Guard token | Bypass + patch combined | `AntiTamper::guardToken` |
| 13 | Online leases (optional) | Sharing one license over many PCs; using a revoked license; offline clock tricks | `LicenseServer::checkLease` |

Layer 13 is optional and described in [OnlineLicensing.md](OnlineLicensing.md).

---

## 1. Full-payload digital signature
**How it works.** Every license is signed with an RSA-2048 private key (SHA-256,
PKCS#1 v1.5) through the modern OpenSSL EVP interface. The application ships only
the matching public key and calls `isVerified()` / `check()` to confirm the
license was produced by the key holder and has not been altered.

The signed payload (schema 3) is the base64-decoded `payload` of the license
file, signed exactly as stored. It covers **all** trust-relevant fields — license
id, license data, name, node-lock fingerprint, validity window, issue time, nonce
and wrapped application key — so editing *any* of them invalidates the signature.
See [LicenseFile.md](LicenseFile.md#file-structure) for the format and for
schema-2 files, which still verify.

**Raises the cost of.** Forging a license, or editing fields (expiry, tier, name,
hardware binding) in an issued license. Without the private key this is
computationally infeasible.

**Limitations.** Does nothing against an attacker who *bypasses* the check rather
than defeating it (see layer 10), or who replaces the embedded public key (layer
2).

**Compatibility note.** Licenses issued by pre-hardening versions (signing only
the license data) no longer verify and must be re-generated.

---

## 2. Public-key obfuscation (compile-time string encryption)
**How it works.** The public key must live inside the binary, where a plain
constant is trivially found. `EncryptedConstant::encrypt_string()` XOR-encrypts
the key **at compile time** with a key derived from `__TIME__`; each byte is
chained with its neighbours and the random key so the plaintext never appears in
the binary. `decrypt_string()` recovers it at runtime.

```c++
constexpr auto encKey = LicenseManager::EncryptedConstant::encrypt_string(
    "-----BEGIN PUBLIC KEY-----\n" /* ... */ "-----END PUBLIC KEY-----\n");
std::string publicKey = LicenseManager::EncryptedConstant::decrypt_string(encKey);
```

**Raises the cost of.** A casual `strings`/hex-editor search for the key, and the
naive attack of overwriting the key with the attacker's own so they can sign
their own licenses.

**Limitations — important.** This is *obfuscation, not encryption*. The
decryption key is stored at the end of the ciphertext, and the algorithm is open
source, so an attacker with the source can locate the blob, dump the decrypted
key at runtime, or re-encrypt *their* key the same way and splice it in. Treat it
as a speed bump, not a lock. Never do `decrypt_string(encrypt_string(x))` in one
expression — the optimizer folds it away and the plaintext lands in the binary.

---

## 3. Node-locking (hardware binding)
**How it works.** `HardwareId` builds a stable fingerprint from hardware/OS
identifiers **you choose**, hashed with SHA-256 and an application salt. The
fingerprint is stored in the license and included in the signed payload, so a
license only validates on the machine it was issued for.

```c++
using HW = LicenseManager::HardwareId;
std::uint32_t components = HW::VolumeSerial | HW::MachineGuid | HW::CpuInfo;
std::string salt = "MyApp-2026";

// Issuer: bind the license, then sign.
license.setHardwareId(HW::generate(components, salt));
license.signLicense(privateKey);

// Client: pass the running machine's fingerprint to check().
license.check(publicKey, HW::generate(components, salt));   // -> wrongMachine if copied
```

Available components (choose per your users' stability needs — see `HardwareId.h`
for the full trade-off notes):

| Component | Stability / notes |
|-----------|-------------------|
| `VolumeSerial` | Changes if the system drive is reformatted |
| `MachineGuid`  | Stable across app reinstalls; changes on OS reinstall |
| `ComputerName` | User can rename the machine |
| `MacAddress`   | Changes with adapter / dock / VPN |
| `CpuInfo`      | Model+feature signature, **not** a per-chip serial — one factor only |
| `BiosInfo`     | Baseboard/BIOS identifiers from the registry |
| `UserName`     | Current OS user |
| `SystemUuid`   | SMBIOS system UUID from firmware; survives OS reinstall and disk swap. Unavailable if the board has a placeholder UUID. In `Default`, not in `All` |
| `DiskSerial`   | Serial of the physical disk with the system volume; changes if the disk is replaced, may be unavailable on virtual disks. In `Default`, not in `All` |

`HW::Default` is `VolumeSerial | MachineGuid | CpuInfo | SystemUuid | DiskSerial`
(`All` is unchanged and contains neither of the last two).

> **Breaking change (LM-27).** `Default` used to be
> `VolumeSerial | MachineGuid | CpuInfo`. Adding `SystemUuid` and `DiskSerial`
> changes the fingerprint of every install that passes `HW::Default` (or relies
> on it as a default argument), so **licenses issued with the old Default must be
> re-issued**. Applications that pass an explicit component mask are unaffected.
> A component that is unavailable on a machine (placeholder UUID, virtual disk)
> is simply skipped, as before.

`HW::generateMachineKey(components, salt)` derives a second value from the same
hardware: a 64-hex-char secret that is unrelated to the hardware id. The hardware
id is public (stored in the license); the machine key is **never stored**. It is
used to wrap the application key (layer 10). The customer must therefore send
the vendor **both** the hardware id and the machine key.

**Raises the cost of.** The zero-skill "crack": copying one valid `.lic` to every
machine. This is the single highest-value offline protection.

**Limitations.** Windows-only. Fingerprints can be spoofed by a determined
attacker who hooks the identifier APIs. Choosing too many volatile components can
lock out legitimate users after routine hardware changes — choose stable components (see layer 4 for why fuzzy matching does not apply to signed licenses).

---

## 4. Fuzzy node-locking
**How it works.** Instead of one combined hash, `generatePerComponent()` returns
one hash per component. `countMatching()` reports how many still match a stored
set, so you can accept a license when at least *K of N* components agree.

```c++
auto stored  = /* per-component hashes captured at issue time */;
auto current = HW::generatePerComponent(components, salt);
if (HW::countMatching(stored, current) >= 2) { /* accept */ }
```

**Raises the cost of.** Both false lockouts (a user swaps a NIC) *and* trivial
spoofing (one faked component is not enough to pass a K-of-N threshold).

**Limitations.** Not usable with signed licenses: a license stores one combined
hardware id, which `check()` compares exactly, and the machine key of layer 10 also
needs an exact match. `generatePerComponent()` / `countMatching()` only help if
you keep per-component hashes in your own storage and check them yourself; a lower
threshold trades security for tolerance. To tolerate hardware changes, choose
stable components or re-issue the license.

---

## 5. Signed validity window
**How it works.** `setValidFrom()` / `setValidUntil()` take UTC date strings, are
part of the signed payload, and are enforced by `check()`, which returns
`notYetValid` or `expired`. The accepted formats are `YYYY-MM-DD` and
`YYYY-MM-DD[T| ]HH:MM:SS`, years 1970..9999. Any other value in `validFrom` /
`validUntil`, or an unparseable `nowIso`, makes `check()` return `malformed`.
Times are compared numerically. A date-only `validFrom` means `T00:00:00`, a
date-only `validUntil` means `T23:59:59` (the end date is inclusive).

**Raises the cost of.** Editing an expiry date (blocked by layer 1) and running a
time-limited or subscription license past its term.

**Limitations.** An offline app must read the wall clock, which the user
controls — pair this with layer 6.

---

## 6. Anti-rollback clock check
**How it works.** The latest time the application has seen (a high-water mark) is
stored in a file and/or a value under `HKEY_CURRENT_USER\<registryPath>`. Each
store is authenticated with HMAC-SHA256 keyed from `ClockState::key` (use the
machine key). If one store is deleted the other still holds, and the missing one
is restored on the next check.

```c++
LicenseManager::AntiTamper::ClockState clock;
clock.filePath     = appDataDir + "/license.lic.clock";
clock.registryPath = "Software\\MyCompany\\MyApp";   // "" = file only
clock.key          = machineKey;                      // HW::generateMachineKey(...)

auto result = license.check(publicKey, hwId, clock);
if (result == LicenseManager::License::VerificationResult::clockTampering) { /* ... */ }
```

`check()` returns `clockTampering` when the clock is more than 24 hours
(`AntiTamper::clockToleranceSeconds`) behind the latest time seen, or when a
stored state exists but does not authenticate. Expiry is decided on the later of
the current clock and the mark, so a rollback inside the tolerance does not
revive an expired license. The tolerance exists because legitimate clocks jump
by hours (timezone corrections, dual boot, first time synchronisation).

The clock step runs only for licenses with `validFrom` or `validUntil`. An undated license skips it completely (no `clockTampering`, no store write); the dates are signed, so this cannot be forged.

Two more checks need no `ClockState` and apply to **every** `check()`, including
the three-argument one, and a third needs a state file:
* The signed `issuedAt` of a schema-3 license is a floor: a time more than 24
  hours before it is `clockTampering`.
* With the real clock, the library remembers the time of the first check in the
  process and requires the clock not to fall behind it. This catches a clock
  change while the application runs.

* File-time witness: after `check()` has rewritten the clock state file, the
  file's modification time, which the filesystem takes from the kernel, must not
  be more than 24 hours ahead of the time the process sees
  (`AntiTamper::fileTimeAhead(state, nowUnix)`); otherwise `clockTampering`. It
  catches tools that fake the date for a single process. It applies only with the
  real clock (no `nowIso`) and only with a `ClockState::filePath`.

`AntiTamper::checkClock(state, nowUnix, floorUnix, &effectiveUnix)` and
`AntiTamper::setTrustedTime(state, unix)` are the lower-level calls behind this.
`checkAndRecordTime()` remains as a thin wrapper around `checkClock`.

**Optional: TPM clock anchor (opt-in).** Set `clock.useTpmClock = true;` (default
`false`). The stores then also hold the machine's TPM 2.0 clock
(`Tpm::readClock`, TPM2_ReadClock through TBS) next to the wall time, in an
authenticated `LMC2` record. On the next check, the time the TPM has counted
since that record gives a lower bound of "now", and the mark is raised to it. The TPM
clock keeps running while the application is closed and survives reboots (only
`TPM2_Clear` resets it).
* It protects against **replaying an old state**: copying back an older state file
  or registry value alone (also from a VM snapshot, as long as the TPM itself is not
  rewound). The TPM clock has moved on, so the mark does not drop. A **whole-VM
  snapshot restore also restores the virtual TPM**, so it is not covered.
* It does **not** protect against deleting **both** stores (no record, no anchor), nor
  against time that passes while the PC is switched off (the TPM clock only runs
  while the TPM is powered).
* Slack: the TPM clock may run fast, so only 97 % of the TPM-elapsed time is
  counted (`AntiTamper::tpmClockSlackPercent = 3`). An attacker can therefore
  still gain at most 3 % of the powered-on time. The floor is computed by
  `AntiTamper::tpmClockFloor`. Assumption: the TPM clock runs less than about 3 %
  fast. Faster clocks are harmless in practice: the stored wall mark never contains
  the TPM contribution (it is `max(now, stored marks)`), so drift is bounded to one
  check interval and does not accumulate into a false `rolledBack`.
* Fallback: without a TPM record, or when the TPM reset counter or clock went down
  (TPM cleared or replaced), no floor is applied and the normal check runs. A normal
  reboot raises the reset counter and is **not** a fallback case. Transient TPM
  answers (retry / testing / yielded) are retried a few times.
* **Fail closed:** once a valid `LMC2` record exists and the TPM cannot be read
  (e.g. the TBS service is stopped), `checkClock` returns `rolledBack` and writes
  nothing; an `LMC2` store is never downgraded to `LMC1` (`setTrustedTime` also
  keeps it). Accepted limits: `LMC1` records written before the opt-in can still
  be replayed once, and a broken TPM service blocks applications that opted in.
* TPM binding: the record carries a 16-byte identity of the TPM (hash of the
  persistent EK public area, `Tpm::readId`, readable without admin). A store
  moved to another PC (roaming profile, synced folder) is re-anchored instead of
  giving a false `rolledBack`. Limit: if the persistent EK (handle 0x81010001) is
  not provisioned, the identity is zeros and the record is not bound.
* **Downgrade:** an older library version does not know `LMC2` and reads such a
  store as `tampered`. Only enable the flag when no older build reads the same
  store. With the flag off, the record format and behaviour are unchanged (`LMC1`).

**Raises the cost of.** Setting the system clock back to before an expiry date, or
back inside a validity window.

**Limitations.**
* Deleting **both** stores resets the mark; only the `issuedAt` floor remains.
* The HMAC key is derived from values the PC's owner can compute. It stops casual
  editing, not a determined attacker.
* Restoring a VM snapshot rewinds everything local, including the mark (and a virtual TPM).
* A user whose clock was wrongly set far ahead gets `clockTampering` after
  correcting it, until the state is reset. Offline: delete the state file and the
  registry value. With [online leases](OnlineLicensing.md) the next lease from the
  server resets it automatically.

---

## 7. Debugger detection
**How it works.** `AntiTamper::isDebuggerPresent()` combines three independent
Windows signals: `IsDebuggerPresent`, `CheckRemoteDebuggerPresent`, and a direct
read of the PEB `BeingDebugged` flag.

**Raises the cost of.** Live analysis with a user-mode debugger, which is how most
crackers locate the check.

**Limitations.** Defeatable by anti-anti-debug plugins and kernel debuggers. Most
effective when its result feeds a computation (layer 11) rather than a visible
branch.

---

## 8. Timing probe
**How it works.** `AntiTamper::isSingleStepped()` times a short, un-elidable loop
and reports tampering if it took implausibly long — the signature of
single-stepping or heavy instrumentation.

**Raises the cost of.** Step-by-step tracing and some instrumentation frameworks.

**Limitations.** Coarse; a paused-then-resumed process or a very slow machine can
false-positive, so choose the threshold conservatively.

---

## 9. Code checksum
**How it works.** `AntiTamper::checksumRange(begin, size)` computes an FNV-1a hash
over a memory range (e.g. a critical function). Compare it against a value
captured from a known-good build to detect that the code was patched.

**Raises the cost of.** Static binary patching — the classic "NOP the jump" or
"return true" edits.

**Limitations.** You must obtain the reference checksum for the exact release
build (a post-build step), and the comparison site itself can be patched. Use it
to feed a derived value, and checksum from several places.

---

## 10. Derived-secret (non-boolean) verification — the key technique
**How it works.** The most common crack is not defeating the crypto; it is
patching the one conditional that acts on the result:

```c++
if (license.isVerified(key)) { /* flip this jump == cracked */ }
```

The vendor creates **one application key per product** and wraps it into each
license, encrypted (AES-256-GCM) under the customer's machine key. The key is not
in the application binary and can only be unwrapped on the machine the license was
issued for.

```c++
// Vendor, once per product (keep the result secret):
std::string appKey = LicenseManager::License::generateAppKey();

// Vendor, per customer (customerMachineKey was sent by the customer):
license.wrapAppKey(appKey, customerMachineKey);
license.signLicense(privateKey);

// Application:
std::string machineKey = HW::generateMachineKey(components, salt);
std::string key = license.deriveSecret(publicKey, machineKey, "premium-feature");
if (key.empty()) { /* not licensed */ }
// Better: use `key` to decrypt an encrypted resource the feature needs.
```

`deriveSecret(publicKey, machineKeyHex, context)` returns a hash over the
unwrapped application key and the context. It is empty unless the signature
verifies **and** the unwrap succeeds. `license.unwrapAppKey(machineKey)` returns
the application key itself. If an attacker bypasses the check by patching a
branch, the value is wrong and the dependent feature silently breaks. There is
no boolean to flip.

The old `deriveSecret(publicKey, context)` is deprecated: its value is a hash of
the signature, which is stored in the license file, so it can be computed from the
file alone, and it differs per license (it cannot unlock something shared by all
customers).

**Raises the cost of.** Jump/branch patching and "make it return true", running
with no license at all, a license copied to another machine, and a patched
hardware-id comparison — the cheapest and most popular cracks.

**Limitations.** Only as strong as how you *use* the derived value. If you turn it
straight back into `if (!key.empty())`, you have re-introduced the single boolean.
The gain comes from making correct program behaviour *depend* on the secret. A
customer who owns a valid license can still extract the application key on their
own machine. The wrapped key needs an exact hardware match (no K-of-N tolerance);
a hardware change needs a new license.

**Several PCs (schema 4).** A license for a list of PCs holds one wrap per PC: each `seats` entry has its own AES-256-GCM wrap of the application key under that PC's machine key (`License::addSeat`), and `deriveSecret` unwraps the entry of the running PC. An entry may have no wrap (`k` empty): the PC passes `check` but `deriveSecret` returns `""` for it. A PC that is not listed gets `wrongMachine`. Schema 4 has no TPM binding (`tpm*` fields are not allowed), see [LicenseFile.md](LicenseFile.md#one-license-for-several-pcs-schema-4).

---
### TPM key binding (opt-in)

Layer 10's machine key is derived from public-ish identifiers, so an attacker who spoofs them can unwrap the key. With a TPM 2.0 the application key can additionally be wrapped for a key that lives in the TPM (LM-29). It is opt-in per license; nothing changes for licenses without it, and their payload stays byte-identical.

**The TPM binding adds to the node lock, it never replaces it.** The key is not attested: nothing proves that an LMREQ2 key was created inside a TPM, so a customer who controls the key creation can generate a software RSA key and import it under the same name into the TPM of many PCs. The hardware id is therefore always compared. A TPM binding is never weaker than the node lock, but against a customer who controls the key creation it is not stronger either. Both policies need a non-empty hardware id (`wrapAppKeyTpm` and `signLicense` refuse without one; a loaded file with TPM fields but no hardware id is `malformed`).

**How to opt in.**

```c++
// Customer application: creates the key on first use (can take seconds), falls back to LMREQ1 without a TPM
std::string req = HW::makeLicenseRequestTpm(components, salt);

// Vendor
std::string hw, mk, keyName, keyDer;
HW::parseLicenseRequest(req, hw, mk, keyName, keyDer);        // keyName empty: request has no TPM key
license.setHardwareId(hw);                                     // required for both policies
license.wrapAppKey(appKey, mk);                                // optional with preferred, refused with required
license.wrapAppKeyTpm(appKey, keyName, keyDer, License::TpmPolicy::preferred);   // or required
license.signLicense(privateKey);
```

No application change is needed: `check()` and `deriveSecret()` read the key name from the signed license and try the TPM themselves.

* The key lives in the user scope of the Microsoft Platform Crypto Provider, RSA-2048, no export policy, decrypt usage only; decryption is RSA-OAEP-SHA256.
* The TPM plaintext is `appKey || r` with a random 16-byte `r` per license, and the license stores `tpmCommit = sha256("LMTPM2\x1e" || r || appKey)`. A TPM result only counts if it matches. A hooked CNG that returns an extracted application key therefore does not pass on other licenses: the crack is tied to the one license id it was extracted from, and that license can be revoked. `deriveSecret` uses only `appKey`.
* `required`: `check()` needs the TPM decryption to succeed (otherwise `tpmRequired`) AND the normal hardware id compare (otherwise `wrongMachine`). A `required` license never carries the machine-wrapped `wrappedKey`; `deriveSecret()` returns `""` without the TPM.
* `preferred`: `check()` is the normal hardware id compare. `deriveSecret()` prefers the TPM-unwrapped key and falls back to the machine-wrapped `wrappedKey`.
* Damaged TPM fields give `malformed`.

**Risks and costs.**

* The license is lost (needs a re-issue with a new request) after a TPM clear, a BIOS/firmware update that resets the TPM, an OS reinstall, or a new Windows user profile: the key is per user.
* A cloned or snapshotted VM with a virtual TPM clones the key; a copied profile on the same machine does not.
* User scope: another Windows user on the same PC does not have the key (use `preferred` there).
* Key creation can take seconds; call `makeLicenseRequestTpm` off the UI thread.
* Every `check()` of a `required` license and every `deriveSecret()` of a TPM-bound license runs a TPM decryption of roughly 50-500 ms. Cache the result in the application instead of calling it on every use.
* Does not stop patching the application or dumping the unwrapped key from memory; it only raises the cost of the offline copy/spoof attack.

---

## 11. Guard token
**How it works.** `AntiTamper::guardToken(seed, context)` folds the live tamper
state into an opaque 64-bit value: when the environment is clean it equals a
stable hash of `seed`+`context`; under a debugger it is deliberately different.
Use it the same way as a derived secret — as an offset, index, or key — so code
misbehaves under analysis without exposing a patchable check.

**Raises the cost of.** The combination of dynamic analysis and patching, by
removing the boolean the attacker would target.

**Limitations.** Same as layer 10 — its value depends on the token being *used*,
not compared.

---

## 12. Link statically (no DLL swap)
**How it works.** A protected application must link `LicenseManager_static`,
never the shared DLL, and OpenSSL's libcrypto should be linked **statically**
(CMake option `LICENSE_MANAGER_OPENSSL_STATIC`, default `ON`). Get static
libraries from the Shining Light "Win64 OpenSSL v3" *full* package
(`lib/VC/x64/{MD,MDd,MT,MTd}/libcrypto_static.lib`) or from your own build, and
point `OPENSSL_ROOT_DIR` at it. If none is found, configuration falls back to the
DLL and prints a warning.

Own build (no installer, no admin rights), from a Developer Command Prompt with
Strawberry Perl and NASM on the PATH, in the unpacked official source:

```
perl Configure VC-WIN64A no-shared no-tests no-apps no-docs --prefix=<root> --openssldir=<root>\ssl
nmake build_libs
nmake install_dev
```

Then copy `<root>\lib\libcrypto.lib` to both `<root>\lib\VC\x64\MD\libcrypto_static.lib`
and `<root>\lib\VC\x64\MDd\libcrypto_static.lib` (OpenSSL compiles its static
library with `/MT /Zl`, without a default C runtime, so one build serves the
release and the debug runtime) and configure with `-DOPENSSL_ROOT_DIR=<root>`.
Check the result with `dumpbin /dependents <your>.exe`: no `libcrypto-*.dll`
may be listed.

**Raises the cost of.** Bypassing the signature check by replacing
`libcrypto-3-x64.dll` (or `LicenseManager.dll`) with a forged one whose
`EVP_DigestVerify` always returns 1, which would make every forged license verify
without touching your executable.

**Limitations.** The verification code is then part of your exe and can still be
patched there (see layers 10 and 11); this only removes the trivial drop-in
replacement.

---

## Putting it together — recommended usage
1. **Sign the full payload** including a **node-lock fingerprint** and a
   **validity window** (layers 1, 3, 5).
2. Ship the public key **obfuscated** (layer 2).
3. On the client, call `check()` and gate real functionality through
   **`deriveSecret(publicKey, machineKey, context)`** rather than a bare boolean,
   with the application key wrapped for the customer's machine (layer 10).
4. Enforce the clock with **anti-rollback**: pass a `ClockState` keyed with the
   machine key to `check()` (layer 6).
5. Sprinkle **debugger/timing/checksum** probes and fold them in with
   **`guardToken()`** — from *several* places, never one central function
   (layers 7–9, 11).
6. **Diffuse the reaction**: never fail loudly right where you detected the
   problem. Let a wrong derived value cause a distant, subtle failure instead.

The License Manager Tool (`examples/LicenseManagerTool`) turns steps 3 and 4 and
the optional layers into a per-project **check profile** (Checks page): time
range, hardware binding and its components, clock check (file, registry, TPM
clock), TPM key binding and the online identity. It generates the matching
functions (`checkLicenseFile`, `checkOnline`, `makeClockState`, `deriveSecret`,
...) and issues only licenses the profile allows. Steps 5 and 6 (probes, guard
token, static linking) stay with the application.

## What this library does *not* do
- It cannot stop a determined reverse engineer with unlimited time on hardware
  they control. That is a property of all offline licensing.
- Server-side activation is optional ([OnlineLicensing.md](OnlineLicensing.md)).
  If you can host a server, moving the trust decision online is categorically
  stronger than the offline layers, but it does nothing against a patched binary.
- The anti-tamper probes are Windows-only and best-effort.

# API reference

Namespace `LicenseManager`. Umbrella header: `LicenseManager.h`. Link `LicenseManager_static` ([Getting started](GettingStarted.md)). Errors are returned as `bool`, empty string or result enums; the library does not throw. Failures are logged (never key material).

**Opt-in** marks functions that do nothing unless you use them. Thread notes: the classes hold no global state except where stated; do not modify one `License` object from several threads at once.

## Overview
* [License](#license)
* [LicenseServer](#licenseserver)
* [HardwareId](#hardwareid)
* [AntiTamper](#antitamper)
* [Tpm](#tpm-opt-in)
* [EncryptedConstant](#encryptedconstant)
* [Generated header (LicenseConfig.h)](#generated-header-licenseconfigh)

---
## License
Header `License.h`. One license: signed fields plus the signature. Format: [LicenseFile.md](LicenseFile.md).

### VerificationResult
Result of `check`. Only `valid` means the license may be trusted.

| Value | Meaning |
|---|---|
| `valid` | Signature, TPM key (if required), machine, clock and validity window are fine |
| `invalidSignature` | The signature does not match the signed payload or the public key |
| `wrongMachine` | Node-locked license and the given hardware id differs, or none was given (fail closed). Online: the server has no seat for this machine |
| `notYetValid` | Time is before `validFrom` |
| `expired` | Time is after `validUntil` |
| `clockTampering` | The system clock looks rolled back (clock state, `issuedAt`, time seen by this process, file-time witness) |
| `malformed` | Unknown schema, unparseable dates, damaged TPM fields, or the file could not be loaded |
| `revoked` | Online: license revoked or unknown at the server |
| `tpmRequired` | The license has `TpmPolicy::required` and the TPM could not decrypt its key |

Order of checks: schema, signature, TPM key (`required` only), machine, then (only if `validFrom` or `validUntil` is set) clock and validity window. `License::toString(result)` returns a text such as `"wrong machine"`.

### Construction and data
| Function | Description |
|---|---|
| `License()`, copy constructor, `operator=`, `==`, `!=` | Value semantics |
| `setLicenseData(map)` / `getLicenseData()` | Application specific key/value data (signed) |
| `setName` / `getName` | Display name (signed). Changing it and saving to another path removes the previously loaded file after the new one is written |
| `setHardwareId` / `getHardwareId` / `isNodeLocked()` | Node-lock fingerprint (signed); empty = not bound |
| `getLicenseValidUntil` / `setLicenseValidUntil` | Informational, lease from a server: the license's own end (`validUntil` of a lease is the earlier of license end and lease end). Empty = field absent (older server) or license has no end. Signed, but never used by `check()` |
| `setValidFrom` / `setValidUntil`, getters | ISO date or datetime, UTC; empty = unbounded. A bare `validUntil` ends at 23:59:59 |
| `setLicenseId` / `getLicenseId`, `setNonce` / `getNonce` | Signed schema-3 fields |
| `setIssuedAt` / `getIssuedAt` | UTC issue time; `signLicense` fills it if empty |
| `getWrappedKey()` | Machine-wrapped application key (set it with `wrapAppKey`) |
| `getSchema()` / `setSchema(2, 3 or 4)` | Default 3; other values are ignored; 0 after loading an unusable file. Schema 4 = seats bound to PCs, see below |
| `addSeat(hardwareId, appKeyHex = "", machineKeyHex = "")` | Schema 4 only. Adds a PC (sorted; an existing entry is replaced). The two keys (64 hex each) are both given (the entry gets a wrapped key) or both empty. `false`, nothing changed, on invalid input, other schema, or more than `kMaxSeatEntries` (1000) |
| `removeSeat(hardwareId)` | `false` if the PC is not listed |
| `getSeats()` | `std::vector<SeatEntry>` (`hardwareId`, `wrappedKey`), sorted by hardware id. `getHardwareId()` is `""` in schema 4; `isNodeLocked()` is true when seats exist |

Schema 4 file format and rules: [LicenseFile.md](LicenseFile.md#one-license-for-several-pcs-schema-4). `wrapAppKey` and `wrapAppKeyTpm` return `false` for schema 4 (use `addSeat`).
| `getTpmPolicy()`, `getTpmKeyName()`, `getTpmPublicKeyFingerprint()` | TPM binding fields (opt-in) |

Every setter of a signed field invalidates the signature until `signLicense` runs again.

### Files and strings
| Function | Returns |
|---|---|
| `bool saveToFile(path)` | `false` if the file cannot be written |
| `bool loadFromFile(path)` | `false` if unreadable or not a license (then `check` returns `malformed`) |
| `std::string saveToString()` | Same format as the file |
| `bool loadFromString(text)` | `false` if the text is not a license |

### Checking
```cpp
bool isVerified(const std::string& publicKey) const;
VerificationResult check(publicKey, currentHardwareId = "", nowIso = "") const;
VerificationResult check(publicKey, currentHardwareId, const AntiTamper::ClockState& clockState, nowIso = "") const;
static std::string toString(VerificationResult);
static bool isoToUnix(const std::string& iso, std::int64_t& out, bool endOfDay = false);
```
* `isVerified`: signature only. Does not check machine, dates or clock. Use `check`.
* `check` (3 arguments): signature, machine and window, with the clock check against `issuedAt` and the time seen by this process, but without a persistent store. `nowIso` empty = system clock.
* `check` (clock state): additionally the persistent, authenticated high-water mark in `clockState`. A license with neither `validFrom` nor `validUntil` skips the clock step: no `clockTampering`, nothing is written. **Writes** the clock stores on every call of a dated license.
* `currentHardwareId`: `HardwareId::generate(...)` of the running machine. Empty for a node-locked license gives `wrongMachine`.
* `TpmPolicy::required` licenses run a TPM decryption inside `check` (50-500 ms, see [TPM cost](#cost)).
* `isoToUnix`: `"YYYY-MM-DD[T| ]HH:MM:SS"` or `"YYYY-MM-DD"` (UTC) to Unix seconds; `false` if unparseable.

### Properties
```cpp
bool getBoolProperty(key, bool defaultValue) const;            // "1" / "0"
std::int64_t getIntProperty(key, std::int64_t defaultValue) const;   // decimal; no "+", spaces or junk
std::string getTextProperty(key, defaultValue) const;
```
A missing key or an unparsable value gives the default. Only trust the result after `check` returned `valid`.

### Derived secret
```cpp
std::string deriveSecret(publicKey, machineKeyHex, context) const;
```
Returns `sha256_hex(appKey + "\x1e" + context)`, or `""` unless the signature verifies and the application key can be unwrapped on this machine. Unbound licenses always give `""`. It does **not** check expiry, revocation or the clock: call `check` first. With a TPM binding (opt-in) the TPM-unwrapped key is preferred, with `preferred` the machine-wrapped key is the fallback, with `required` there is no fallback; a TPM decryption costs 50-500 ms, so cache the result.

The overload `deriveSecret(publicKey, context)` is `[[deprecated]]`: it can be computed from the license file alone.

### Product keys
| Function | Description |
|---|---|
| `static std::string generateLicenseId()` | 25 chars of `23456789ABCDEFGHJKLMNPQRSTUVWXYZ`; `""` if the random generator fails |
| `static std::string normalizeLicenseId(text)` | UTF-8 input. Drops `-` and whitespace, upper-cases; returns that if it is a 25-char id, else the text unchanged |
| `static bool isProductKey(text)` | `true` if the text normalizes to a 25-char id |
| `static std::string formatProductKey(id)` | `XXXXX-XXXXX-XXXXX-XXXXX-XXXXX`; anything else unchanged |

### Issuing (vendor side)
Used by the tool; use them directly only when you issue licenses in your own code. Keep private keys out of your application.

| Function | Returns / errors |
|---|---|
| `static std::string generateAppKey()` | 64 hex chars (32 random bytes); `""` on failure. One per product |
| `bool wrapAppKey(appKeyHex, machineKeyHex)` | Encrypts the key for one machine (AES-256-GCM). `false` on malformed input, or while the TPM policy is `required` |
| `bool wrapAppKeyTpm(appKeyHex, tpmKeyName, tpmPublicKeyDer, TpmPolicy)` | Opt-in. RSA-OAEP-SHA256 for the customer's TPM key; policy must be `preferred` or `required`. `false` on invalid input, nothing changes |
| `std::string unwrapAppKey(machineKeyHex) const` | App key as hex; `""` if missing, wrong key or malformed |
| `bool signLicense(privateKeyPem)` | Signs; fills `issuedAt` if empty. `false` for a bad key or schema, or a TPM binding without a hardware id |
| `bool signLicenseFromFile(privateKeyFile)` | As above, key from a file |
| `static std::string generatePrivateKey()` | RSA-2048 PEM |
| `static std::string getPublicKeyFromPrivateKey(pem)` | Public PEM |
| `static std::string signMessage(privateKey, message)` | Base64 signature |
| `static bool savePublicKeyToFile`, `savePrivateKeyToFile`, `loadPublicKeyFromFile`, `loadPrivateKeyFromFile` | `false` on I/O error |

`TpmPolicy` is `none`, `preferred` (the TPM key is preferred by `deriveSecret`, the hardware id stays) or `required` (TPM must also decrypt; no machine-wrapped key).

`License::decryptedStrings()` is internal (obfuscated JSON keys and messages); do not use it.

---
## LicenseServer
Header `LicenseServer.h`. Optional online layer. Windows only (WinHTTP); elsewhere every request with valid arguments ends in `unreachable` (invalid arguments still give `badRequest`). Protocol and server: [OnlineLicensing.md](OnlineLicensing.md).

### Config
| Field | Default | Meaning |
|---|---|---|
| `serverUrl` | | Base URL, no trailing path. `https` required (`http` only for `localhost` / `127.0.0.1`) |
| `licenseId` | | The customer's license key, normalized (`License::normalizeLicenseId`) |
| `publicKey` | | PEM of the key the server signs with |
| `hardwareId` | | `HardwareId::generate(...)` |
| `machineKey` | | `HardwareId::generateMachineKey(...)`; `""` = no wrapped key |
| `leaseFilePath` | | Cache file; `""` = no cache (then every restart needs the server) |
| `clockState` | empty | Rollback state ([AntiTamper](#antitamper)) |
| `renewAfterHours` | 24 | Minimum hours between requests inside one process (monotonic clock). `<= 0` asks every call. The first call of a process always asks |
| `timeoutMs` | 10000 | Per phase, clamped to 1000..120000; the whole call is cut off after twice that |

### Functions
```cpp
static License::VerificationResult checkLease(const Config&, License& lease, Result* serverResult = nullptr);
static Result requestLease(const Config&, License& lease);
struct ReleaseInfo { int left = -1; int limit = -1; std::string nextReleaseAt; };
static Result release(const Config&, ReleaseInfo* info = nullptr);
static Result releaseStatus(const Config&, ReleaseInfo& info);
static void parseReleaseInfo(const std::string& responseBody, ReleaseInfo& info);
static Result acceptLease(const std::string& responseBody, const Config&, const std::string& nonce, License& lease);
static Result mapError(const std::string& responseBody);   // error body -> Result
static std::string toString(Result);
```
* `checkLease`: the call for applications. Loads the cached lease, asks the server when due, saves the new lease, resets the clock state to the server's time (`AntiTamper::setTrustedTime`), then runs `License::check`. Works offline while the cached lease is valid. `serverResult` (optional) receives the result of the request, `skipped` if none was due. After `revoked` / `unknownLicense` / `noSeats` / `expired` the cached lease file is deleted; the returned check result is `revoked` / `revoked` / `wrongMachine` / `expired`. With any other failure, the check result of the cached lease is returned. Thread-safe for the request timing; it **blocks** during the request.
* `requestLease`: one request and verification; the lease is not saved. Blocks.
* `release`: **optional**; your application decides whether to offer a "Release this PC" button. Frees this machine's seat; on `ok` deletes the cached lease file. Blocks. The server allows a limited number of releases per license in a rolling 30 days (example server: 3, `MAX_RELEASES_PER_30_DAYS`); beyond that the result is `tooManyReleases`. `info` (optional) receives the counters from the reply, also with `tooManyReleases`.
* `releaseStatus`: asks the server how many releases are left without releasing anything (`POST /v1/status`). Needs no seat or cached lease. Blocks. Results: `ok`, `unreachable`, `badRequest`, `unknownLicense`, `revoked`, `expired`.
* `ReleaseInfo`: `left` = releases still allowed, `limit` = releases per 30 days, `nextReleaseAt` = ISO time (UTC) when the next release is possible, only set when `left == 0`. `-1` (empty string) means the server did not send the value (older server): do not show a count then.
* `parseReleaseInfo`: reads the three fields from a reply body. For tests and custom transports.
* Generated header (online mode) wraps both: `AppLicense::releaseStatus(key, leasePath, clockPath, info)` and `AppLicense::releaseSeat(key, leasePath, clockPath, &info)`. Both, like `checkOnline`, take a trailing `bool noLog = false`.
* `acceptLease`: validates an answer body against what was requested (signature, license id, hardware id, nonce, `validUntil`). For tests and custom transports.

### Result
| Value | Meaning |
|---|---|
| `ok` | Lease received and verified / seat released |
| `skipped` | No request was due (cached lease is fresh) |
| `unreachable` | No connection, timeout, TLS failure, or an HTTP error without a known error code |
| `badResponse` | The answer is not a valid lease for this request (wrong signature, license id, hardware id or nonce, no `validUntil`) |
| `badRequest` | Invalid arguments (for example URL not https) or `400` from the server |
| `unknownLicense` | The server does not know the license id |
| `revoked` | License revoked |
| `expired` | Entitlement ended |
| `noSeats` | All seats are used by other machines, or this machine holds none |
| `notListed` | The license has a PC list and this machine is not on it (server answer `no_seats` with `reason: not_listed`). `checkLease` treats it like `noSeats` (cached lease deleted, `wrongMachine`). Older servers send plain `noSeats` |
| `notActivated` | `release`: this machine has no seat |
| `tooManyReleases` | `release`: limit reached (example server: 3 per 30 days); `ReleaseInfo::nextReleaseAt` says when the next release is possible |

---
## HardwareId
Header `HardwareId.h`. Machine fingerprint from selected components. Windows implementation; unavailable components are skipped.

### Components
`None`, `VolumeSerial`, `MachineGuid`, `ComputerName`, `MacAddress`, `CpuInfo`, `BiosInfo`, `UserName`, `SystemUuid`, `DiskSerial`. Presets: `Default` = `VolumeSerial | MachineGuid | CpuInfo | SystemUuid | DiskSerial`; `All` = the first seven (not `SystemUuid`, `DiskSerial`). Trade-offs of each are in the header. Choose components and a salt once: a change gives every machine a new id.

### Functions
| Function | Returns |
|---|---|
| `getComponent(Component)` | Raw value, `""` if unavailable |
| `isPlaceholderValue(value)` | `true` for empty, all-zero, all-FF and vendor placeholders |
| `componentList(mask)` | Ordered list of components |
| `generate(mask = Default, salt = "")` | Hex SHA-256 fingerprint; `""` if none of the components is available |
| `generateMachineKey(mask, salt)` | 64 hex chars, secret key material for `wrapAppKey`. Never store it in a license; `""` if none available |
| `matches(expected, mask, salt)` | Exact compare with `generate` |
| `availableComponentCount(mask)` | How many components are readable |
| `generatePerComponent(mask, salt)`, `countMatching(a, b)` | One hash per component (an unavailable component gives an empty string) and a count of equal, non-empty ones; you apply your own threshold K of N. Only a helper for your own stored data: a license stores one combined hash, so these cannot loosen the check of a signed license |

### Request codes
```cpp
static std::string makeLicenseRequest(mask = Default, salt = "");
static std::string makeLicenseRequestTpm(mask = Default, salt = "");   // opt-in
static bool parseLicenseRequest(text, hardwareId, machineKey, RequestError* err = nullptr, std::uint32_t* components = nullptr);
static bool parseLicenseRequest(text, hardwareId, machineKey, tpmKeyName, tpmPublicKeyDer, RequestError* err = nullptr, std::uint32_t* components = nullptr);
enum class RequestError { None, Malformed, Checksum };
```
* `makeLicenseRequest`: `LMREQ1:<base64url>.<8 hex check>` for this machine; `""` if no component is available. Customer side.
* `makeLicenseRequestTpm`: opt-in; also carries the key of a user-scope, non-exportable TPM key, created on first use (can take seconds). Falls back to the `LMREQ1` code without a TPM or when the key cannot be created.
* `parseLicenseRequest`: vendor side, untrusted text. Accepts `LMREQ1`, `LMREQ2` and a bare 64-char hardware id (machine key then empty). Whitespace is ignored. The checksum is verified before decoding (required for `LMREQ2`). Returns `false` and clears all outputs on failure; `err` tells a checksum mismatch (typo) from a malformed code. `components` gets the mask the customer used (0 if absent).
* Online id (schema 4 seats): `makeLicenseRequest(mask, salt, onlineComponents)` and `makeLicenseRequestTpm(mask, salt, onlineComponents)` add `o` (online hardware id) and `om` (online mask) to the code, only when `onlineComponents` is not 0 and differs from `mask`. `parseLicenseRequest(text, HardwareId::LicenseRequest& out, err = nullptr)` returns everything in one struct (`hardwareId`, `machineKey`, `tpmKeyName`, `tpmPublicKeyDer`, `components`, `onlineHardwareId`, `onlineComponents`); without `o`/`om` the online values equal `hardwareId` / `components`. `o` without `om` or the reverse is `Malformed`.

---
## AntiTamper
Header `AntiTamper.h`. Best-effort protections, not unbreakable. Call from several places.

| Function | Description |
|---|---|
| `isDebuggerPresent()` | `true` if a user-mode debugger is attached (Windows) |
| `isSingleStepped(thresholdMicroseconds = 50000)` | `true` if a trivial loop took longer than the budget |
| `checksumRange(begin, size)` | FNV-1a checksum of a memory range |
| `guardToken(seed, context)` | `hash(seed | context)`; deliberately different under a debugger. Use as a key or seed, not in an `if` |
| `nowUnix()` | Current time, Unix seconds UTC |
| `checkClock(state, nowUnix, floorUnix = 0, effectiveUnix* = nullptr)` | Checks against the stored mark and records the new mark. `ok`, `rolledBack` (more than `clockToleranceSeconds` = 24 h back; nothing lowered) or `tampered` (a store exists but holds no valid record; nothing written) |
| `fileTimeAhead(state, nowUnix)` | `true` if the file store's modification time is more than 24 h ahead of `nowUnix` |
| `setTrustedTime(state, unix)` | Overwrites the mark with a trusted time (server answer); may lower it |
| `checkAndRecordTime(path, key, nowUnix)` | Wrapper: `checkClock({path, "", key}, now) == ok` |
| `tpmClockFloor(...)`, `tpmMustFailClosed(...)` | Pure helpers of the TPM clock; `tpmClockSlackPercent = 3` |

### ClockState
| Field | Meaning |
|---|---|
| `filePath` | File store; `""` = none |
| `registryPath` | Key path under `HKCU` (Windows); `""` = none |
| `key` | HMAC secret, for example `HardwareId::generateMachineKey()` |
| `useTpmClock` | **Opt-in.** Also anchors the mark to the TPM 2.0 clock. Once a TPM record (`LMC2`) exists and the TPM cannot be read, the check fails closed (`rolledBack`). Older library versions read an `LMC2` record as `tampered` |

Details: [Hardening, layer 6](Hardening.md#6-anti-rollback-clock-check).

---
## Tpm (opt-in)
Header `Tpm.h`. TPM 2.0 through Windows TBS / CNG. On other platforms or without a TPM the TPM functions return `false` / `""`. You rarely call these directly: `ClockState::useTpmClock` and the `TpmPolicy` of a license use them.

| Function | Description |
|---|---|
| `isAvailable()` | A TPM 2.0 is reachable |
| `readClock(clockMs, resetCount)` | TPM2_ReadClock (the clock functions only read); `false` if unreadable. Key binding (`ensureKey`, `decrypt`, `deleteKey`) creates and uses a user-scope key |
| `readId(id[16])` | 16-byte TPM identity from the persistent EK; `false` if not provisioned |
| `isValidKeyName(name)` | `[A-Za-z0-9_-]{1,64}` |
| `isValidPublicKey(der)` | One DER SubjectPublicKeyInfo of an RSA-2048 key (e = 65537), no trailing bytes. Plain OpenSSL, works everywhere |
| `ensureKey(name)` | Opens or creates the user-scope, non-exportable key; returns its DER public key, `""` on failure. Creating can take seconds |
| `deleteKey(name)` | `true` if the key is gone afterwards |
| `decrypt(name, ct, pt)` | RSA-OAEP-SHA256 inside the TPM; never creates the key; `false` on failure. Wipe `pt` after use |

### Cost
A TPM decryption takes about 50-500 ms. It runs in `check` of a `TpmPolicy::required` license and in `deriveSecret` of a TPM-bound license. Do not call them on the UI thread repeatedly; cache the result.

---
## EncryptedConstant
Header `EncryptedConstant.h`. Compile-time XOR obfuscation of constant strings (public key, server URL) so they do not show up in a `strings` search. It is obfuscation, not encryption.

```cpp
static constexpr auto enc = LicenseManager::EncryptedConstant::encrypt_string("secret text");
std::string plain = LicenseManager::EncryptedConstant::decrypt_string(enc);
```
* `encrypt_string(const char(&)[N])` returns `std::array<char, N - 1 + randKeyLen>`; the 5-byte key (`randKeyLen`, derived from `__TIME__`, so at most one key per second of build time) is stored at the end. Use it in a `constexpr` context inside a function, as the generated header does.
* `decrypt_string(array)` returns the plain `std::string`.

---
## Generated header (LicenseConfig.h)
The tool's Code page writes `LicenseConfig.h` in a namespace you name (default `AppLicense`). It contains public data only. Which functions exist depends on the project's [check profile](../examples/LicenseManagerTool/README.md); the offline functions (`offlinePublicKey`, `checkLicenseFile`) exist only for projects with offline mode, the online ones (`serverUrl`, `serverPublicKey`, `makeServerConfig`, `checkOnline`) only for projects with online mode; a project can have both. Fixtures with real output: `unittests/ExampleTest/tests/fixtures/`.

| Function | Description |
|---|---|
| `constexpr std::uint32_t hardwareComponents`, `std::string hardwareSalt()` | Components and salt of the hardware id. Do not change after issuing licenses |
| `constexpr std::uint32_t onlineComponents` | Components of the identity sent to the server |
| `std::string offlinePublicKey()`, `serverPublicKey()`, `serverUrl()` | Obfuscated public data, decrypted at runtime |
| `std::string makeMachineId()`, `makeMachineKey()` | `HardwareId::generate` / `generateMachineKey` with the project's settings |
| `std::string makeLicenseRequest()` | Request code of this PC for the customer to send (`LMREQ2` with a TPM key if the profile has TPM binding). `""` if no component is available |
| `std::string normalizeLicenseId(text)`, `bool isProductKey(text)` | Wrappers of the `License` functions |
| `AntiTamper::ClockState makeClockState(clockStatePath)` | File store with the machine key as secret (the salt if no component is available) |
| `VerificationResult checkLicenseFile(path, License& license, clockStatePath)` | Loads and checks an offline license file with the clock check. Returns `malformed` if the file cannot be loaded. Depending on the profile it also requires a bound machine, an end date and a TPM key, and returns a failure result when the license lacks one. Call it only after a path is known; it writes the clock state |
| `LicenseServer::Config makeServerConfig(licenseId, leasePath, clockStatePath, bool noLog = false)` | Settings for `LicenseServer` with the project's data. `noLog` = `Config::noLog` (server request log omits the hardware id) |
| `VerificationResult checkOnline(licenseId, leasePath, clockStatePath, License& lease, LicenseServer::Result* serverResult = nullptr, bool noLog = false)` | Normalizes the typed key and runs `LicenseServer::checkLease`. Blocks during the request. `lease` is filled with the current lease |
| `std::string deriveSecret(license, context)` | `license.deriveSecret(...)` with the project's keys (tries the offline key, then the server key). `""` unless the license is bound and the application key can be unwrapped. Does not check expiry or revocation: call the check function first |
| `<type> <property>(const License&)` | One typed read function per property of the Properties page: `bool`, `long long` or `std::string`, that returns `false`, `0` or `""` when the license has no value for the key (a license stores only enabled values; the property default only prefills the tool's editor). Names are camelCase of the key (`edition.pro` -> `editionPro`); a name that is a keyword or macro gets a trailing `_`. Retired properties are `[[deprecated]]` |

The functions are `inline` / `static inline` and free of private data (no private key, application key or license id).

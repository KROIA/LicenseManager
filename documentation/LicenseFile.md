# License file

## Overview
* [Description](#description)
* [File structure](#file-structure)
* [License creation](#license-creation)
* [Validation check](#validation-check)
* [License data check](#license-data-check)

## Description
The license file contains the informations about the license.<br>
The data can be customized depending on the needs of your licensing model.<br>
For license validation, the signature of the license data is also contained in the file.

## File structure
The license is stored in json format. New licenses use **schema 3**.
* **payload:** Base64 of the UTF-8 payload JSON (see below). Decode it to read the fields.
* **signature:** Single-line base64 RSASSA-PKCS1-v1_5 / SHA-256 signature over the decoded payload bytes exactly as stored. Generated using the [License Management Tool](../examples/LicenseManagerTool/README.md).
* **libraryInfo:** Documents the LicenseManager library version.

Payload keys (all signed, so editing any of them invalidates the license):
* **schema:** `3`.
* **licenseId:** Identifies the license.
* **name:** License display name.
* **licenseData:** Stores the application specific license informations.
* **hardwareId:** Node-lock fingerprint (empty = not bound to a machine).
* **validFrom / validUntil:** ISO-8601 validity window (empty = unbounded). A date-only `validFrom` starts at `00:00:00` UTC; a date-only `validUntil` is inclusive and ends at `23:59:59` UTC of that day (`2026-12-31` is valid through all of 2026-12-31).
* **issuedAt:** UTC `YYYY-MM-DDTHH:MM:SS`. Set by the first `signLicense()` and kept when re-signing.
* **nonce:** Only used by online-issued licenses, empty otherwise.
* **licenseValidUntil:** Optional, only in leases from a server. The license's own end (`""` = none); `validUntil` of a lease is the earlier of this and the lease end. Informational: not evaluated by `check()`. Absent in files from older servers.
* **wrappedKey:** Application key encrypted for one machine (empty if unused). See [Hardening, layer 10](Hardening.md#10-derived-secret-non-boolean-verification--the-key-technique).
* **tpmPolicy, tpmKey, tpmPub, tpmWrapped, tpmCommit:** Optional TPM key binding (opt-in, see [Hardening, TPM key binding](Hardening.md#tpm-key-binding-opt-in)). Written only when the license is bound to a TPM key, otherwise all five are absent and the payload is byte-identical to one without TPM support. They are all-or-nothing, and they **add** to the node lock (`hardwareId` must be set; keys are not attested, so the TPM never replaces the hardware id check):
  * `tpmPolicy`: `"preferred"` (the hardware id is compared; the TPM-unwrapped key is preferred by `deriveSecret`) or `"required"` (the TPM must also decrypt the key; the license has no `wrappedKey`).
  * `tpmKey`: name of the customer's TPM key (`[A-Za-z0-9_-]{1,64}`).
  * `tpmPub`: SHA-256 (64 lowercase hex) of the DER SubjectPublicKeyInfo of that key.
  * `tpmWrapped`: base64 of `appKey || r` (r = 16 random bytes per license) encrypted with RSA-OAEP-SHA256 (MGF1-SHA256, empty label) for that key, exactly 256 bytes.
  * `tpmCommit`: SHA-256 hex of `"LMTPM2\x1e" || r || appKey` (raw bytes). The library accepts a TPM decryption only if its result matches this value.

  A file with an unknown `tpmPolicy`, a missing or malformed one of the other four, an empty `hardwareId`, or a `required` license that also has `wrappedKey` is `malformed` (fail closed). Library versions without TPM support ignore these fields and check the hardware id, so they never accept more than before.

Because the signature covers the stored payload bytes, verification does not
re-serialize anything, and another tool can issue licenses without reproducing
Qt's JSON output.

```
{
    "libraryInfo": {
        "version": "00.00.0000"
    },
    "payload": "eyJzY2hlbWEiOjMsImxpY2Vuc2VJZCI6Ii4uLiIs...",
    "signature": "QlrjbbBULuuCBLQeXlZhcRTfGPuyU84RgVm/FeEi7Ke4Ie6Hy0YI2Bl8PIH6iilcIuCA4IABRzWoszWkY76QzV6FQC5UmAHshH+u8jLnTqIbixA6Q5m/fpTHnC1IWlVz..."
}
```

Decoded `payload`:
```
{
    "schema": 3,
    "licenseId": "...",
    "name": "",
    "licenseData": { "expiryDate": "2025-01-01", "name": "John Doe" },
    "hardwareId": "9f2c…",
    "validFrom": "2025-01-01",
    "validUntil": "2026-12-31",
    "issuedAt": "2025-01-01T12:00:00",
    "nonce": "",
    "wrappedKey": ""
}
```

### One license for several PCs (schema 4)
Schema 4 binds one license file to a list of named PCs (for example a school). It is used only when you ask for it (`setSchema(4)`, or "Bind seats to PCs" in the tool). Instead of `hardwareId` and `wrappedKey` the signed payload holds `seats`:
```
"schema": 4,
"seats": [ { "h": "<hardware id, 64 lowercase hex>", "k": "" }, { "h": "...", "k": "<base64 wrapped key>" } ]
```
* `h`: hardware id of one PC. `k`: empty, or the base64 AES-256-GCM wrap of the application key under that PC's machine key (one wrap per PC, same scheme as `wrappedKey`).
* 1..1000 entries, sorted strictly ascending by `h` (no duplicates). `addSeat` keeps the order.
* `hardwareId`, `wrappedKey` and all `tpm*` fields must be absent. Schema 4 has no TPM binding.
* Loading is strict: any violation makes the file `malformed`. A PC that is not listed gets `wrongMachine`; the list is not secret, every holder of the file can read all hardware ids.
* Libraries without schema 4 support reject the file as `malformed`.
* API: `setSchema(4)`, `addSeat(hardwareId, appKeyHex = "", machineKeyHex = "")`, `removeSeat(hardwareId)`, `getSeats()`; see [API](API.md#construction-and-data).

### Older files (schema 2)
Schema-2 files (fields in clear text, signature over a canonical re-serialization)
still load and verify. `License::getSchema()` returns the loaded schema. Call
`setSchema(2)` before `signLicense()` to produce the old format for applications
that ship an older library version. Signatures with line breaks every 64
characters (older versions) still verify.

### Modifying a license
Every setter of a signed field invalidates a loaded or signed license until
`signLicense()` is called again.

### Strings instead of files
`saveToString()` / `loadFromString()` use the same format as the file functions.
`loadFromString()` returns false for text that is not a license; `check()` then
returns `malformed`.
## License creation
The license is generated using an external tool. For example you can use the [License Management Tool](../examples/LicenseManagerTool/README.md).<br>
You can implement the same functionality using this example code.

```c++
// Do not share/store/hardcode the private key in your application!
std::string privateKey = LicenseManager::License::generatePrivateKey();

// The public key will be hardcoded in the application that uses the validation
std::string publicKey = LicenseManager::License::getPublicKeyFromPrivateKey(s_privateKey);

std::map<std::string, std::string> licenseData;
licenseData["name"]       = "John Doe";
licenseData["expiryDate"] = "2025-01-01";

// Create the license
LicenseManager::License license;

// Set the license data
license.setLicenseData(licenseData);
license.setLicenseId("customer-0001");

// Optional: bind to a machine and wrap the application key for it.
// The customer must send BOTH values: the hardware id and the machine key.
// license.setHardwareId(customerHardwareId);
// license.wrapAppKey(appKeyHex, customerMachineKeyHex);   // appKeyHex = License::generateAppKey(), once per product

// Sign the license using the private key
license.signLicense(privateKey);

license.saveToFile("license.lic");
```


## Validation check
To validate if a license was modified, the **public key** and the **signature** is needed.<br>
The public key is stored in the application and the signature is stored in the license file.<br>

```c++
	// Use an binary encrypted public key
	constexpr auto encryptedPublicKey = LicenseManager::EncryptedConstant::encrypt_string(
		"-----BEGIN PUBLIC KEY-----\n"
		"MIIBIjANBgkqhkiG9w0BAQEFAAOCAQ8AMIIBCgKCAQEA1o/tXYhx89lPvwDgePsp\n"
		"6kNyMpUdnZqsrr+9lzbCQ4EVtCjIpbv+sKP5sZ6REi9/dshH4xV/Gbh4RhbdwrC9\n"
		"EtlIuss4zagfpYnuRFIrVDIMV5VDmyU0WOzC75XAa/65z8iXSj8aZCCsq0FJ9y6y\n"
		"5s4VO/wfuZ+DjCB10KGijzXjcxnULKZdhSILq1srTUzw433c+fag3A+l7hrHNaKO\n"
		"rbOX9MrjTuoqNt4qNsIw97NP+Ptu+of4Dl0S89II+fXxATBJLbSKMOlOt4d20YOb\n"
		"SZetkHpCNRNjejBMuO9k5+Uec1v/Ukjolwr3OzkxnBEpxtIm2fwKRP++LPxk4B42\n"
		"RQIDAQAB\n"
		"-----END PUBLIC KEY-----\n");

	LicenseManager::License license;

	// Load the license from file
	license.loadFromFile("license.lic");

	// Use the decrypt function to get the public key
	std::string decryptedPublicKey = LicenseManager::EncryptedConstant::decrypt_string(encryptedPublicKey);

	// Verify the license
	if (license.isVerified(decryptedPublicKey))
	{
		// Readout the license data
	}
	else
	{
		// The license is not verified
		// The license data can't be trusted
		// In this example code, the license is not verified because the public key is not the same as the one used to sign the license
	}
```

A license without `validFrom` and `validUntil` is not time dependent: `check()` skips the clock step completely (no `clockTampering`, nothing written to the clock store).

## License data check
**The validation check does not check if the user is permitted to use the software!**<br>
You have to implement the code that checks the license data, for example the expiryDate.

```c++
// Verify the license
if (license.isVerified(decryptedPublicKey))
{
	// The license data can be trusted

	// Get the license data
	std::map<std::string, std::string> licenseData = license.getLicenseData();
	
	// Check the license data and take appropriate action
	// ...
    const auto& dateIt = licenseData.find("expiryDate");
    if (dateIt != licenseData.end())
    {
        std::string date = dateIt->second;
        if (date > "ThisDate")
        {
            // License expired...
        }
    }
}
```

## Typed properties, product keys, license requests

```cpp
using namespace LicenseManager;
bool pro      = lic.getBoolProperty("edition.pro", false);   // "1" / "0", anything else -> default
int64_t seats = lic.getIntProperty("seats", 1);              // decimal int64; "+5", " 5", "5a", overflow -> default
std::string s = lic.getTextProperty("label", "");

std::string id = License::generateLicenseId();               // 25 chars of 23456789ABCDEFGHJKLMNPQRSTUVWXYZ
std::string shown = License::formatProductKey(id);           // XXXXX-XXXXX-XXXXX-XXXXX-XXXXX
bool ok = License::isProductKey(typed);                      // typed text normalizes to a 25 char id
std::string use = License::normalizeLicenseId(typed);        // drops '-' and whitespace, upper-cases; else unchanged

std::string req = HardwareId::makeLicenseRequest(components, salt);   // "LMREQ1:<base64url>.<checksum>" for the vendor
std::string hw, mk;
bool parsed = HardwareId::parseLicenseRequest(req, hw, mk);           // vendor side; bare hardware id: mk empty

// Opt-in TPM key binding (LMREQ2, see Hardening.md): the request also carries a TPM key.
std::string req2 = HardwareId::makeLicenseRequestTpm(components, salt);   // "LMREQ2:..." (LMREQ1 without a TPM)
std::string keyName, keyDer;
HardwareId::parseLicenseRequest(req2, hw, mk, keyName, keyDer);           // vendor side (also parses LMREQ1)
license.wrapAppKeyTpm(appKey, keyName, keyDer, License::TpmPolicy::preferred);   // or required
```

Text passed to the product key functions must be UTF-8 (e.g. `QString::toStdString()`); other encodings count as not a key. `generateLicenseId()` and `generateAppKey()` return an empty string if the random generator fails.

The product key functions give the same results as `server/cloudflare/scripts/license.mjs` (shared examples in the unit tests).

## Request code formats

* `LMREQ1:` + base64url (no padding) of `{"h":"<hardwareId>","k":"<machineKey>","m":<component mask>}` (h, k: 64 lowercase hex) + check suffix; at most 512 characters before the suffix. Codes of older library versions have no `m` and no suffix and are still accepted (mask reads as 0).
* Check suffix: `.` + the first 8 hex chars (case-insensitive) of SHA-256(`"LMREQCHK1\x1e"` + the code text before the dot). `parseLicenseRequest` verifies it before decoding; a mismatch fails with `HardwareId::RequestError::Checksum` (typo / mis-copied code), anything else with `Malformed`. Surrounding whitespace and line breaks are ignored.
* `LMREQ2:` + base64url (no padding) of `{"h":..,"k":..,"n":"<TPM key name>","t":"<base64url DER SubjectPublicKeyInfo>","m":<component mask>}` + check suffix (required here); at most 1024 characters before the suffix. `n` matches `[A-Za-z0-9_-]{1,64}`, `t` is exactly one RSA-2048 key (e = 65537, odd modulus) with no trailing bytes. Anything else is rejected. The key name is `"LM-" + first 32 hex of SHA-256("LMTPMKEY1\x1e" + salt)`, so every application (salt) has its own key.
* Both codes may carry `"o":"<online hardware id, 64 lowercase hex>","om":<online component mask>`, written only when the online mask differs from the offline mask `m` (and is not 0). Both keys or neither, otherwise `Malformed`. The check suffix is calculated as before. Without `o`/`om` the online id equals `h`. A PC bound by a schema 4 file uses `h` offline; the online server identifies it by `o`.

#pragma once
#include "LicenseManager_base.h"
#include <string>
#include <map>
#include <vector>
#include "EncryptedConstant.h"
#include "AntiTamper.h"


namespace LicenseManager
{
	class LICENSE_MANAGER_API License
	{
	public:
		// Result of a full license check. Only `valid` means the license may be
		// trusted; every other value is a distinct failure reason.
		enum class VerificationResult
		{
			valid = 0,
			invalidSignature,   // signature does not match the signed payload
			wrongMachine,       // node-locked license, running on another machine
			notYetValid,        // current time is before validFrom
			expired,            // current time is after validUntil
			clockTampering,     // system clock appears to have been rolled back
			malformed,          // required fields missing / unparseable
			revoked,            // license server: license revoked or unknown (see LicenseServer)
			tpmRequired         // license needs its TPM key (tpmPolicy required), not usable here
		};

		// Opt-in TPM key binding (LM-29). preferred: the TPM key replaces the hardware id compare
		// when it works, the hardware id stays the fallback. required: only the TPM key counts.
		enum class TpmPolicy { none, preferred, required };

		License();
		License(const License& other);

		~License();

		License& operator=(const License& other);
		bool operator==(const License& other) const;
		bool operator!=(const License& other) const;

		void setLicenseData(const std::map<std::string, std::string>& licenseData)
		{
			m_signedPayload.clear();
			m_licenseData = licenseData;
		}
		const std::map<std::string, std::string>& getLicenseData() const
		{
			return m_licenseData;
		}

		void setSignature(const std::string& signature)
		{
			m_signature = signature;
		}
		const std::string &getSignature() const
		{
			return m_signature;
		}

		void setName(const std::string& name)
		{
			m_signedPayload.clear();
			m_nameChangedSinceLastSave = true;
			m_name = name;
		}
		const std::string& getName() const
		{
			return m_name;
		}

		// --- Node-locking -----------------------------------------------------
		// Bind the license to a machine fingerprint (see HardwareId). An empty
		// value means the license is not node-locked. The value is part of the
		// signed payload, so it cannot be edited without invalidating the license.
		void setHardwareId(const std::string& hardwareId)
		{
			m_signedPayload.clear();
			m_hardwareId = hardwareId;
		}
		// "" for schema 4 (see getSeats()).
		const std::string& getHardwareId() const;
		// Schema 4: true when seats exist.
		bool isNodeLocked() const
		{
			return m_schema == 4 ? !m_seats.empty() : !m_hardwareId.empty();
		}

		// --- Schema 4: seats bound to PCs (LM-53) -----------------------------
		// One entry per allowed PC. hardwareId is 64 lowercase hex; wrappedKey is "" or the 60 byte
		// AES-GCM wrap (base64) of the application key under that PC's machine key.
		struct SeatEntry
		{
			std::string hardwareId;
			std::string wrappedKey;
			bool operator==(const SeatEntry& o) const { return hardwareId == o.hardwareId && wrappedKey == o.wrappedKey; }
		};
		static constexpr size_t kMaxSeatEntries = 1000;
		// Adds a PC (schema 4 only; keeps the list sorted by hardwareId, an existing entry is replaced).
		// appKeyHex (64 hex) and machineKeyHex (64 hex) are both given (the entry gets a wrapped key) or both empty.
		// false on invalid input, other schema, or more than kMaxSeatEntries entries (nothing changes).
		bool addSeat(const std::string& hardwareId, const std::string& appKeyHex = std::string(),
					 const std::string& machineKeyHex = std::string());
		// false if the PC is not in the list.
		bool removeSeat(const std::string& hardwareId);
		const std::vector<SeatEntry>& getSeats() const
		{
			return m_seats;
		}

		// --- Validity window --------------------------------------------------
		// ISO-8601 date ("YYYY-MM-DD") or datetime strings. Empty means unbounded.
		// Both bounds are part of the signed payload.
		void setValidFrom(const std::string& iso)
		{
			m_signedPayload.clear();
			m_validFrom = iso;
		}
		const std::string& getValidFrom() const
		{
			return m_validFrom;
		}
		void setValidUntil(const std::string& iso)
		{
			m_signedPayload.clear();
			m_validUntil = iso;
		}
		const std::string& getValidUntil() const
		{
			return m_validUntil;
		}

		// Informational (schema 3 leases from the server): the license's own end, "" = absent or no end.
		// validUntil of a lease is min(license end, lease end); this is the license end. Never used by check().
		void setLicenseValidUntil(const std::string& iso)
		{
			m_signedPayload.clear();
			m_licenseValidUntil = iso;
		}
		const std::string& getLicenseValidUntil() const
		{
			return m_licenseValidUntil;
		}

		// --- Schema 3 fields (all part of the signed payload) -----------------
		void setLicenseId(const std::string& id)
		{
			m_signedPayload.clear();
			m_licenseId = id;
		}
		const std::string& getLicenseId() const
		{
			return m_licenseId;
		}
		// Time of issue, UTC ISO string. signLicense() fills it if it is empty.
		void setIssuedAt(const std::string& iso)
		{
			m_signedPayload.clear();
			m_issuedAt = iso;
		}
		const std::string& getIssuedAt() const
		{
			return m_issuedAt;
		}
		void setNonce(const std::string& nonce)
		{
			m_signedPayload.clear();
			m_nonce = nonce;
		}
		const std::string& getNonce() const
		{
			return m_nonce;
		}
		// Application key encrypted for one machine, base64(IV | ciphertext | tag).
		// Set it through wrapAppKey().
		// "" for schema 4 (the wrapped keys are in getSeats()).
		const std::string& getWrappedKey() const;

		// File format: 3 (default, opaque signed payload), 4 (seats bound to PCs, same envelope) or 2
		// (legacy canonical JSON). Other values are ignored. 0 after loading an unusable file.
		// Schema 4 never carries hardwareId, wrappedKey or TPM fields; schema 4 is never a lease.
		int getSchema() const
		{
			return m_schema;
		}
		void setSchema(int schema)
		{
			if (schema < 2 || schema > 4)
				return;
			m_signedPayload.clear();
			m_schema = schema;
		}

		// Writes the license (JSON) to filePath, overwriting it. false if the file cannot be
		// written. If the name was changed since the last save/load and the license was loaded
		// from another path, that old file is removed after the new one is written.
		bool saveToFile(const std::string& filePath) const;
		// false if the file cannot be read or is not a license. Does NOT verify the signature.
		bool loadFromFile(const std::string& filePath);
		// Same format as the file, as a string.
		std::string saveToString() const;
		// Replaces all fields. false if text is not a JSON object or a schema 3 payload is
		// invalid (the license is then left empty). true does not mean the license is
		// genuine: call check() afterwards. Malformed TPM fields are only rejected by check().
		bool loadFromString(const std::string& text);

		// Signature-only verification (kept for backwards compatibility). false if no
		// license is loaded or the signature does not match. Prefer
		// check(), which also enforces node-locking and the validity window.
		bool isVerified(const std::string &publicKey) const;

		// Full verification: signature + node-lock + validity window.
		//   currentHardwareId : fingerprint of the running machine. If empty and
		//                       the license is node-locked, the result is
		//                       wrongMachine (fail closed).
		//   nowIso            : current time as an ISO string. If empty the system
		//                       clock is used.
		VerificationResult check(const std::string& publicKey,
								 const std::string& currentHardwareId = std::string(),
								 const std::string& nowIso = std::string()) const;

		// Same as above plus clock rollback protection: the time is checked against
		// the authenticated high-water mark in clockState, the license's issuedAt
		// (schema 3) and, when nowIso is empty, the time already seen by this
		// process. Returns clockTampering on a rollback / tampered state; expiry
		// uses the clamped time. With an empty ClockState only the last two apply
		// (this is what the three-argument overload does).
		// A license without validFrom and validUntil skips the clock step entirely
		// (no clockTampering, nothing written to the clock store).
		VerificationResult check(const std::string& publicKey,
								 const std::string& currentHardwareId,
								 const AntiTamper::ClockState& clockState,
								 const std::string& nowIso = std::string()) const;

		// Human-readable name of a VerificationResult (for logging/UI).
		static std::string toString(VerificationResult result);

		// "YYYY-MM-DD[T| ]HH:MM:SS" or "YYYY-MM-DD" (UTC) to Unix seconds. false if unparseable.
		// A bare date is 00:00:00, or 23:59:59 with endOfDay (how validUntil is read).
		static bool isoToUnix(const std::string& iso, std::int64_t& out, bool endOfDay = false);

		// Anti-patch primitive: returns a value cryptographically derived from the
		// *verified* license (a hash over the signature and `context`). Returns an
		// empty string when the signature does not verify. Use the result as a key
		// or seed for something the application genuinely needs (decrypting a
		// resource, enabling a feature), so that skipping the check by patching a
		// branch does not yield the correct value.
		[[deprecated("computable from the license file alone; use the overload that takes the machine key")]]
		std::string deriveSecret(const std::string& publicKey, const std::string& context) const;

		// Like above, but the value also depends on the application key that is
		// wrapped for this machine. Returns "" unless the signature verifies and
		// the wrapped key can be unwrapped with machineKeyHex
		// (see HardwareId::generateMachineKey). Result: sha256_hex(appKey + "\x1e" + context).
		std::string deriveSecret(const std::string& publicKey, const std::string& machineKeyHex,
								 const std::string& context) const;

		// Typed reads of licenseData (encoding: bool "1"/"0", int decimal signed 64 bit, text as is).
		// Missing property or unparsable value -> defaultValue. Int: no sign "+", no spaces, no junk.
		bool getBoolProperty(const std::string& key, bool defaultValue) const;
		std::int64_t getIntProperty(const std::string& key, std::int64_t defaultValue) const;
		std::string getTextProperty(const std::string& key, const std::string& defaultValue) const;

		// Product key / license id (25 chars of 23456789ABCDEFGHJKLMNPQRSTUVWXYZ). Same rules as
		// generateLicenseId / normalizeLicenseId / groupLicenseId in server/cloudflare/scripts/license.mjs.
		// Returns "" if the random generator fails.
		static std::string generateLicenseId();
		// Input must be UTF-8 (e.g. QString::toStdString()); other encodings count as not a key.
		// Drops '-' and whitespace, upper-cases; returns that if it is a 25 char id, else text unchanged.
		static std::string normalizeLicenseId(const std::string& text);
		static bool isProductKey(const std::string& text);
		// 25 char id -> "XXXXX-XXXXX-XXXXX-XXXXX-XXXXX"; anything else unchanged.
		static std::string formatProductKey(const std::string& id);

		// 32 random bytes as 64 lowercase hex chars; "" if the random generator fails.
		static std::string generateAppKey();
		// Encrypts the application key (hex) for a machine (64 hex chars) with
		// AES-256-GCM and stores it as the wrapped key. false on malformed input.
		// Refused (false) while the TPM policy is required: such licenses never carry a machine-wrapped key.
		// Refused for schema 4 (use addSeat).
		bool wrapAppKey(const std::string& appKeyHex, const std::string& machineKeyHex);

		// Vendor side, OpenSSL only (no TPM needed). Wraps the application key with OAEP-SHA256 for the TPM
		// key of a customer (name + DER public key from HardwareId::parseLicenseRequest) and sets
		// the TPM fields (they become part of the signed payload). policy must be preferred or required;
		// required also clears the machine-wrapped key. false on invalid input or schema 4 (nothing changes).
		bool wrapAppKeyTpm(const std::string& appKeyHex, const std::string& tpmKeyName,
						   const std::string& tpmPublicKeyDer, TpmPolicy policy);
		TpmPolicy getTpmPolicy() const
		{
			return m_tpmPolicy;
		}
		const std::string& getTpmKeyName() const
		{
			return m_tpmKey;
		}
		// SHA-256 hex of the DER public key the license is bound to ("" without TPM binding).
		const std::string& getTpmPublicKeyFingerprint() const
		{
			return m_tpmPub;
		}
		// Application key as lowercase hex, "" if missing / wrong key / malformed.
		// Schema 4: tries each seat that has a wrapped key; the first that authenticates wins.
		std::string unwrapAppKey(const std::string& machineKeyHex) const;

		// Signs the license with a PEM RSA private key. Schema 3: sets issuedAt to now if empty and
		// freezes the signed payload. false if the schema is unset, a TPM policy is set without a
		// hardware id (schema 4: a TPM policy at all, or no seats), the key cannot be loaded, or signing fails.
		bool signLicense(const std::string& privateKey);
		// Reads the PEM from privateKeyFile, then signLicense(). false if the file cannot be read.
		bool signLicenseFromFile(const std::string& privateKeyFile);

		// New RSA-2048 private key as PEM; "" on failure.
		static std::string generatePrivateKey();
		// Public key (PEM, SubjectPublicKeyInfo) of a private key; "" if the PEM cannot be loaded.
		static std::string getPublicKeyFromPrivateKey(const std::string& privateKeyPEM);
		// Signature of message with the private key, base64 encoded; "" on failure.
		static std::string signMessage(const std::string& privateKey, const std::string& message);
		// Key files are plain PEM text. Save overwrites the file; save/load return false (and log an
		// error) if the file cannot be opened. The private key file is written unprotected: guard it yourself.
		static bool savePublicKeyToFile(const std::string& publicKey, const std::string& filename);
		static bool savePrivateKeyToFile(const std::string& privateKey, const std::string& filename);
		static bool loadPublicKeyFromFile(const std::string& filename, std::string& publicKey);
		static bool loadPrivateKeyFromFile(const std::string& filename, std::string& privateKey);


	private:
		static bool writeToFile(const std::string& filename, const std::string& data);
		static bool readFromFile(const std::string& filename, std::string& data);

		std::string getDataString() const;

		std::string m_signature;

		std::string m_name;
		std::map<std::string, std::string> m_licenseData;

		std::string m_hardwareId;   // node-lock fingerprint ("" = not locked)
		std::string m_validFrom;    // ISO date/datetime ("" = no lower bound)
		std::string m_validUntil;   // ISO date/datetime ("" = no upper bound)
		std::string m_licenseValidUntil; // informational, see getLicenseValidUntil()

		int m_schema = 3;
		std::string m_licenseId;
		std::string m_issuedAt;
		std::string m_nonce;
		std::string m_wrappedKey;
		TpmPolicy m_tpmPolicy = TpmPolicy::none;
		std::string m_tpmKey;        // TPM key name
		std::string m_tpmPub;        // sha256 hex of the DER public key
		std::string m_tpmWrapped;    // base64 OAEP-SHA256(appKey)
		std::string m_tpmCommit;     // sha256 hex of "LMTPM1\x1e" + appKey
		bool m_tpmMalformed = false; // loaded TPM fields unusable: check() fails closed
		std::vector<SeatEntry> m_seats; // schema 4, sorted strictly ascending by hardwareId
		std::string m_signedPayload; // exact bytes signed / loaded (schema 3, 4)
		bool tpmDecrypt(std::string& appKey) const;
		std::string buildPayload() const;
		VerificationResult checkImpl(const std::string& publicKey, const std::string& currentHardwareId,
									 const AntiTamper::ClockState& clockState, const std::string& nowIso) const;

		// mutable: updated by the const saveToFile()
		mutable bool m_nameChangedSinceLastSave = false;
		mutable std::string m_loadedPath;


	// Encrypted strings
	// 
	// 
	
	public:
		struct DecryptedStrings
		{
			struct JsonKeys
			{
				std::string version;
				std::string licenseData;
				std::string signature;
				std::string libraryInfo;
				std::string name;
				std::string hardwareId;
				std::string validFrom;
				std::string validUntil;
				std::string payload;
				std::string schema;
				std::string licenseId;
				std::string issuedAt;
				std::string nonce;
				std::string wrappedKey;
				std::string tpmPolicy;
				std::string tpmKey;
				std::string tpmPub;
				std::string tpmWrapped;
				std::string tpmCommit;
				std::string licenseValidUntil;
					std::string seats;
			};
			struct Messages
			{
				std::string errReadingFromFile;
				std::string errOpenSSL;
				std::string errGettingRSAKeypair;
				std::string errDuringEncr;
				std::string errDuringDecr;
				std::string errConvPrivToStr;
				std::string errConvPubToStr;
				std::string errInvalidPrivKey;
				std::string errPubFromPriv;
				std::string errLoadPriv;
				std::string errLoadPub;
				std::string errSign;
				std::string errSigVerFail;
			};
			JsonKeys jsonKeys;
			Messages messages;

			void decrypt(); // defined in License.cpp
		};

		const static DecryptedStrings &decryptedStrings();
	};
}
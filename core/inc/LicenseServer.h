#pragma once
#include "LicenseManager_base.h"
#include "License.h"
#include "AntiTamper.h"
#include <string>

/*
    LicenseServer
    =============
    Optional ONLINE layer. The offline flow (License::check) is independent of
    this class and involves no network code. Here the application asks a license
    server for a short-lived lease (an ordinary schema-3 license file bound to
    this machine), caches it, and keeps working offline until the lease runs out.

    Protocol (JSON over HTTPS):
      POST {serverUrl}/v1/lease   {licenseId, hardwareId, machineKey, nonce}
      POST {serverUrl}/v1/release {licenseId, hardwareId}
    Nothing else is sent. See server/cloudflare/README.md for an implementation.
*/

namespace LicenseManager
{
	class LICENSE_MANAGER_API LicenseServer
	{
	public:
		enum class Result
		{
			ok,              // lease received and verified / seat released
			skipped,         // no request was necessary (cached lease is fresh)
			unreachable,     // no connection, timeout, TLS failure, or an HTTP error without a known error code
			badResponse,     // the answer is not a valid lease for this request
			badRequest,      // invalid arguments (e.g. URL not https) or 400 from the server
			unknownLicense,
			revoked,
			expired,
			noSeats,
			notActivated,
			tooManyReleases
		};
		static std::string toString(Result result);

		struct Config
		{
			std::string serverUrl;      // base URL without trailing path, https required (http accepted only for localhost / 127.0.0.1)
			std::string licenseId;      // the customer's license key
			std::string publicKey;      // PEM of the key the server signs with
			std::string hardwareId;     // HardwareId::generate(...)
			std::string machineKey;     // HardwareId::generateMachineKey(...); "" = no wrapped key
			std::string leaseFilePath;  // where the lease is cached; "" = no cache
			AntiTamper::ClockState clockState;  // rollback state, may be empty
			int renewAfterHours = 24;   // minimum hours between server requests within one running process, measured with a monotonic clock;
			                            // the first check of a process always asks the server
			int timeoutMs = 10000;    // per-phase timeout (clamped to 1000..120000); the whole call is cut off after twice that
		};

		// POST /v1/lease, verify the answer. On ok, `lease` holds the new lease (not saved anywhere).
		static Result requestLease(const Config& config, License& lease);

		// POST /v1/release: frees this machine's seat; on ok deletes the cached lease file.
		static Result release(const Config& config);

		// The one call for applications. Loads the cached lease, refreshes it from the server
		// when needed and possible, then runs License::check. Works offline while the cached lease is valid.
		static License::VerificationResult checkLease(const Config& config, License& lease, Result* serverResult = nullptr);

		// Testable core of requestLease: validates a response body against what was requested.
		static Result acceptLease(const std::string& responseBody, const Config& config, const std::string& nonce, License& lease);
	};
}

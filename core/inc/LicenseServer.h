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
      POST {serverUrl}/v1/status  {licenseId, hardwareId}   (releases left, nothing is released)
    With Config::noLog every request also carries "noLog": true.
    Nothing else is sent. See server/cloudflare/README.md for an implementation.

    The HTTP transport uses WinHTTP and is Windows-only; on other platforms the
    requests cannot be made: with valid arguments every call returns
    Result::unreachable (invalid arguments still give badRequest).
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
			tooManyReleases,
			notListed        // no_seats with reason not_listed: this PC is not on the license's PC list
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
			bool noLog = false;         // asks the server not to store the hardware id in its request log (the seat still uses it);
			                            // servers older than LM-64 ignore it
			int timeoutMs = 10000;    // per-phase timeout (clamped to 1000..120000); the whole call is cut off after twice that
		};

		// POST /v1/lease, verify the answer. On ok, `lease` holds the new lease (not saved anywhere).
		static Result requestLease(const Config& config, License& lease);

		/** @brief How many seat releases the license has left in the server's rolling window (30 days). */
		struct ReleaseInfo
		{
			int left = -1;              ///< releases still allowed; -1 = the server did not send it (older server)
			int limit = -1;             ///< releases allowed per window; -1 = not sent
			std::string nextReleaseAt;  ///< ISO time the next release is possible; only set when left == 0
		};

		/**
		 * @brief POST /v1/release: frees this machine's seat; on ok deletes the cached lease file.
		 * @param info optional; filled from the reply when the server sends it, also with tooManyReleases.
		 * @return tooManyReleases when the server's release limit is used up.
		 */
		static Result release(const Config& config, ReleaseInfo* info = nullptr);

		/** @brief POST /v1/status: reads the release counters without releasing anything. Needs no lease or seat. */
		static Result releaseStatus(const Config& config, ReleaseInfo& info);

		/** @brief Testable core: reads releasesLeft, releaseLimit, nextReleaseAt from a reply body. Missing fields stay -1 / empty. */
		static void parseReleaseInfo(const std::string& responseBody, ReleaseInfo& info);

		// The one call for applications. Loads the cached lease, refreshes it from the server
		// when needed and possible, then runs License::check. Works offline while the cached lease is valid.
		// If the server answers revoked, unknownLicense, noSeats, notListed or expired, the cached lease file
		// (leaseFilePath) is deleted and the matching refusal is returned (revoked / wrongMachine / expired).
		// Other failures (unreachable, badResponse, ...) keep the file and fall back to the cached lease.
		// serverResult (optional) gets the server step's result; skipped if no request was needed.
		static License::VerificationResult checkLease(const Config& config, License& lease, Result* serverResult = nullptr);

		// Testable core of requestLease: validates a response body against what was requested.
		static Result acceptLease(const std::string& responseBody, const Config& config, const std::string& nonce, License& lease);

		// Testable core: maps an error reply body ({"error": ...}) to a Result; unknown or unparsable -> unreachable.
		static Result mapError(const std::string& responseBody);
	};
}

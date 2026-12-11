#include "LicenseServer.h"

#include <QByteArray>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <QUrl>

#include <openssl/rand.h>

#include <chrono>
#include <map>
#include <mutex>

#ifdef _WIN32
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <windows.h>
    #include <winhttp.h>
    #pragma comment(lib, "winhttp.lib")
#endif

namespace LicenseManager
{
	using Result = LicenseServer::Result;
	using VR = License::VerificationResult;

	static const std::size_t kMaxResponse = 64 * 1024;

	// The only platform-specific part. Returns false on any transport/TLS failure or
	// timeout. responseOut is capped at kMaxResponse + 1 bytes (caller treats more as too big).
	static bool httpPostJson(const std::string& url, const std::string& body, int timeoutMs,
							 int& statusOut, std::string& responseOut)
	{
		statusOut = 0;
		responseOut.clear();
#ifdef _WIN32
		if (timeoutMs < 1000) timeoutMs = 1000;
		if (timeoutMs > 120000) timeoutMs = 120000;
		// Total deadline across send, receive and the read loop (a server that drips
		// bytes must not block the caller for long).
		const ULONGLONG deadline = GetTickCount64() + 2ULL * (ULONGLONG)timeoutMs;
		auto late = [deadline]() { return GetTickCount64() > deadline; };

		QUrl u(QString::fromUtf8(url.c_str()), QUrl::StrictMode);
		bool secure = u.scheme().toLower() == "https";
		std::wstring host = u.host().toStdWString();
		std::wstring path = (u.path() + (u.hasQuery() ? "?" + u.query() : QString())).toStdWString();
		INTERNET_PORT port = (INTERNET_PORT)u.port(secure ? 443 : 80);

		// System proxy settings (automatic), falling back to the default proxy.
		HINTERNET session = WinHttpOpen(L"LicenseManager", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
										WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
		if (!session)
			session = WinHttpOpen(L"LicenseManager", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
								  WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
		if (!session)
			return false;
		if (!WinHttpSetTimeouts(session, timeoutMs, timeoutMs, timeoutMs, timeoutMs))
		{
			WinHttpCloseHandle(session);
			return false;
		}

		bool ok = false;
		HINTERNET connect = WinHttpConnect(session, host.c_str(), port, 0);
		HINTERNET request = connect ? WinHttpOpenRequest(connect, L"POST", path.c_str(), nullptr,
														 WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
														 secure ? WINHTTP_FLAG_SECURE : 0) : nullptr;
		if (request)
		{
			DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
			WinHttpSetOption(request, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy));
			static const wchar_t* headers = L"Content-Type: application/json";
			if (WinHttpSendRequest(request, headers, (DWORD)-1L, (LPVOID)body.data(), (DWORD)body.size(),
								   (DWORD)body.size(), 0) && !late() &&
				WinHttpReceiveResponse(request, nullptr) && !late())
			{
				DWORD status = 0, size = sizeof(status);
				if (WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
										WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX))
				{
					ok = true;
					statusOut = (int)status;
					char buf[4096];
					while (responseOut.size() <= kMaxResponse)
					{
						if (late())
						{
							ok = false;
							break;
						}
						DWORD got = 0;
						if (!WinHttpReadData(request, buf, sizeof(buf), &got))
						{
							ok = false;
							break;
						}
						if (got == 0)
							break;
						responseOut.append(buf, got);
					}
				}
			}
		}
		if (request) WinHttpCloseHandle(request);
		if (connect) WinHttpCloseHandle(connect);
		WinHttpCloseHandle(session);
		return ok;
#else
		// ponytail: HTTP transport is Windows-only (WinHTTP); add a QNetworkAccessManager or libcurl version for other platforms.
		(void)url; (void)body; (void)timeoutMs;
		return false;
#endif
	}

	std::string LicenseServer::toString(Result result)
	{
		switch (result)
		{
			case Result::ok:              return "ok";
			case Result::skipped:         return "skipped";
			case Result::unreachable:     return "unreachable";
			case Result::badResponse:     return "bad response";
			case Result::badRequest:      return "bad request";
			case Result::unknownLicense:  return "unknown license";
			case Result::revoked:         return "revoked";
			case Result::expired:         return "expired";
			case Result::noSeats:         return "no seats";
			case Result::notActivated:    return "not activated";
			case Result::tooManyReleases: return "too many releases";
			case Result::notListed:       return "this PC is not on the license's PC list";
		}
		return "unknown";
	}

	// https always; plain http only for localhost / 127.0.0.1 (testing). Returns the
	// base URL without trailing slash, "" if not acceptable.
	static std::string validatedBaseUrl(const std::string& serverUrl)
	{
		QUrl u(QString::fromUtf8(serverUrl.c_str()), QUrl::StrictMode);
		if (!u.isValid() || u.host().isEmpty())
			return std::string();
		QString scheme = u.scheme().toLower();
		QString host = u.host().toLower();
		bool local = host == "localhost" || host == "127.0.0.1";
		if (scheme != "https" && !(scheme == "http" && local))
			return std::string();
		QString base = u.toString(QUrl::RemoveQuery | QUrl::RemoveFragment);
		while (base.endsWith('/'))
			base.chop(1);
		return base.toStdString();
	}

	Result LicenseServer::mapError(const std::string& body)
	{
		QJsonObject o = QJsonDocument::fromJson(QByteArray(body.data(), (int)body.size())).object();
		std::string e = o["error"].toString().toStdString();
		if (e == "bad_request")      return Result::badRequest;
		if (e == "unknown_license")  return Result::unknownLicense;
		if (e == "revoked")          return Result::revoked;
		if (e == "expired")          return Result::expired;
		if (e == "no_seats")         return o["reason"].toString() == "not_listed" ? Result::notListed : Result::noSeats;
		if (e == "not_activated")    return Result::notActivated;
		if (e == "too_many_releases") return Result::tooManyReleases;
		return Result::unreachable;
	}

	static std::string randomNonce()
	{
		unsigned char b[16];
		if (RAND_bytes(b, sizeof(b)) != 1)
			return std::string();
		static const char* hex = "0123456789abcdef";
		std::string out;
		for (unsigned char c : b)
		{
			out.push_back(hex[c >> 4]);
			out.push_back(hex[c & 0xF]);
		}
		return out;
	}

	static std::string toJson(const QJsonObject& o)
	{
		QByteArray b = QJsonDocument(o).toJson(QJsonDocument::Compact);
		return std::string(b.constData(), (size_t)b.size());
	}

	Result LicenseServer::acceptLease(const std::string& responseBody, const Config& config,
									  const std::string& nonce, License& lease)
	{
		License l;
		if (!l.loadFromString(responseBody) || l.getSchema() != 3 || !l.isVerified(config.publicKey) ||
			nonce.empty() || l.getNonce() != nonce || l.getValidUntil().empty() ||
			l.getLicenseId() != config.licenseId || l.getHardwareId() != config.hardwareId)
		{
			lease = License();
			return Result::badResponse;
		}
		lease = l;
		return Result::ok;
	}

	Result LicenseServer::requestLease(const Config& config, License& lease)
	{
		std::string base = validatedBaseUrl(config.serverUrl);
		if (base.empty() || config.licenseId.empty() || config.hardwareId.empty() || config.publicKey.empty())
			return Result::badRequest;
		std::string nonce = randomNonce();
		if (nonce.empty())
			return Result::badRequest;

		QJsonObject req;
		req["licenseId"] = QString::fromUtf8(config.licenseId.c_str());
		req["hardwareId"] = QString::fromUtf8(config.hardwareId.c_str());
		req["machineKey"] = QString::fromUtf8(config.machineKey.c_str());
		req["nonce"] = QString::fromUtf8(nonce.c_str());

		int status = 0;
		std::string response;
		if (!httpPostJson(base + "/v1/lease", toJson(req), config.timeoutMs, status, response))
			return Result::unreachable;
		if (response.size() > kMaxResponse)
			return Result::badResponse;
		if (status == 200)
			return acceptLease(response, config, nonce, lease);
		return mapError(response);
	}

	// Per process: when did we last try the server (monotonic clock) and did it succeed.
	// The wall clock is deliberately not used to decide this: a user can pin it.
	struct RequestRecord
	{
		std::chrono::steady_clock::time_point at;
		bool ok = false;
		VR refusal = VR::malformed; // last server refusal (revoked, ...); malformed = none
		License lastLease;          // last lease the server granted (used when there is no lease file)
		bool hasLease = false;
	};
	static std::mutex s_requestMutex;
	static std::map<std::string, RequestRecord> s_requests;

	static std::string requestKey(const LicenseServer::Config& c)
	{
		return c.serverUrl + '\x1f' + c.licenseId + '\x1f' + c.hardwareId + '\x1f' + c.leaseFilePath;
	}

	static void removeFile(const std::string& path)
	{
		if (!path.empty())
			QFile::remove(QString::fromUtf8(path.c_str()));
	}

	void LicenseServer::parseReleaseInfo(const std::string& responseBody, ReleaseInfo& info)
	{
		info = ReleaseInfo();
		QJsonObject o = QJsonDocument::fromJson(QByteArray(responseBody.data(), (int)responseBody.size())).object();
		if (o["releasesLeft"].isDouble())
			info.left = o["releasesLeft"].toInt(-1);
		if (o["releaseLimit"].isDouble())
			info.limit = o["releaseLimit"].toInt(-1);
		if (o["nextReleaseAt"].isString())
			info.nextReleaseAt = o["nextReleaseAt"].toString().toStdString();
	}

	Result LicenseServer::releaseStatus(const Config& config, ReleaseInfo& info)
	{
		info = ReleaseInfo();
		std::string base = validatedBaseUrl(config.serverUrl);
		if (base.empty() || config.licenseId.empty() || config.hardwareId.empty())
			return Result::badRequest;

		QJsonObject req;
		req["licenseId"] = QString::fromUtf8(config.licenseId.c_str());
		req["hardwareId"] = QString::fromUtf8(config.hardwareId.c_str());

		int status = 0;
		std::string response;
		if (!httpPostJson(base + "/v1/status", toJson(req), config.timeoutMs, status, response))
			return Result::unreachable;
		if (response.size() > kMaxResponse)
			return Result::badResponse;
		if (status != 200)
			return mapError(response);
		parseReleaseInfo(response, info);
		return Result::ok;
	}

	Result LicenseServer::release(const Config& config, ReleaseInfo* info)
	{
		ReleaseInfo localInfo;
		if (!info)
			info = &localInfo;
		*info = ReleaseInfo();
		std::string base = validatedBaseUrl(config.serverUrl);
		if (base.empty() || config.licenseId.empty() || config.hardwareId.empty())
			return Result::badRequest;

		QJsonObject req;
		req["licenseId"] = QString::fromUtf8(config.licenseId.c_str());
		req["hardwareId"] = QString::fromUtf8(config.hardwareId.c_str());

		int status = 0;
		std::string response;
		if (!httpPostJson(base + "/v1/release", toJson(req), config.timeoutMs, status, response))
			return Result::unreachable;
		if (response.size() > kMaxResponse)
			return Result::badResponse;
		parseReleaseInfo(response, *info);
		if (status != 200)
			return mapError(response);
		QJsonObject o = QJsonDocument::fromJson(QByteArray(response.data(), (int)response.size())).object();
		if (!o["released"].toBool())
			return Result::badResponse;
		removeFile(config.leaseFilePath);
		{
			std::lock_guard<std::mutex> lock(s_requestMutex);
			s_requests.erase(requestKey(config));
		}
		return Result::ok;
	}

	VR LicenseServer::checkLease(const Config& config, License& lease, Result* serverResult)
	{
		auto setServer = [serverResult](Result r) { if (serverResult) *serverResult = r; };

		// Cached lease: usable only if it meets the conditions of a received one.
		lease = License();
		VR r = VR::malformed;
		bool usable = false;
		if (!config.leaseFilePath.empty())
		{
			License cached;
			if (cached.loadFromFile(config.leaseFilePath) && cached.getSchema() == 3 &&
				cached.getLicenseId() == config.licenseId && cached.getHardwareId() == config.hardwareId &&
				!cached.getNonce().empty() && !cached.getValidUntil().empty())
			{
				lease = cached;
				usable = true;
				r = lease.check(config.publicKey, config.hardwareId, config.clockState);
			}
		}

		// Ask the server: always on the first check of a process, then at most every
		// renewAfterHours (15 minutes after a failure or an invalid lease).
		// ponytail: fixed 15 minute retry interval, make it a Config field if needed.
		const std::string key = requestKey(config);
		bool needed = true;
		VR lastRefusal = VR::malformed;
		License lastLease;
		bool hasLease = false;
		{
			std::lock_guard<std::mutex> lock(s_requestMutex);
			auto it = s_requests.find(key);
			if (it != s_requests.end() && config.renewAfterHours > 0)
			{
				auto interval = (it->second.ok && usable && r == VR::valid)
									? std::chrono::hours(config.renewAfterHours)
									: std::chrono::minutes(15);
				needed = std::chrono::steady_clock::now() - it->second.at >= interval;
				lastRefusal = it->second.refusal;
				hasLease = it->second.hasLease;
				if (hasLease)
					lastLease = it->second.lastLease;
			}
		}
		if (!needed)
		{
			setServer(Result::skipped);
			// The refused lease was deleted: report the refusal instead of malformed.
			if (usable)
				return r;
			if (hasLease) // no lease file (or unusable): check the lease the server granted
			{
				lease = lastLease;
				return lease.check(config.publicKey, config.hardwareId, config.clockState);
			}
			return lastRefusal;
		}

		License fresh;
		Result sr = requestLease(config, fresh);
		setServer(sr);
		{
			std::lock_guard<std::mutex> lock(s_requestMutex);
			RequestRecord& rec = s_requests[key];
			rec.at = std::chrono::steady_clock::now();
			rec.ok = (sr == Result::ok);
			rec.refusal = VR::malformed;
			rec.hasLease = (sr == Result::ok);
			if (rec.hasLease)
				rec.lastLease = fresh;
			else
				rec.lastLease = License();
			if (sr == Result::revoked || sr == Result::unknownLicense)
				rec.refusal = VR::revoked;
			else if (sr == Result::noSeats || sr == Result::notListed)
				rec.refusal = VR::wrongMachine;
			else if (sr == Result::expired)
				rec.refusal = VR::expired;
		}
		switch (sr)
		{
			case Result::ok:
			{
				std::int64_t issued = 0;
				if (License::isoToUnix(fresh.getIssuedAt(), issued))
					AntiTamper::setTrustedTime(config.clockState, issued);
				if (!config.leaseFilePath.empty() && !fresh.saveToFile(config.leaseFilePath))
					Logger::logError("lease could not be saved to " + config.leaseFilePath);
				lease = fresh;
				return lease.check(config.publicKey, config.hardwareId, config.clockState);
			}
			case Result::revoked:
			case Result::unknownLicense:
				removeFile(config.leaseFilePath);
				lease = License();
				return VR::revoked;
			case Result::noSeats:   // this machine holds no seat (e.g. it was released)
			case Result::notListed: // this PC was removed from (or never on) the license's PC list
				removeFile(config.leaseFilePath);
				lease = License();
				return VR::wrongMachine;
			case Result::expired:
				removeFile(config.leaseFilePath);
				return VR::expired;
			default:
				return r;
		}
	}
}

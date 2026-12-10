#pragma once
// Connection test of the license server (spec 10): one POST /v1/lease with a random license id that cannot exist.
// A working server answers 404 unknown_license. Uses the library's own client (LicenseManager::LicenseServer,
// WinHTTP), so it tests the path an application takes. Nothing is created on the server and nothing secret is sent.

#include "LicenseServer.h"

#include <QString>

namespace LicenseTool
{
	struct ConnectionResult
	{
		bool ok = false;      // the server answered the way a working license server does
		int milliseconds = 0; // round trip
		QString text;         // for the status panel
	};

	// Pure: what an answer of requestLease means for the test.
	ConnectionResult interpretLeaseResult(LicenseManager::LicenseServer::Result result, int milliseconds);
	// 25 characters of the product key alphabet, random; never a real license.
	QString randomUnknownLicenseId();
	// Blocking (up to about twice the timeout): call it from a worker thread. publicPem is only needed to fill the
	// request; a server error answer is read before any lease is checked.
	ConnectionResult runConnectionTest(const QString& serverUrl, const QString& publicPem, int timeoutMs = 10000);
}

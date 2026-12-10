#include "ConnectionTest.h"

#include <QElapsedTimer>
#include <QRandomGenerator>

namespace LicenseTool
{
	using LicenseManager::LicenseServer;

	ConnectionResult interpretLeaseResult(LicenseServer::Result result, int ms)
	{
		ConnectionResult r;
		r.milliseconds = ms;
		const QString time = QString(" Round trip %1 ms.").arg(ms);
		switch (result)
		{
		case LicenseServer::Result::unknownLicense:
			r.ok = true;
			r.text = "The server answered 404 unknown_license, as a working license server does." + time;
			break;
		case LicenseServer::Result::unreachable:
			r.text = "No usable answer: the server is not reachable, the URL is wrong, or it is not a license server." + time;
			break;
		case LicenseServer::Result::badRequest:
			r.text = "The URL is not valid (https is required) or the server refused the request.";
			break;
		default:
			r.text = "Unexpected answer: " + QString::fromStdString(LicenseServer::toString(result)) + ". Is this the right server?" + time;
			break;
		}
		return r;
	}

	QString randomUnknownLicenseId()
	{
		static const char alphabet[] = "23456789ABCDEFGHJKLMNPQRSTUVWXYZ";
		QString id;
		for (int i = 0; i < 25; ++i)
			id += QChar(alphabet[QRandomGenerator::system()->bounded(32)]);
		return id;
	}

	ConnectionResult runConnectionTest(const QString& serverUrl, const QString& publicPem, int timeoutMs)
	{
		LicenseServer::Config c;
		c.serverUrl = serverUrl.toStdString();
		c.licenseId = randomUnknownLicenseId().toStdString();
		c.publicKey = publicPem.isEmpty() ? std::string("unused") : publicPem.toStdString();
		QString hw;
		for (int i = 0; i < 8; ++i)
			hw += QString("%1").arg(QRandomGenerator::system()->generate(), 8, 16, QChar('0'));
		c.hardwareId = hw.toStdString();
		c.timeoutMs = timeoutMs;
		LicenseManager::License lease;
		QElapsedTimer t;
		t.start();
		const LicenseServer::Result r = LicenseServer::requestLease(c, lease);
		return interpretLeaseResult(r, int(t.elapsed()));
	}
}

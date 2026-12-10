#include <QCoreApplication>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <iostream>
#include "LicenseManager.h"

// Online flow against a license server (see server/cloudflare). Doubles as the
// end-to-end check: usage  OnlineExample <dev-info.json>
// dev-info.json = { "url", "publicKeyPem", "licenseId", "appKeyHex" }.

using namespace LicenseManager;
using VR = License::VerificationResult;
using SR = LicenseServer::Result;

static int s_failed = 0;

static void report(const std::string& step, VR vr, SR sr, bool expected)
{
	std::cout << (expected ? "[ok]   " : "[FAIL] ") << step << ": check=" << License::toString(vr)
			  << ", server=" << LicenseServer::toString(sr) << std::endl;
	if (!expected)
		++s_failed;
}

static void report(const std::string& step, bool expected)
{
	std::cout << (expected ? "[ok]   " : "[FAIL] ") << step << std::endl;
	if (!expected)
		++s_failed;
}

int main(int argc, char* argv[])
{
	QCoreApplication app(argc, argv);
	if (argc < 2)
	{
		std::cout << "usage: OnlineExample <path to dev-info.json>" << std::endl;
		return 2;
	}
	QFile infoFile(argv[1]);
	if (!infoFile.open(QIODevice::ReadOnly))
	{
		std::cout << "cannot read " << argv[1] << std::endl;
		return 2;
	}
	QJsonObject info = QJsonDocument::fromJson(infoFile.readAll()).object();
	const std::string appKeyHex = info["appKeyHex"].toString().toStdString();

	// Real machine of this PC.
	const std::uint32_t components = HardwareId::Default;
	const std::string salt = "OnlineExample";
	const std::string dir = QCoreApplication::applicationDirPath().toStdString();

	LicenseServer::Config machine1;
	machine1.serverUrl = info["url"].toString().toStdString();
	machine1.licenseId = info["licenseId"].toString().toStdString();
	machine1.publicKey = info["publicKeyPem"].toString().toStdString();
	machine1.hardwareId = HardwareId::generate(components, salt);
	machine1.machineKey = HardwareId::generateMachineKey(components, salt);
	machine1.leaseFilePath = dir + "/OnlineExample_lease1.lic";
	machine1.clockState.filePath = dir + "/OnlineExample_clock1.bin";
	machine1.clockState.key = machine1.machineKey;

	// A second "machine": same license, other hardware id, own files.
	LicenseServer::Config machine2 = machine1;
	machine2.hardwareId = std::string(64, 'a');
	machine2.machineKey = std::string(64, 'b');
	machine2.leaseFilePath = dir + "/OnlineExample_lease2.lic";
	machine2.clockState.filePath = dir + "/OnlineExample_clock2.bin";
	machine2.clockState.key = machine2.machineKey;

	QFile::remove(QString::fromStdString(machine1.leaseFilePath));
	QFile::remove(QString::fromStdString(machine2.leaseFilePath));
	QFile::remove(QString::fromStdString(machine1.clockState.filePath));
	QFile::remove(QString::fromStdString(machine2.clockState.filePath));

	License lease;
	SR sr = SR::skipped;
	VR vr;

	vr = LicenseServer::checkLease(machine1, lease, &sr);
	report("1 first start, lease requested", vr, sr, vr == VR::valid && sr == SR::ok);

	report("2 app key unwraps with the machine key", lease.unwrapAppKey(machine1.machineKey) == appKeyHex);

	vr = LicenseServer::checkLease(machine1, lease, &sr);
	report("3 second start, cached lease used", vr, sr, vr == VR::valid && sr == SR::skipped);

	License lease2;
	vr = LicenseServer::checkLease(machine2, lease2, &sr);
	report("4 second machine, no seat left", vr, sr, vr != VR::valid && sr == SR::noSeats);

	// Keep a copy of the lease to replay it after the release (step 6b).
	const QString lease1 = QString::fromStdString(machine1.leaseFilePath);
	QFile::remove(lease1 + ".bak");
	QFile::copy(lease1, lease1 + ".bak");
	sr = LicenseServer::release(machine1);
	report("5 seat released, cached lease deleted", VR::malformed, sr,
		   sr == SR::ok && !QFile::exists(QString::fromStdString(machine1.leaseFilePath)));

	// renewAfterHours = 0: ask the server now instead of waiting for the retry interval
	// after the failed attempt in step 4.
	LicenseServer::Config machine2Now = machine2;
	machine2Now.renewAfterHours = 0;
	vr = LicenseServer::checkLease(machine2Now, lease2, &sr);
	report("6 second machine now gets the seat", vr, sr, vr == VR::valid && sr == SR::ok);

	// The released machine must not keep working on its old lease.
	{
		LicenseServer::Config renew = machine1;
		renew.renewAfterHours = 0;
		License l1;
		QFile::copy(lease1 + ".bak", lease1);
		vr = LicenseServer::checkLease(renew, l1, &sr);
		report("6b released machine is refused and its lease deleted", vr, sr,
			   vr != VR::valid && sr == SR::noSeats && !QFile::exists(QString::fromStdString(machine1.leaseFilePath)));
	}

	LicenseServer::Config wrongKey = machine2;
	wrongKey.publicKey = License::getPublicKeyFromPrivateKey(License::generatePrivateKey());
	wrongKey.leaseFilePath.clear();
	wrongKey.clockState = AntiTamper::ClockState();
	License lease3;
	vr = LicenseServer::checkLease(wrongKey, lease3, &sr);
	report("7 answer signed by another key is rejected", vr, sr, vr != VR::valid && sr == SR::badResponse);

	QFile::remove(lease1 + ".bak");
	QFile::remove(QString::fromStdString(machine1.leaseFilePath));
	QFile::remove(QString::fromStdString(machine2.leaseFilePath));
	QFile::remove(QString::fromStdString(machine1.clockState.filePath));
	QFile::remove(QString::fromStdString(machine2.clockState.filePath));

	std::cout << (s_failed == 0 ? "ALL STEPS OK" : "SOME STEPS FAILED") << std::endl;
	std::cout << "Note: the fake second machine keeps the single seat of this test license, so on a deployed server this example passes once per test license.\n"
				 "For another run add a new test license: node scripts/license.mjs add ..." << std::endl;
	return s_failed == 0 ? 0 : 1;
}

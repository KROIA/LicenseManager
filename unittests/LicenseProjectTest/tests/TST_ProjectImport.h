#pragma once

#include "UnitTest.h"
#include "OnlineOps.h"
#include "LicenseManager.h"
#include "ProjectImport.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>

/*
    Import of an old generator project folder and of a setup-cloudflare.bat keys
    folder. The folders and keys are created at runtime in a temporary directory.
*/

class TST_ProjectImport : public UnitTest::Test
{
	TEST_CLASS(TST_ProjectImport)
public:
	TST_ProjectImport()
		: Test("TST_ProjectImport")
	{
		ADD_TEST(TST_ProjectImport::keyConversion);
		ADD_TEST(TST_ProjectImport::oldProject);
		ADD_TEST(TST_ProjectImport::keysFolder);
	}

private:
	using L = LicenseManager::License;

	static void writeFile(const QString& path, const QByteArray& data)
	{
		QDir().mkpath(QFileInfo(path).absolutePath());
		QFile f(path);
		f.open(QIODevice::WriteOnly | QIODevice::Truncate);
		f.write(data);
	}
	static QByteArray readFile(const QString& path)
	{
		QFile f(path);
		return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
	}

	TEST_FUNCTION(keyConversion)
	{
		TEST_START;
		using LicenseTool::convertPropertyKey;
		using LicenseTool::isValidPropertyKey;
		TEST_ASSERT(convertPropertyKey("max_users") == "max_users");
		TEST_ASSERT(convertPropertyKey("Max Users") == "max_users");
		TEST_ASSERT(convertPropertyKey("1st") == "p_1st");
		TEST_ASSERT(convertPropertyKey("lm.secret") == "lm_secret");
		TEST_ASSERT(convertPropertyKey("").size() > 0);
		TEST_ASSERT(convertPropertyKey(QString(80, 'x')).size() == 40);
		TEST_ASSERT(LicenseTool::defaultHardwareSalt("My App!", "aaaa-bbbb") == "my-app");
		TEST_ASSERT(LicenseTool::defaultHardwareSalt("!!!", "1234-5678-90") == "12345678");
		for (const char* n : { "A-B", "", "  ", "lm.x", "9", "ünï" })
			TEST_ASSERT(isValidPropertyKey(convertPropertyKey(n)));
	}

	TEST_FUNCTION(oldProject)
	{
		TEST_START;
		QTemporaryDir tmp;
		QString folder = tmp.filePath("OldApp");
		std::string priv = L::generatePrivateKey();
		std::string pub = L::getPublicKeyFromPrivateKey(priv);

		QJsonArray entries;
		for (const char* n : { "Max Users", "max-users", "name" })
		{
			QJsonObject e;
			e["paramName"] = QString(n);
			e["paramValue"] = QString("v-") + n;
			entries.append(e);
		}
		QJsonObject json;
		json["name"] = QString("OldApp");
		json["privateKey"] = QString::fromStdString(priv);
		json["publicKey"] = QString::fromStdString(pub);
		json["entries"] = entries;
		writeFile(folder + "/OldApp.json", QJsonDocument(json).toJson());

		QDir().mkpath(folder + "/licenses");
		// A license with an id (schema 3) and one made by the old generator (schema 2, no id)
		L withId;
		withId.setName("Customer A");
		withId.setLicenseId("ID-OF-LICENSE-A");
		withId.setLicenseData({ { "Max Users", "5" }, { "unknown key", "x" } });
		TEST_ASSERT(withId.signLicense(priv));
		TEST_ASSERT(withId.saveToFile((folder + "/licenses/a.lic").toStdString()));
		L legacy;
		legacy.setSchema(2);
		legacy.setName("Customer B");
		legacy.setLicenseData({ { "name", "B" } });
		TEST_ASSERT(legacy.signLicense(priv));
		TEST_ASSERT(legacy.saveToFile((folder + "/licenses/b.lic").toStdString()));
		writeFile(folder + "/licenses/broken.lic", "garbage");
		// as the old generator wrote it: no license id, signature of an old scheme (does not verify)
		const QByteArray oldFormat = "{\n    \"libraryInfo\": {\"version\": \"01.00.0000\"},\n"
									 "    \"licenseData\": {\"name\": \"Old\"},\n    \"signature\": \"QUJDRA==\"\n}\n";
		writeFile(folder + "/licenses/old.lic", oldFormat);
		// signed by a foreign key: skipped
		L foreign;
		foreign.setName("Foreign");
		foreign.setLicenseId("FOREIGN-ID");
		TEST_ASSERT(foreign.signLicense(L::generatePrivateKey()));
		TEST_ASSERT(foreign.saveToFile((folder + "/licenses/foreign.lic").toStdString()));
		// two files with the same license id: the one issued last is kept
		L d1, d2;
		for (L* l : { &d1, &d2 })
		{
			l->setName("Dup");
			l->setLicenseId("DUP-ID");
		}
		d1.setIssuedAt("2026-01-01T00:00:00");
		d2.setIssuedAt("2026-06-01T00:00:00");
		TEST_ASSERT(d1.signLicense(priv) && d2.signLicense(priv));
		TEST_ASSERT(d1.saveToFile((folder + "/licenses/d1.lic").toStdString()));
		TEST_ASSERT(d2.saveToFile((folder + "/licenses/d2.lic").toStdString()));

		LicenseTool::ImportResult r = LicenseTool::importOldProject(folder);
		TEST_ASSERT(r.ok);
		const LicenseTool::ProjectDocument& d = r.document;
		TEST_ASSERT(d.offlineKey.privatePem.toStdString() == priv);
		TEST_ASSERT(d.offlineKey.publicPem.toStdString() == pub);
		TEST_ASSERT(d.appKeyHex.size() == 64);

		TEST_ASSERT(d.properties.size() == 3);
		TEST_ASSERT(d.properties[0].key == "max_users" && d.properties[0].type == "text");
		TEST_ASSERT(d.properties[0].defaultValue == "v-Max Users");
		TEST_ASSERT(d.properties[1].key == "max_users_2");   // collision
		TEST_ASSERT(d.properties[2].key == "name");
		QString notes = r.notes.join("\n");
		TEST_ASSERT(notes.contains("'Max Users' became property 'max_users'"));
		TEST_ASSERT(notes.contains("already taken"));
		TEST_ASSERT(notes.contains("broken.lic"));

		TEST_ASSERT(d.licenses.size() == 4);
		TEST_ASSERT(notes.contains("2 license file(s) without a license id"));
		bool oldFound = false;
		for (const auto& l : d.licenses)
			if (l.file.toUtf8() == oldFormat)
			{
				oldFound = l.legacy && l.licenseId.isEmpty() &&
						   l.hash == QString::fromLatin1(QCryptographicHash::hash(oldFormat, QCryptographicHash::Sha256).toHex());
				// it does not verify, and was taken over anyway
				L oldLic;
				TEST_ASSERT(oldLic.loadFromString(oldFormat.toStdString()) && !oldLic.isVerified(pub));
			}
		TEST_ASSERT(oldFound);
		TEST_ASSERT(notes.contains("foreign.lic") && notes.contains("signature does not match"));
		TEST_ASSERT(notes.contains("d1.lic") && notes.contains("d2.lic") && notes.contains("same license id"));
		for (const auto& l : d.licenses)
			if (l.licenseId == "DUP-ID")
				TEST_ASSERT(l.file.toUtf8() == readFile(folder + "/licenses/d2.lic"));
		const LicenseTool::LicenseRecord* a = nullptr;
		const LicenseTool::LicenseRecord* b = nullptr;
		for (const auto& l : d.licenses)
			if (l.licenseId == "ID-OF-LICENSE-A")
				a = &l;
			else if (l.file.toUtf8() == readFile(folder + "/licenses/b.lic"))
				b = &l;
		TEST_ASSERT(a && b);
		TEST_ASSERT(a->hash == QString::fromLatin1(QCryptographicHash::hash("ID-OF-LICENSE-A", QCryptographicHash::Sha256).toHex()));
		TEST_ASSERT(a->licenseId == "ID-OF-LICENSE-A");
		TEST_ASSERT(a->values.value("max_users") == "5");
		TEST_ASSERT(a->file.toUtf8() == readFile(folder + "/licenses/a.lic"));   // stored unchanged, not signed again
		TEST_ASSERT(b->licenseId.isEmpty());
		TEST_ASSERT(b->hash == QString::fromLatin1(QCryptographicHash::hash(readFile(folder + "/licenses/b.lic"), QCryptographicHash::Sha256).toHex()));
		TEST_ASSERT(b->file.toUtf8() == readFile(folder + "/licenses/b.lic"));
		TEST_ASSERT(r.plainFiles.size() == 1);
		TEST_ASSERT(notes.contains("Delete it by hand"));

		// the stored text is still a valid license for the old key
		L check;
		TEST_ASSERT(check.loadFromString(a->file.toStdString()));
		TEST_ASSERT(check.isVerified(pub));

		// not an old project
		TEST_ASSERT(!LicenseTool::importOldProject(tmp.filePath("missing")).ok);
		writeFile(tmp.filePath("Empty/Empty.json"), "{}");
		TEST_ASSERT(!LicenseTool::importOldProject(tmp.filePath("Empty")).ok);
	}

	TEST_FUNCTION(keysFolder)
	{
		TEST_START;
		QTemporaryDir tmp;
		QString folder = tmp.filePath("keys");
		std::string priv = L::generatePrivateKey();
		std::string pub = L::getPublicKeyFromPrivateKey(priv);
		std::string otherPub = L::getPublicKeyFromPrivateKey(L::generatePrivateKey());
		QByteArray app(64, 'c');

		writeFile(folder + "/private-key.pem", QByteArray::fromStdString(priv));
		writeFile(folder + "/public-key.pem", QByteArray::fromStdString(pub));
		writeFile(folder + "/app-key.txt", app + "\n");
		LicenseTool::ImportResult r = LicenseTool::importKeysFolder(folder);
		TEST_ASSERT(r.ok);
		TEST_ASSERT(r.document.serverKey.privatePem.toStdString() == priv);
		TEST_ASSERT(r.document.serverKey.publicPem.toStdString() == pub);
		TEST_ASSERT(r.document.appKeyHex.toLatin1() == app);
		TEST_ASSERT(r.document.onlineMode && r.plainFiles.size() == 3);
		// the keys folder is named after the instance: the project remembers it
		TEST_ASSERT(r.document.serverInstance == LicenseTool::normalizeInstanceName(QDir(folder).dirName()));
		// the application's own hardware settings are not invented
		TEST_ASSERT(r.document.hardwareSalt.isEmpty() && r.document.hardwareComponents == 0);
		LicenseTool::ProjectDocument parsed;
		TEST_ASSERT(LicenseTool::ProjectDocument::fromJson(r.document.toJson(), parsed));

		// no app-key.txt (setup with --no-app-key): ok, without application key
		QFile::remove(folder + "/app-key.txt");
		LicenseTool::ImportResult noApp = LicenseTool::importKeysFolder(folder);
		TEST_ASSERT(noApp.ok && noApp.document.appKeyHex.isEmpty() && noApp.plainFiles.size() == 2);
		TEST_ASSERT(noApp.notes.join("\n").contains("no app-key.txt"));
		writeFile(folder + "/app-key.txt", app + "\n");

		// public key of another private key
		writeFile(folder + "/public-key.pem", QByteArray::fromStdString(otherPub));
		TEST_ASSERT(!LicenseTool::importKeysFolder(folder).ok);
		writeFile(folder + "/public-key.pem", QByteArray::fromStdString(pub));
		TEST_ASSERT(LicenseTool::importKeysFolder(folder).ok);

		// bad app keys
		for (const char* bad : { "abc", "", "CCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCC" })
		{
			writeFile(folder + "/app-key.txt", bad);
			TEST_ASSERT(!LicenseTool::importKeysFolder(folder).ok);
		}
		writeFile(folder + "/app-key.txt", QByteArray(65, 'c'));
		TEST_ASSERT(!LicenseTool::importKeysFolder(folder).ok);

		// missing file and garbage private key
		writeFile(folder + "/app-key.txt", app);
		QFile::remove(folder + "/public-key.pem");
		TEST_ASSERT(!LicenseTool::importKeysFolder(folder).ok);
		writeFile(folder + "/public-key.pem", QByteArray::fromStdString(pub));
		writeFile(folder + "/private-key.pem", "not a key");
		TEST_ASSERT(!LicenseTool::importKeysFolder(folder).ok);
	}
};

TEST_INSTANTIATE(TST_ProjectImport);

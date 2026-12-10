#pragma once

#include "UnitTest.h"
#include "LicenseManager.h"
#include "ProjectStore.h"
#include <QByteArray>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <functional>
#include <openssl/evp.h>
#include "fixtures/SampleProject.h"

/*
    Tests for the encrypted license project file and the project document model.
    Everything happens in a temporary directory that is removed at the end.
*/

class TST_ProjectStore : public UnitTest::Test
{
	TEST_CLASS(TST_ProjectStore)
public:
	TST_ProjectStore()
		: Test("TST_ProjectStore")
	{
		ADD_TEST(TST_ProjectStore::roundTrip);
		ADD_TEST(TST_ProjectStore::newDocumentKeys);
		ADD_TEST(TST_ProjectStore::wrongPassword);
		ADD_TEST(TST_ProjectStore::tamperedFile);
		ADD_TEST(TST_ProjectStore::newIvOnEverySave);
		ADD_TEST(TST_ProjectStore::changePassword);
		ADD_TEST(TST_ProjectStore::backupFile);
		ADD_TEST(TST_ProjectStore::nothingInPlain);
		ADD_TEST(TST_ProjectStore::shortPassword);
		ADD_TEST(TST_ProjectStore::lockResetsDocument);
		ADD_TEST(TST_ProjectStore::backupDestinations);
		ADD_TEST(TST_ProjectStore::backupFailure);
		ADD_TEST(TST_ProjectStore::invalidSaveKeepsFiles);
		ADD_TEST(TST_ProjectStore::failedOpenKeepsOpenProject);
		ADD_TEST(TST_ProjectStore::changePasswordBackup);
		ADD_TEST(TST_ProjectStore::kdfParameters);
		ADD_TEST(TST_ProjectStore::sampleFixture);
		ADD_TEST(TST_ProjectStore::legacyFlagSurvives);
		ADD_TEST(TST_ProjectStore::trailingNewlineRejected);
		ADD_TEST(TST_ProjectStore::createNeedsKeys);
		ADD_TEST(TST_ProjectStore::modelJson);
		ADD_TEST(TST_ProjectStore::checkProfile);
		ADD_TEST(TST_ProjectStore::serverBackupEnvelope);
	}

private:
	using Store = LicenseTool::ProjectStore;
	using Err = LicenseTool::ProjectStore::Error;
	using Doc = LicenseTool::ProjectDocument;

	static QString pw() { return "correct horse battery"; }
	static const char* secret() { return "TOP-SECRET-MARKER-12345"; }

	static Doc sampleDoc()
	{
		Doc d;
		d.id = "11111111-2222-3333-4444-555555555555";
		d.name = "Test App";
		d.created = "2026-12-10T10:00:00";
		d.onlineMode = true;
		d.hardwareComponents = 19;
		d.hardwareSalt = "test-app";
		d.appKeyHex = QString(64, 'a');
		d.offlineKey.privatePem = "private-offline";
		d.offlineKey.publicPem = "public-offline";
		d.serverKey.privatePem = "private-server";
		d.serverKey.publicPem = "public-server";
		LicenseTool::Property p;
		p.key = "edition.pro";
		p.type = "bool";
		p.defaultValue = "0";
		p.label = "Pro";
		d.properties.append(p);
		LicenseTool::Template t;
		t.name = "Pro, 1 year";
		t.kind = "online";
		t.validDays = 365;
		t.values["edition.pro"] = "1";
		d.templates.append(t);
		LicenseTool::Customer c;
		c.id = "c1";
		c.name = "Alice";
		c.notes = secret();
		d.customers.append(c);
		LicenseTool::LicenseRecord l;
		l.hash = QString(64, 'b');
		l.licenseId = "ABCDE12345ABCDE12345ABCDE";
		l.customerId = "c1";
		l.values["edition.pro"] = "1";
		l.history.append({ "2026-12-10T10:00:00", "created", "" });
		d.licenses.append(l);
		return d;
	}

	static QByteArray readAll(const QString& path)
	{
		QFile f(path);
		return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
	}
	static void writeAll(const QString& path, const QByteArray& data)
	{
		QFile f(path);
		f.open(QIODevice::WriteOnly | QIODevice::Truncate);
		f.write(data);
	}

	// Applies a change to the envelope JSON of a saved file.
	static void tamper(const QString& path, const std::function<void(QJsonObject&)>& change)
	{
		QJsonObject env = QJsonDocument::fromJson(readAll(path)).object();
		change(env);
		writeAll(path, QJsonDocument(env).toJson(QJsonDocument::Compact));
	}
	static void flipByte(QJsonObject& env, const QString& field, bool last)
	{
		QByteArray b = QByteArray::fromBase64(env[field].toString().toLatin1());
		int pos = last ? b.size() - 1 : 0;
		b[pos] = static_cast<char>(b[pos] ^ 0x01);
		env[field] = QString::fromLatin1(b.toBase64());
	}

	TEST_FUNCTION(roundTrip)
	{
		TEST_START;
		QTemporaryDir dir;
		TEST_ASSERT(dir.isValid());
		QString path = dir.filePath("p.lmproj");
		Store a;
		TEST_ASSERT(a.create(path, sampleDoc(), pw()) == Err::none);
		a.lock();
		TEST_ASSERT(!a.isOpen());
		Store b;
		TEST_ASSERT(b.open(path, pw()) == Err::none);
		TEST_ASSERT(b.document().toJson() == sampleDoc().toJson());
		// existing file is not overwritten by create
		TEST_ASSERT(Store().create(path, sampleDoc(), pw()) == Err::exists);
	}

	TEST_FUNCTION(newDocumentKeys)
	{
		TEST_START;
		Doc both = Store::newDocument("My App", true, true);
		TEST_ASSERT(!both.offlineKey.privatePem.isEmpty() && !both.offlineKey.publicPem.isEmpty());
		TEST_ASSERT(!both.serverKey.privatePem.isEmpty() && !both.serverKey.publicPem.isEmpty());
		TEST_ASSERT(both.appKeyHex.size() == 64);
		TEST_ASSERT(both.offlineKey.privatePem != both.serverKey.privatePem);
		TEST_ASSERT(LicenseManager::License::getPublicKeyFromPrivateKey(both.offlineKey.privatePem.toStdString()) ==
					both.offlineKey.publicPem.toStdString());
		Doc offlineOnly = Store::newDocument("My App", true, false);
		TEST_ASSERT(offlineOnly.serverKey.privatePem.isEmpty() && !offlineOnly.offlineKey.privatePem.isEmpty());
		TEST_ASSERT(offlineOnly.appKeyHex.size() == 64);
		Doc parsed;
		TEST_ASSERT(Doc::fromJson(both.toJson(), parsed));
	}

	TEST_FUNCTION(wrongPassword)
	{
		TEST_START;
		QTemporaryDir dir;
		QString path = dir.filePath("p.lmproj");
		TEST_ASSERT(Store().create(path, sampleDoc(), pw()) == Err::none);
		Store s;
		TEST_ASSERT(s.open(path, "another password!") == Err::wrongPasswordOrDamaged);
		TEST_ASSERT(!s.isOpen());
		TEST_ASSERT(s.document().name.isEmpty());
	}

	TEST_FUNCTION(tamperedFile)
	{
		TEST_START;
		QTemporaryDir dir;
		QString path = dir.filePath("p.lmproj");
		TEST_ASSERT(Store().create(path, sampleDoc(), pw()) == Err::none);
		QByteArray original = readAll(path);

		struct Case { const char* name; std::function<void(QJsonObject&)> change; };
		const Case cases[] = {
			{ "ciphertext", [](QJsonObject& e) { flipByte(e, "data", false); } },
			{ "tag",        [](QJsonObject& e) { flipByte(e, "data", true); } },
			{ "iv",         [](QJsonObject& e) { flipByte(e, "iv", false); } },
			{ "salt",       [](QJsonObject& e) { QJsonObject k = e["kdf"].toObject(); QByteArray b = QByteArray::fromBase64(k["salt"].toString().toLatin1()); b[0] = static_cast<char>(b[0] ^ 1); k["salt"] = QString::fromLatin1(b.toBase64()); e["kdf"] = k; } },
			{ "N",          [](QJsonObject& e) { QJsonObject k = e["kdf"].toObject(); k["N"] = 65536; e["kdf"] = k; } },
			{ "r",          [](QJsonObject& e) { QJsonObject k = e["kdf"].toObject(); k["r"] = 4; e["kdf"] = k; } },
			{ "p",          [](QJsonObject& e) { QJsonObject k = e["kdf"].toObject(); k["p"] = 2; e["kdf"] = k; } },
			{ "kdf extra",  [](QJsonObject& e) { QJsonObject k = e["kdf"].toObject(); k["x"] = 1; e["kdf"] = k; } },
			{ "magic",      [](QJsonObject& e) { e["magic"] = QString("LMPROK"); } },
			{ "format",     [](QJsonObject& e) { e["format"] = 2; } },
			{ "cipher",     [](QJsonObject& e) { e["cipher"] = QString("AES-128-GCM"); } },
			{ "unknown field", [](QJsonObject& e) { e["extra"] = 1; } },
			{ "N too small", [](QJsonObject& e) { QJsonObject k = e["kdf"].toObject(); k["N"] = 16384; e["kdf"] = k; } },
			{ "N too large", [](QJsonObject& e) { QJsonObject k = e["kdf"].toObject(); k["N"] = 524288; e["kdf"] = k; } },
		};
		for (const Case& c : cases)
		{
			writeAll(path, original);
			tamper(path, c.change);
			Store s;
			Err err = s.open(path, pw());
			TEST_MESSAGE(std::string("tampered: ") + c.name);
			TEST_ASSERT(err == Err::wrongPasswordOrDamaged);
			TEST_ASSERT(!s.isOpen());
		}
		// garbage and truncated files
		writeAll(path, "not json");
		TEST_ASSERT(Store().open(path, pw()) == Err::wrongPasswordOrDamaged);
		writeAll(path, original.left(original.size() / 2));
		TEST_ASSERT(Store().open(path, pw()) == Err::wrongPasswordOrDamaged);
		// the untouched file still opens
		writeAll(path, original);
		TEST_ASSERT(Store().open(path, pw()) == Err::none);
	}

	TEST_FUNCTION(newIvOnEverySave)
	{
		TEST_START;
		QTemporaryDir dir;
		QString path = dir.filePath("p.lmproj");
		Store s;
		TEST_ASSERT(s.create(path, sampleDoc(), pw()) == Err::none);
		QByteArray first = readAll(path);
		TEST_ASSERT(s.save() == Err::none);
		QByteArray second = readAll(path);
		TEST_ASSERT(first != second);
		QString iv1 = QJsonDocument::fromJson(first).object()["iv"].toString();
		QString iv2 = QJsonDocument::fromJson(second).object()["iv"].toString();
		TEST_ASSERT(iv1 != iv2);
		TEST_ASSERT(Store().open(path, pw()) == Err::none);
	}

	TEST_FUNCTION(changePassword)
	{
		TEST_START;
		QTemporaryDir dir;
		QString path = dir.filePath("p.lmproj");
		Store s;
		TEST_ASSERT(s.create(path, sampleDoc(), pw()) == Err::none);
		TEST_ASSERT(s.changePassword(pw(), "short") == Err::passwordTooShort);
		TEST_ASSERT(s.changePassword("not the password", "a brand new password") == Err::wrongPasswordOrDamaged);
		TEST_ASSERT(s.changePassword(pw(), "a brand new password") == Err::none);
		TEST_ASSERT(Store().open(path, pw()) == Err::wrongPasswordOrDamaged);
		Store t;
		TEST_ASSERT(t.open(path, "a brand new password") == Err::none);
		TEST_ASSERT(t.document().toJson() == sampleDoc().toJson());
	}

	TEST_FUNCTION(backupFile)
	{
		TEST_START;
		QTemporaryDir dir;
		QString path = dir.filePath("p.lmproj");
		Store s;
		TEST_ASSERT(s.create(path, sampleDoc(), pw()) == Err::none);
		QByteArray v1 = readAll(path);
		TEST_ASSERT(!QFile::exists(path + ".bak"));
		s.document().name = "Renamed";
		TEST_ASSERT(s.save() == Err::none);
		TEST_ASSERT(readAll(path + ".bak") == v1);
		Store old;
		TEST_ASSERT(old.open(path + ".bak", pw()) == Err::none);
		TEST_ASSERT(old.document().name == "Test App");

		// explicit backup export
		QString dest = dir.filePath("export.lmproj");
		TEST_ASSERT(s.exportBackup(dest) == Err::none);
		TEST_ASSERT(!s.document().lastBackup.isEmpty());
		Store b;
		TEST_ASSERT(b.open(dest, pw()) == Err::none);
	}

	TEST_FUNCTION(nothingInPlain)
	{
		TEST_START;
		QTemporaryDir dir;
		QString path = dir.filePath("p.lmproj");
		Store s;
		Doc d = sampleDoc();
		TEST_ASSERT(s.create(path, d, pw()) == Err::none);
		QByteArray bytes = readAll(path);
		TEST_ASSERT(!bytes.isEmpty());
		TEST_ASSERT(!bytes.contains(secret()));
		TEST_ASSERT(!bytes.contains("Alice"));
		TEST_ASSERT(!bytes.contains("private-offline"));
		// no other file appeared next to it
		TEST_ASSERT(QDir(dir.path()).entryList(QDir::Files).size() == 1);
	}

	TEST_FUNCTION(shortPassword)
	{
		TEST_START;
		QTemporaryDir dir;
		QString path = dir.filePath("p.lmproj");
		Store s;
		TEST_ASSERT(s.create(path, sampleDoc(), "123456789") == Err::passwordTooShort);   // 9 characters
		TEST_ASSERT(!QFile::exists(path));
		TEST_ASSERT(s.create(path, sampleDoc(), "1234567890") == Err::none);              // 10 characters
	}

	TEST_FUNCTION(lockResetsDocument)
	{
		TEST_START;
		QTemporaryDir dir;
		Store s;
		TEST_ASSERT(s.create(dir.filePath("p.lmproj"), sampleDoc(), pw()) == Err::none);
		s.lock();
		TEST_ASSERT(!s.isOpen());
		TEST_ASSERT(s.document().appKeyHex.isEmpty() && s.document().customers.isEmpty());
		TEST_ASSERT(s.save() == Err::notOpen);
	}

	TEST_FUNCTION(backupDestinations)
	{
		TEST_START;
		QTemporaryDir dir;
		QString path = dir.filePath("p.lmproj");
		Store s;
		TEST_ASSERT(s.create(path, sampleDoc(), pw()) == Err::none);
		TEST_ASSERT(s.save() == Err::none);   // creates the .bak
		QByteArray bak = readAll(path + ".bak");
		TEST_ASSERT(!bak.isEmpty());

		QString native = QDir::toNativeSeparators(path);
		const QString same[] = {
			path,
			path + ".bak",
			dir.path() + "/sub/../p.lmproj",
			native.toUpper().replace(".LMPROJ", ".lmproj"),
			QDir::toNativeSeparators(path + ".bak"),
		};
		for (const QString& dest : same)
		{
			TEST_ASSERT(s.exportBackup(dest) == Err::invalidDestination);
			TEST_ASSERT(s.document().lastBackup.isEmpty());
		}
		TEST_ASSERT(readAll(path + ".bak") == bak);
		TEST_ASSERT(Store().open(path, pw()) == Err::none);
	}

	TEST_FUNCTION(backupFailure)
	{
		TEST_START;
		QTemporaryDir dir;
		QString path = dir.filePath("p.lmproj");
		Store s;
		TEST_ASSERT(s.create(path, sampleDoc(), pw()) == Err::none);
		// destination in a folder that does not exist
		TEST_ASSERT(s.exportBackup(dir.filePath("nofolder/b.lmproj")) == Err::ioError);
		TEST_ASSERT(s.document().lastBackup.isEmpty());

		// an existing backup survives a failed export (read-only target: the atomic replace fails)
		QString dest = dir.filePath("b.lmproj");
		TEST_ASSERT(s.exportBackup(dest) == Err::none);
		QByteArray good = readAll(dest);
		QString dateBefore = s.document().lastBackup;
		QFile::setPermissions(dest, QFile::ReadOwner);
		Err e = s.exportBackup(dest);
		QFile::setPermissions(dest, QFile::ReadOwner | QFile::WriteOwner);
		TEST_ASSERT(e == Err::ioError);
		TEST_ASSERT(readAll(dest) == good);
		TEST_ASSERT(s.document().lastBackup == dateBefore);
	}

	TEST_FUNCTION(invalidSaveKeepsFiles)
	{
		TEST_START;
		QTemporaryDir dir;
		QString path = dir.filePath("p.lmproj");
		Store s;
		TEST_ASSERT(s.create(path, sampleDoc(), pw()) == Err::none);
		TEST_ASSERT(s.save() == Err::none);
		QByteArray file = readAll(path), bak = readAll(path + ".bak");

		s.document().licenses[0].hash = "";   // the reader would refuse this
		TEST_ASSERT(s.save() == Err::invalidDocument);
		TEST_ASSERT(!s.detail().isEmpty());
		TEST_ASSERT(readAll(path) == file);
		TEST_ASSERT(readAll(path + ".bak") == bak);
		s.document().licenses[0].hash = QString(64, 'b');
		TEST_ASSERT(s.save() == Err::none);
	}

	TEST_FUNCTION(failedOpenKeepsOpenProject)
	{
		TEST_START;
		QTemporaryDir dir;
		Store s, other;
		TEST_ASSERT(s.create(dir.filePath("a.lmproj"), sampleDoc(), pw()) == Err::none);
		TEST_ASSERT(other.create(dir.filePath("b.lmproj"), sampleDoc(), "another good password") == Err::none);
		s.document().name = "unsaved edit";
		TEST_ASSERT(s.open(dir.filePath("b.lmproj"), pw()) == Err::wrongPasswordOrDamaged);
		TEST_ASSERT(s.isOpen());
		TEST_ASSERT(s.path() == dir.filePath("a.lmproj"));
		TEST_ASSERT(s.document().name == "unsaved edit");
		TEST_ASSERT(s.save() == Err::none);   // the key is still the one of project A
	}

	TEST_FUNCTION(changePasswordBackup)
	{
		TEST_START;
		QTemporaryDir dir;
		QString path = dir.filePath("p.lmproj");
		Store s;
		TEST_ASSERT(s.create(path, sampleDoc(), pw()) == Err::none);
		TEST_ASSERT(s.save() == Err::none);
		TEST_ASSERT(s.changePassword(pw(), "a brand new password") == Err::none);
		TEST_ASSERT(Store().open(path + ".bak", pw()) == Err::wrongPasswordOrDamaged);
		TEST_ASSERT(Store().open(path + ".bak", "a brand new password") == Err::none);
	}

	// A file written by "another implementation" (this helper) with a chosen N.
	static QByteArray makeEnvelope(const QByteArray& plain, const QString& password, quint64 N)
	{
		QByteArray salt(16, '\x11'), iv(12, '\x22'), pwb = password.toUtf8(), key(32, '\0');
		EVP_PBE_scrypt(pwb.constData(), pwb.size(), reinterpret_cast<const unsigned char*>(salt.constData()), salt.size(),
					   N, 8, 1, 512ULL * 1024 * 1024, reinterpret_cast<unsigned char*>(key.data()), key.size());
		QJsonObject kdf;
		kdf["name"] = QString("scrypt");
		kdf["N"] = static_cast<double>(N);
		kdf["r"] = 8;
		kdf["p"] = 1;
		kdf["salt"] = QString::fromLatin1(salt.toBase64());
		QByteArray aad = QByteArray("LMPROJ\n1\n") + QJsonDocument(kdf).toJson(QJsonDocument::Compact);
		QByteArray out(plain.size(), '\0'), tag(16, '\0');
		int len = 0;
		EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
		EVP_EncryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, nullptr, nullptr);
		EVP_EncryptInit_ex(ctx, nullptr, nullptr, reinterpret_cast<const unsigned char*>(key.constData()),
						   reinterpret_cast<const unsigned char*>(iv.constData()));
		EVP_EncryptUpdate(ctx, nullptr, &len, reinterpret_cast<const unsigned char*>(aad.constData()), aad.size());
		EVP_EncryptUpdate(ctx, reinterpret_cast<unsigned char*>(out.data()), &len,
						  reinterpret_cast<const unsigned char*>(plain.constData()), plain.size());
		EVP_EncryptFinal_ex(ctx, reinterpret_cast<unsigned char*>(out.data()) + len, &len);
		EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, 16, tag.data());
		EVP_CIPHER_CTX_free(ctx);
		QJsonObject env;
		env["magic"] = QString("LMPROJ");
		env["format"] = 1;
		env["kdf"] = kdf;
		env["cipher"] = QString("AES-256-GCM");
		env["iv"] = QString::fromLatin1(iv.toBase64());
		env["data"] = QString::fromLatin1((out + tag).toBase64());
		return QJsonDocument(env).toJson(QJsonDocument::Compact);
	}

	TEST_FUNCTION(kdfParameters)
	{
		TEST_START;
		QTemporaryDir dir;
		QString path = dir.filePath("p.lmproj");
		QByteArray plain = QJsonDocument(sampleDoc().toJson()).toJson(QJsonDocument::Compact);
		// the reader accepts the lower N of an older file, and reads what an independent writer made
		writeAll(path, makeEnvelope(plain, pw(), 32768));
		Store s;
		TEST_ASSERT(s.open(path, pw()) == Err::none);
		TEST_ASSERT(s.document().toJson() == sampleDoc().toJson());
		// N outside the accepted set is refused before any key derivation, like a wrong password
		writeAll(path, makeEnvelope(plain, pw(), 16384));
		TEST_ASSERT(Store().open(path, pw()) == Err::wrongPasswordOrDamaged);
		QJsonObject env = QJsonDocument::fromJson(readAll(path)).object();
		QJsonObject kdf = env["kdf"].toObject();
		kdf["N"] = 524288;
		env["kdf"] = kdf;
		writeAll(path, QJsonDocument(env).toJson(QJsonDocument::Compact));
		TEST_ASSERT(Store().open(path, pw()) == Err::wrongPasswordOrDamaged);
		// open an N = 32768 file, change something, save: the file is upgraded and stays openable
		writeAll(path, makeEnvelope(plain, pw(), 32768));
		QByteArray oldFile = readAll(path);
		{
			Store up;
			TEST_ASSERT(up.open(path, pw()) == Err::none);
			TEST_ASSERT(readAll(path) == oldFile);   // open() writes nothing
			up.document().name = "Changed";
			TEST_ASSERT(up.save() == Err::none);
		}
		TEST_ASSERT(QJsonDocument::fromJson(readAll(path)).object()["kdf"].toObject()["N"].toInt() == 131072);
		Store again;
		TEST_ASSERT(again.open(path, pw()) == Err::none);
		TEST_ASSERT(again.document().name == "Changed");
		TEST_ASSERT(readAll(path + ".bak") == oldFile);
		Store bak;
		TEST_ASSERT(bak.open(path + ".bak", pw()) == Err::none);
		TEST_ASSERT(bak.document().name == "Test App");

		// change the password of an N = 32768 file
		writeAll(path, makeEnvelope(plain, pw(), 32768));
		{
			Store cp;
			TEST_ASSERT(cp.open(path, pw()) == Err::none);
			TEST_ASSERT(cp.changePassword(pw(), "a brand new password") == Err::none);
		}
		TEST_ASSERT(Store().open(path, pw()) == Err::wrongPasswordOrDamaged);
		TEST_ASSERT(Store().open(path, "a brand new password") == Err::none);

		// and a newly written file uses N = 131072
		TEST_ASSERT(Store().create(dir.filePath("n.lmproj"), sampleDoc(), pw()) == Err::none);
		TEST_ASSERT(QJsonDocument::fromJson(readAll(dir.filePath("n.lmproj"))).object()["kdf"].toObject()["N"].toInt() == 131072);
	}

	// sampleProject_envelope was written once by this product code (password sampleProject_password).
	// It pins the AAD bytes and the envelope against differences of the Qt JSON serializer.
	TEST_FUNCTION(sampleFixture)
	{
		TEST_START;
		QTemporaryDir dir;
		QString path = dir.filePath("sample.lmproj");
		writeAll(path, sampleProject_envelope);
		Store s;
		TEST_ASSERT(s.open(path, sampleProject_password) == Err::none);
		TEST_ASSERT(s.document().name == "Fixture Project");
		TEST_ASSERT(s.document().licenses.size() == 1);
	}

	TEST_FUNCTION(legacyFlagSurvives)
	{
		TEST_START;
		QTemporaryDir dir;
		QString path = dir.filePath("p.lmproj");
		Doc d = sampleDoc();
		d.licenses[0].legacy = true;
		Store s;
		TEST_ASSERT(s.create(path, d, pw()) == Err::none);
		Store t;
		TEST_ASSERT(t.open(path, pw()) == Err::none);
		TEST_ASSERT(t.document().licenses[0].legacy);
		TEST_ASSERT(!sampleDoc().licenses[0].legacy);
	}

	TEST_FUNCTION(trailingNewlineRejected)
	{
		TEST_START;
		Doc d = sampleDoc(), back;
		QJsonObject badKey = d.toJson();
		QJsonArray props = badKey["properties"].toArray();
		QJsonObject p = props[0].toObject();
		p["key"] = QString("edition.pro\n");
		props[0] = p;
		badKey["properties"] = props;
		TEST_ASSERT(!Doc::fromJson(badKey, back));
		TEST_ASSERT(!LicenseTool::isValidPropertyKey("edition.pro\n"));
		QJsonObject badApp = d.toJson();
		QJsonObject keys = badApp["keys"].toObject();
		keys["appKeyHex"] = QString(64, 'a') + "\n";
		badApp["keys"] = keys;
		TEST_ASSERT(!Doc::fromJson(badApp, back));
	}

	TEST_FUNCTION(createNeedsKeys)
	{
		TEST_START;
		QTemporaryDir dir;
		Doc d = sampleDoc();
		d.serverKey = LicenseTool::KeyPair();   // online mode without its keys
		QString path = dir.filePath("p.lmproj");
		TEST_ASSERT(Store().create(path, d, pw()) == Err::invalidDocument);
		TEST_ASSERT(!QFile::exists(path));
	}

	// The server backup file (LMSRVBAK): the project's envelope with another magic.
	TEST_FUNCTION(serverBackupEnvelope)
	{
		TEST_START;
		QTemporaryDir dir;
		QString path = dir.filePath("p.lmproj");
		Store s;
		TEST_ASSERT(s.create(path, sampleDoc(), pw()) == Err::none);
		const QByteArray sql = "INSERT INTO \"releases\" (\"license_hash\",\"released_at\") VALUES('h','2026-01-05');\n";
		const QString magic = Store::serverBackupMagic();
		TEST_ASSERT(magic == "LMSRVBAK");
		QByteArray file, plain;
		TEST_ASSERT(s.encryptBlob(magic, sql, file) == Err::none);
		TEST_ASSERT(!file.contains("INSERT") && !file.contains("releases"));   // nothing in plain
		TEST_ASSERT(QJsonDocument::fromJson(file).object().value("magic").toString() == "LMSRVBAK");
		// the same text gets a new IV every time
		QByteArray file2;
		TEST_ASSERT(s.encryptBlob(magic, sql, file2) == Err::none && file2 != file);
		// round trip with the project password, also without the project open
		TEST_ASSERT(Store::decryptBlob(magic, file, pw(), plain) == Err::none && plain == sql);
		s.lock();
		QByteArray none;
		TEST_ASSERT(s.encryptBlob(magic, sql, none) == Err::notOpen);
		// wrong password, wrong magic (a project file is no backup and the other way round), tampered files
		plain.clear();
		TEST_ASSERT(Store::decryptBlob(magic, file, "another password!", plain) == Err::wrongPasswordOrDamaged && plain.isEmpty());
		TEST_ASSERT(Store::decryptBlob(magic, readAll(path), pw(), plain) == Err::wrongPasswordOrDamaged);
		TEST_ASSERT(Store::decryptBlob("LMPROJ", file, pw(), plain) == Err::wrongPasswordOrDamaged);
		writeAll(path, file);
		TEST_ASSERT(Store().open(path, pw()) == Err::wrongPasswordOrDamaged);   // not a project
		const char* fields[] = { "data", "iv" };
		for (const char* field : fields)
		{
			writeAll(path, file);
			tamper(path, [&](QJsonObject& e) { flipByte(e, field, false); });
			TEST_ASSERT(Store::decryptBlob(magic, readAll(path), pw(), plain) == Err::wrongPasswordOrDamaged);
		}
		writeAll(path, file);
		tamper(path, [](QJsonObject& e) { e["magic"] = QString("LMSRVBAX"); });
		TEST_ASSERT(Store::decryptBlob(magic, readAll(path), pw(), plain) == Err::wrongPasswordOrDamaged);
		TEST_ASSERT(Store::decryptBlob(magic, file.left(file.size() / 2), pw(), plain) == Err::wrongPasswordOrDamaged);
		TEST_ASSERT(Store::decryptBlob(magic, "garbage", pw(), plain) == Err::wrongPasswordOrDamaged);
		// header line: project, instance and time travel inside the sealed text; a file without it is refused
		const QByteArray withHeader = Store::serverBackupPlain(sampleDoc(), "my-app", sql);
		QJsonObject header;
		QByteArray body;
		TEST_ASSERT(Store::splitServerBackup(withHeader, header, body) && body == sql);
		TEST_ASSERT(header.value("project").toString() == sampleDoc().id && header.value("instance").toString() == "my-app" && header.value("created").toString().size() == 19);
		TEST_ASSERT(!Store::splitServerBackup(sql, header, body) && !Store::splitServerBackup("{}\nx", header, body) && !Store::splitServerBackup("", header, body));
		// the project's lastServerBackup date survives the document round trip, files without it still read
		Doc d = sampleDoc();
		d.lastServerBackup = "2026-12-10T10:00:00";
		Doc back;
		TEST_ASSERT(Doc::fromJson(d.toJson(), back) && back.lastServerBackup == d.lastServerBackup);
		QJsonObject j = sampleDoc().toJson();
		QJsonObject project = j.value("project").toObject();
		project.remove("lastServerBackup");
		j.insert("project", project);
		TEST_ASSERT(Doc::fromJson(j, back) && back.lastServerBackup.isEmpty());
	}

	TEST_FUNCTION(modelJson)
	{
		TEST_START;
		Doc d = sampleDoc();
		Doc back;
		QString error;
		TEST_ASSERT(Doc::fromJson(d.toJson(), back, &error));
		TEST_ASSERT(back.toJson() == d.toJson());

		QJsonObject wrongFormat = d.toJson();
		wrongFormat["format"] = 3;
		TEST_ASSERT(!Doc::fromJson(wrongFormat, back, &error));
		QJsonObject noFormat = d.toJson();
		noFormat.remove("format");
		TEST_ASSERT(!Doc::fromJson(noFormat, back, &error));
		QJsonObject badShape = d.toJson();
		badShape["properties"] = QString("nope");
		TEST_ASSERT(!Doc::fromJson(badShape, back, &error));
		QJsonObject badKey = d.toJson();
		QJsonArray props = badKey["properties"].toArray();
		QJsonObject p = props[0].toObject();
		p["key"] = QString("Bad Key");
		props[0] = p;
		badKey["properties"] = props;
		TEST_ASSERT(!Doc::fromJson(badKey, back, &error));
		QJsonObject badApp = d.toJson();
		QJsonObject keys = badApp["keys"].toObject();
		keys["appKeyHex"] = QString("xyz");
		badApp["keys"] = keys;
		TEST_ASSERT(!Doc::fromJson(badApp, back, &error));
	}

	TEST_FUNCTION(checkProfile)
	{
		TEST_START;
		Doc d = sampleDoc();
		d.checks.time = "required";
		d.checks.binding = "required";
		d.checks.tpmKey = "preferred";
		d.checks.clock = false;
		d.checks.clockRegistry = true;
		d.checks.tpmClock = true;
		d.checks.onlineComponents = 0x1FF;
		Doc back;
		QString error;
		TEST_ASSERT(Doc::fromJson(d.toJson(), back, &error));
		TEST_ASSERT(back.checks.time == "required" && back.checks.binding == "required" && back.checks.tpmKey == "preferred");
		TEST_ASSERT(!back.checks.clock && back.checks.clockRegistry && back.checks.tpmClock && back.checks.onlineComponents == 0x1FF);

		// missing object: defaults (an old file)
		QJsonObject j = d.toJson();
		QJsonObject project = j["project"].toObject();
		project.remove("checks");
		j["project"] = project;
		TEST_ASSERT(Doc::fromJson(j, back, &error));
		TEST_ASSERT(back.checks.time == "optional" && back.checks.binding == "optional" && back.checks.tpmKey == "off");
		TEST_ASSERT(back.checks.clock && !back.checks.clockRegistry && !back.checks.tpmClock && back.checks.onlineComponents == 0);

		auto withChecks = [&](const char* k, const QJsonValue& v) {
			QJsonObject jj = d.toJson();
			QJsonObject pr = jj["project"].toObject();
			QJsonObject c = pr["checks"].toObject();
			c[k] = v;
			pr["checks"] = c;
			jj["project"] = pr;
			return jj;
		};
		TEST_ASSERT(!Doc::fromJson(withChecks("time", QString("sometimes")), back, &error));
		TEST_ASSERT(!Doc::fromJson(withChecks("binding", QString("maybe")), back, &error));
		TEST_ASSERT(!Doc::fromJson(withChecks("tpmKey", QString("on")), back, &error));
		TEST_ASSERT(!Doc::fromJson(withChecks("onlineComponents", 0x200), back, &error));
		// a TPM key without binding is refused
		d.checks.binding = "off";
		TEST_ASSERT(!Doc::fromJson(d.toJson(), back, &error) && error.contains("binding"));
		d.checks.binding = "required";
		QJsonObject hw = d.toJson();
		QJsonObject pr = hw["project"].toObject();
		QJsonObject h = pr["hardware"].toObject();
		h["components"] = 0x200;
		pr["hardware"] = h;
		hw["project"] = pr;
		TEST_ASSERT(!Doc::fromJson(hw, back, &error));
	}
};

TEST_INSTANTIATE(TST_ProjectStore);

#include "ProjectImport.h"
#include "OnlineOps.h"

#include "LicenseManager.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QUuid>

namespace LicenseTool
{
	namespace
	{
		const qint64 kMaxImportFile = 1024 * 1024;

		QString nowIso() { return QDateTime::currentDateTimeUtc().toString("yyyy-MM-ddTHH:mm:ss"); }

		ImportResult fail(const QString& message)
		{
			ImportResult r;
			r.error = message;
			return r;
		}

		bool readSmallFile(const QString& path, QByteArray& out)
		{
			QFile f(path);
			if (!f.open(QIODevice::ReadOnly) || f.size() > kMaxImportFile)
				return false;
			out = f.readAll();
			return true;
		}

		QString sha256Hex(const QByteArray& data)
		{
			return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
		}

		QString stripWhitespace(QString s)
		{
			return s.remove(QRegularExpression("\\s"));
		}

		// Base document of an import: no keys generated, only what the old data provides.
		ProjectDocument baseDocument(const QString& name, bool offline, bool online)
		{
			ProjectDocument d;
			d.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
			d.name = name;
			d.created = nowIso();
			d.changedAt = d.created;
			d.offlineMode = offline;
			d.onlineMode = online;
			d.hardwareComponents = static_cast<int>(LicenseManager::HardwareId::Default);
			d.hardwareSalt = defaultHardwareSalt(name, d.id);
			return d;
		}
	}

	QString convertPropertyKey(const QString& name)
	{
		QString k = name.toLower();
		k.replace(QRegularExpression("[^a-z0-9_.]"), "_");
		if (k.isEmpty() || k[0] < 'a' || k[0] > 'z')
			k = "p_" + k;
		if (k.startsWith("lm."))
			k[2] = '_';
		return k.left(40);
	}

	ImportResult importOldProject(const QString& folder)
	{
		QDir dir(folder);
		if (!dir.exists())
			return fail("The folder does not exist");

		QString jsonPath = dir.filePath(dir.dirName() + ".json");
		if (!QFile::exists(jsonPath))
		{
			QStringList jsons = dir.entryList(QStringList() << "*.json", QDir::Files, QDir::Name);
			if (jsons.size() != 1)
				return fail("No project file <name>.json found in the folder");
			jsonPath = dir.filePath(jsons.first());
		}
		QByteArray bytes;
		if (!readSmallFile(jsonPath, bytes))
			return fail("The project file cannot be read");
		QJsonDocument jd = QJsonDocument::fromJson(bytes);
		wipeBytes(bytes);
		if (!jd.isObject() || !jd.object().value("privateKey").isString())
			return fail("The project file is not an old generator project");
		QJsonObject json = jd.object();

		std::string priv = json.value("privateKey").toString().toStdString();
		std::string pub = LicenseManager::License::getPublicKeyFromPrivateKey(priv);
		if (pub.empty())
		{
			wipeStd(priv);
			return fail("The private key in the project file is not valid");
		}

		ImportResult r;
		QString name = json.value("name").toString();
		if (name.isEmpty())
			name = dir.dirName();
		ProjectDocument& d = r.document;
		d = baseDocument(name, true, false);
		d.offlineKey.privatePem = QString::fromStdString(priv);
		d.offlineKey.publicPem = QString::fromStdString(pub);
		wipeStd(priv);
		{
			std::string app = LicenseManager::License::generateAppKey();
			d.appKeyHex = QString::fromStdString(app);
			wipeStd(app);
		}
		r.notes << "A new application key was created for this project.";
		if (json.contains("publicKey") &&
			stripWhitespace(json.value("publicKey").toString()) != stripWhitespace(d.offlineKey.publicPem))
			r.notes << "The public key stored in the old project file does not belong to its private key; the one derived from the private key is used.";

		// Parameters -> text properties
		QMap<QString, QString> keyOfParam;   // old parameter name -> property key
		QJsonArray entries = json.value("entries").toArray();
		for (const QJsonValue& ev : entries)
		{
			QJsonObject e = ev.toObject();
			QString param = e.value("paramName").toString();
			QString value = e.value("paramValue").toString();
			if (keyOfParam.contains(param))
			{
				r.notes << QString("Parameter '%1' appears twice, the first one was used.").arg(param);
				continue;
			}
			if (d.properties.size() >= 64)
			{
				r.notes << QString("Parameter '%1' skipped: a project holds at most 64 properties.").arg(param);
				continue;
			}
			QString key = convertPropertyKey(param);
			if (key != param)
				r.notes << QString("Parameter '%1' became property '%2'.").arg(param, key);
			QString unique = key;
			for (int n = 2;; ++n)
			{
				bool taken = false;
				for (const Property& p : d.properties)
					taken = taken || p.key == unique;
				if (!taken)
					break;
				QString suffix = "_" + QString::number(n);
				unique = key.left(40 - suffix.size()) + suffix;
			}
			if (unique != key)
				r.notes << QString("Property key '%1' was already taken, parameter '%2' became '%3'.").arg(key, param, unique);
			if (value.size() > 256)
			{
				value = value.left(256);
				r.notes << QString("The value of '%1' was cut to 256 characters.").arg(param);
			}
			Property p;
			p.key = unique;
			p.type = "text";
			p.defaultValue = value;
			p.label = param;
			p.addedAt = nowIso();
			d.properties.append(p);
			keyOfParam[param] = unique;
		}

		// Licenses: stored as they are, not signed again
		QDir licDir(dir.filePath("licenses"));
		QStringList files = licDir.entryList(QStringList() << "*.lic", QDir::Files, QDir::Name);
		QStringList recordFile, recordIssued;   // parallel to d.licenses
		int legacyCount = 0;
		for (const QString& fileName : files)
		{
			QByteArray text;
			if (!readSmallFile(licDir.filePath(fileName), text))
			{
				r.notes << QString("License file '%1' skipped: it cannot be read or is too large.").arg(fileName);
				continue;
			}
			LicenseManager::License lic;
			if (!lic.loadFromString(text.toStdString()) || (lic.getSchema() != 2 && lic.getSchema() != 3))
			{
				r.notes << QString("License file '%1' skipped: it is not a license file.").arg(fileName);
				continue;
			}
			// A file with a license id is in the current format and must verify. A file without
			// one comes from the old generator, cannot be verified with today's scheme and is
			// taken over unchecked as a legacy record.
			if (!lic.getLicenseId().empty() && !lic.isVerified(d.offlineKey.publicPem.toStdString()))
			{
				r.notes << QString("License file '%1' skipped: its signature does not match the project's key.").arg(fileName);
				continue;
			}
			LicenseRecord rec;
			rec.kind = "offline";
			rec.licenseId = QString::fromStdString(lic.getLicenseId());
			rec.legacy = rec.licenseId.isEmpty();
			rec.hash = sha256Hex(rec.legacy ? text : rec.licenseId.toUtf8());
			QString issued = QString::fromStdString(lic.getIssuedAt());
			for (const auto& kv : lic.getLicenseData())
			{
				QString k = QString::fromStdString(kv.first);
				if (keyOfParam.contains(k))
					rec.values[keyOfParam[k]] = QString::fromStdString(kv.second);
				else
					r.notes << QString("License file '%1' contains the data key '%2', which is not a project parameter; it stays in the file only.").arg(fileName, k);
			}
			rec.seats = 1;
			rec.validFrom = QString::fromStdString(lic.getValidFrom());
			rec.validUntil = QString::fromStdString(lic.getValidUntil());
			rec.hardwareId = QString::fromStdString(lic.getHardwareId());
			rec.wrappedKey = !lic.getWrappedKey().empty();
			rec.file = QString::fromUtf8(text);
			rec.createdAt = nowIso();
			rec.history.append({ nowIso(), "imported", fileName });

			int same = -1;
			for (int i = 0; i < d.licenses.size(); ++i)
				if (d.licenses[i].hash == rec.hash)
					same = i;
			if (same >= 0)
			{
				// Same license id twice: keep the one issued last.
				bool newer = issued > recordIssued[same];
				r.notes << QString("License files '%1' and '%2' have the same license id; kept '%3' (issued last).")
							   .arg(recordFile[same], fileName, newer ? fileName : recordFile[same]);
				if (!newer)
					continue;
				d.licenses[same] = rec;
				recordFile[same] = fileName;
				recordIssued[same] = issued;
				continue;
			}
			if (rec.legacy)
				++legacyCount;
			d.licenses.append(rec);
			recordFile << fileName;
			recordIssued << issued;
		}

		if (legacyCount > 0)
			r.notes << QString("%1 license file(s) without a license id (made by the old generator) were imported as legacy records without a signature check.").arg(legacyCount);
		r.plainFiles << QDir::toNativeSeparators(dir.absolutePath());
		r.notes << QString("The old project folder still holds the private key in plain text. Delete it by hand: %1").arg(r.plainFiles.first());
		r.ok = true;
		return r;
	}

	ImportResult importKeysFolder(const QString& folder)
	{
		QDir dir(folder);
		if (!dir.exists())
			return fail("The folder does not exist");

		QByteArray privBytes, pubBytes, appBytes;
		if (!readSmallFile(dir.filePath("private-key.pem"), privBytes))
			return fail("private-key.pem cannot be read");
		if (!readSmallFile(dir.filePath("public-key.pem"), pubBytes))
		{
			wipeBytes(privBytes);
			return fail("public-key.pem cannot be read");
		}
		// setup with --no-app-key writes no app-key.txt: not an error, but a malformed file is.
		bool hasApp = QFile::exists(dir.filePath("app-key.txt"));
		if (hasApp && !readSmallFile(dir.filePath("app-key.txt"), appBytes))
		{
			wipeBytes(privBytes);
			return fail("app-key.txt cannot be read");
		}

		std::string priv = privBytes.toStdString();
		wipeBytes(privBytes);
		std::string derived = LicenseManager::License::getPublicKeyFromPrivateKey(priv);
		if (derived.empty())
		{
			wipeStd(priv);
			return fail("private-key.pem does not hold a valid private key");
		}
		if (stripWhitespace(QString::fromStdString(derived)) != stripWhitespace(QString::fromUtf8(pubBytes)))
		{
			wipeStd(priv);
			return fail("public-key.pem does not belong to private-key.pem");
		}
		QString app;
		if (hasApp)
		{
			app = QString::fromUtf8(appBytes).trimmed();
			wipeBytes(appBytes);
			if (!QRegularExpression(QRegularExpression::anchoredPattern("[0-9a-f]{64}")).match(app).hasMatch())
			{
				wipeStd(priv);
				wipeString(app);
				return fail("app-key.txt must hold 64 lowercase hex characters");
			}
		}

		ImportResult r;
		r.document = baseDocument(dir.dirName(), false, true);
		r.document.serverInstance = normalizeInstanceName(dir.dirName());   // setup-cloudflare.bat names the keys folder after the instance
		r.document.serverKey.privatePem = QString::fromStdString(priv);
		r.document.serverKey.publicPem = QString::fromStdString(derived);
		wipeStd(priv);
		r.document.appKeyHex = app;
		if (!hasApp)
			r.notes << "The folder has no app-key.txt: the project has no application key.";
		// The hardware settings belong to the deployed application; guessing them would give every
		// customer machine a new hardware id.
		r.document.hardwareComponents = 0;
		r.document.hardwareSalt.clear();
		r.notes << "Enter the hardware components and the salt that the application already uses (project settings); they were left empty on purpose.";
		for (const char* f : { "private-key.pem", "public-key.pem", "app-key.txt" })
			if (QFile::exists(dir.filePath(f)))
				r.plainFiles << QDir::toNativeSeparators(dir.filePath(f));
		r.notes << "The key files in the folder are plain text. Delete them by hand once the project is saved.";
		r.ok = true;
		return r;
	}
}

#include "ProjectStore.h"

#include "LicenseManager.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QUuid>

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>

namespace LicenseTool
{
	namespace
	{
		const char* kMagic = "LMPROJ";
		const int kFormat = 1;
		const quint64 kR = 8;
		const quint64 kP = 1;
		const int kSaltSize = 16;
		const int kIvSize = 12;
		const int kTagSize = 16;
		const int kKeySize = 32;
		const qint64 kMaxFileSize = 256LL * 1024 * 1024;

		bool acceptedN(double n)
		{
			return n == 32768 || n == 65536 || n == 131072 || n == 262144;
		}

		QByteArray randomBytes(int n)
		{
			QByteArray b(n, '\0');
			if (RAND_bytes(reinterpret_cast<unsigned char*>(b.data()), n) != 1)
				return QByteArray();
			return b;
		}

		bool deriveKey(const QString& password, const QByteArray& salt, quint64 N, QByteArray& key)
		{
			QByteArray pw = password.toUtf8();
			key = QByteArray(kKeySize, '\0');
			// scrypt needs 128*r*(N+p+2) bytes; the margin covers OpenSSL's own bookkeeping.
			const quint64 maxmem = 128ULL * kR * (N + kP + 2) + 16ULL * 1024 * 1024;
			int ok = EVP_PBE_scrypt(pw.constData(), static_cast<size_t>(pw.size()),
									reinterpret_cast<const unsigned char*>(salt.constData()), static_cast<size_t>(salt.size()),
									N, kR, kP, maxmem,
									reinterpret_cast<unsigned char*>(key.data()), key.size());
			wipeBytes(pw);
			if (ok != 1)
			{
				wipeBytes(key);
				return false;
			}
			return true;
		}

		QJsonObject kdfObject(const QByteArray& salt)
		{
			QJsonObject kdf;
			kdf["name"] = QString("scrypt");
			kdf["N"] = static_cast<double>(ProjectStore::kdfN);
			kdf["r"] = static_cast<double>(kR);
			kdf["p"] = static_cast<double>(kP);
			kdf["salt"] = QString::fromLatin1(salt.toBase64());
			return kdf;
		}

		// Additional authenticated data, byte for byte:
		//   magic (UTF-8) | 0x0A | format as decimal ASCII | 0x0A | kdf object as compact JSON
		// The compact JSON is QJsonDocument's canonical form (keys sorted: "N","name","p","r","salt";
		// no whitespace), computed from the parsed kdf object both when writing and when reading, so
		// it does not depend on how the envelope file is formatted. Any added, removed or changed
		// kdf member therefore changes the AAD and fails authentication. The test fixture
		// sample.lmproj pins these bytes against serializer differences between Qt versions.
		QByteArray buildAad(const QString& magic, int format, const QJsonObject& kdf)
		{
			return magic.toUtf8() + '\n' + QByteArray::number(format) + '\n' +
				   QJsonDocument(kdf).toJson(QJsonDocument::Compact);
		}

		bool gcm(bool encrypt, const QByteArray& key, const QByteArray& iv, const QByteArray& aad,
				 const QByteArray& in, QByteArray& out, QByteArray& tag)
		{
			EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
			if (!ctx)
				return false;
			out = QByteArray(in.size(), '\0');
			int len = 0, total = 0;
			bool ok = EVP_CipherInit_ex(ctx, EVP_aes_256_gcm(), nullptr, nullptr, nullptr, encrypt ? 1 : 0) == 1 &&
					  EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, iv.size(), nullptr) == 1 &&
					  EVP_CipherInit_ex(ctx, nullptr, nullptr, reinterpret_cast<const unsigned char*>(key.constData()),
										reinterpret_cast<const unsigned char*>(iv.constData()), encrypt ? 1 : 0) == 1 &&
					  EVP_CipherUpdate(ctx, nullptr, &len, reinterpret_cast<const unsigned char*>(aad.constData()), aad.size()) == 1 &&
					  EVP_CipherUpdate(ctx, reinterpret_cast<unsigned char*>(out.data()), &len,
									   reinterpret_cast<const unsigned char*>(in.constData()), in.size()) == 1;
			total = len;
			if (ok && !encrypt)
				ok = EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, kTagSize, tag.data()) == 1;
			if (ok)
				ok = EVP_CipherFinal_ex(ctx, reinterpret_cast<unsigned char*>(out.data()) + total, &len) == 1;
			if (ok && encrypt)
			{
				tag = QByteArray(kTagSize, '\0');
				ok = EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, kTagSize, tag.data()) == 1;
			}
			EVP_CIPHER_CTX_free(ctx);
			if (!ok)
				wipeBytes(out);
			return ok;
		}

		// Strict base64: the text must be exactly what encoding the decoded bytes gives.
		bool decodeBase64(const QJsonValue& v, QByteArray& out)
		{
			if (!v.isString())
				return false;
			QByteArray text = v.toString().toLatin1();
			out = QByteArray::fromBase64(text);
			return out.toBase64() == text;
		}

		// Canonical absolute form for comparing paths (case-insensitive on Windows).
		QString normalizedPath(const QString& p)
		{
			QFileInfo fi(p);
			QString c = fi.exists() ? fi.canonicalFilePath() : fi.absoluteFilePath();
			c = QDir::cleanPath(c);
#ifdef Q_OS_WIN
			c = c.toLower();
#endif
			return c;
		}

		// Envelope bytes for plain: {magic, format, kdf, cipher, iv, data}; empty on failure.
		QByteArray sealEnvelope(const QString& magic, const QByteArray& plain, const QByteArray& key, const QByteArray& salt)
		{
			QByteArray iv = randomBytes(kIvSize);
			QJsonObject kdf = kdfObject(salt);
			QByteArray aad = buildAad(magic, kFormat, kdf);
			QByteArray cipher, tag;
			if (iv.isEmpty() || !gcm(true, key, iv, aad, plain, cipher, tag))
				return QByteArray();
			QJsonObject env;
			env["magic"] = magic;
			env["format"] = kFormat;
			env["kdf"] = kdf;
			env["cipher"] = QString("AES-256-GCM");
			env["iv"] = QString::fromLatin1(iv.toBase64());
			env["data"] = QString::fromLatin1((cipher + tag).toBase64());
			return QJsonDocument(env).toJson(QJsonDocument::Compact);
		}

		// Strict reader of an envelope with the given magic. Every problem with the envelope is
		// reported like a wrong password. On success plain, key (derived with the file's own N)
		// and salt are set; the caller wipes them.
		ProjectStore::Error openEnvelope(const QByteArray& bytes, const QString& magic, const QString& password,
										 QByteArray& plain, QByteArray& key, QByteArray& salt, quint64& n,
										 const QByteArray* fixedKey = nullptr)
		{
			using Error = ProjectStore::Error;
			const Error bad = Error::wrongPasswordOrDamaged;
			QJsonParseError pe;
			QJsonDocument jd = QJsonDocument::fromJson(bytes, &pe);
			if (pe.error != QJsonParseError::NoError || !jd.isObject())
				return bad;
			QJsonObject env = jd.object();
			QJsonValue magicV = env.value("magic"), formatV = env.value("format"), kdfV = env.value("kdf");
			if (env.size() != 6 || !magicV.isString() || magicV.toString() != magic || !formatV.isDouble() ||
				formatV.toDouble() != kFormat || !kdfV.isObject() || env.value("cipher") != QJsonValue(QString("AES-256-GCM")))
				return bad;
			QJsonObject kdf = kdfV.toObject();
			if (kdf.value("name") != QJsonValue(QString("scrypt")) || !acceptedN(kdf.value("N").toDouble()) ||
				kdf.value("r").toDouble() != static_cast<double>(kR) || kdf.value("p").toDouble() != static_cast<double>(kP))
				return bad;
			QByteArray iv, data;
			if (!decodeBase64(kdf.value("salt"), salt) || salt.size() != kSaltSize || !decodeBase64(env.value("iv"), iv) ||
				iv.size() != kIvSize || !decodeBase64(env.value("data"), data) || data.size() < kTagSize)
				return bad;

			n = static_cast<quint64>(kdf.value("N").toDouble());
			if (fixedKey)
				key = *fixedKey;   // the open project's key: a wrong key fails the tag check below
			else if (!deriveKey(password, salt, n, key))
				return Error::ioError;
			QByteArray tag = data.right(kTagSize);
			QByteArray cipher = data.left(data.size() - kTagSize);
			if (!gcm(false, key, iv, buildAad(magic, kFormat, kdf), cipher, plain, tag))
			{
				wipeBytes(key);
				return bad;
			}
			return Error::none;
		}
	}

	QString ProjectStore::errorText(Error error)
	{
		switch (error)
		{
			case Error::none:                   return "ok";
			case Error::passwordTooShort:       return QString("The password needs at least %1 characters").arg(minPasswordLength);
			case Error::wrongPasswordOrDamaged: return "Wrong password or damaged file";
			case Error::invalidDocument:        return "The project content is not valid";
			case Error::ioError:                return "The file could not be read or written";
			case Error::exists:                 return "The file already exists";
			case Error::invalidDestination:     return "The project file and its backup file cannot be the destination";
			case Error::notOpen:                return "No project is open";
		}
		return "unknown";
	}

	ProjectDocument ProjectStore::newDocument(const QString& name, bool offlineMode, bool onlineMode)
	{
		ProjectDocument d;
		d.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
		d.name = name;
		d.created = QDateTime::currentDateTimeUtc().toString("yyyy-MM-ddTHH:mm:ss");
		d.changedAt = d.created;   // a new project holds keys that exist nowhere else: it counts as changed
		d.offlineMode = offlineMode;
		d.onlineMode = onlineMode;
		d.hardwareComponents = static_cast<int>(LicenseManager::HardwareId::Default);
		d.hardwareSalt = defaultHardwareSalt(name, d.id);

		auto makePair = [](KeyPair& pair) {
			std::string priv = LicenseManager::License::generatePrivateKey();
			std::string pub = priv.empty() ? std::string() : LicenseManager::License::getPublicKeyFromPrivateKey(priv);
			pair.privatePem = QString::fromStdString(priv);
			pair.publicPem = QString::fromStdString(pub);
			wipeStd(priv);
		};
		if (offlineMode)
			makePair(d.offlineKey);
		if (onlineMode)
			makePair(d.serverKey);
		std::string app = LicenseManager::License::generateAppKey();
		d.appKeyHex = QString::fromStdString(app);
		wipeStd(app);
		if (d.appKeyHex.isEmpty())
		{
			// A failed key generation must not look like a usable project: create() refuses it.
			wipeString(d.offlineKey.privatePem);
			wipeString(d.serverKey.privatePem);
			d.offlineKey = KeyPair();
			d.serverKey = KeyPair();
		}
		return d;
	}

	ProjectStore::Error ProjectStore::encryptToFile(const QString& path, const ProjectDocument& doc, const QByteArray& key,
													const QByteArray& salt, bool mustNotExist, QString* detail)
	{
		// The reader is strict: never write a file that cannot be opened again.
		ProjectDocument check;
		QString why;
		if (!ProjectDocument::fromJson(doc.toJson(), check, &why))
		{
			if (detail)
				*detail = why;
			check.wipe();
			return Error::invalidDocument;
		}
		check.wipe();

		// ponytail: the whole document is encrypted and rewritten on every save; fine for several
		// thousand licenses. Upgrade path if it gets slow: an encrypted SQLite database (SQLCipher).
		QByteArray plain = QJsonDocument(doc.toJson()).toJson(QJsonDocument::Compact);
		QByteArray bytes = sealEnvelope(kMagic, plain, key, salt);
		wipeBytes(plain);
		if (bytes.isEmpty())
			return Error::ioError;

		QSaveFile file(path);
		if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size())
			return Error::ioError;
		if (mustNotExist && QFile::exists(path))
		{
			file.cancelWriting();
			return Error::exists;
		}
		// Keep the previous file once as <path>.bak (best effort), then replace atomically.
		if (QFile::exists(path))
		{
			QFile::remove(path + ".bak");
			QFile::copy(path, path + ".bak");
		}
		return file.commit() ? Error::none : Error::ioError;
	}

	ProjectStore::Error ProjectStore::create(const QString& path, const ProjectDocument& document, const QString& password)
	{
		if (password.size() < minPasswordLength)
			return Error::passwordTooShort;
		if (QFile::exists(path))
			return Error::exists;
		auto missing = [](const KeyPair& k) { return k.privatePem.isEmpty() || k.publicPem.isEmpty(); };
		if ((document.offlineMode && missing(document.offlineKey)) || (document.onlineMode && missing(document.serverKey)))
		{
			m_detail = "A key of an enabled mode is missing";
			return Error::invalidDocument;
		}

		QByteArray salt = randomBytes(kSaltSize), key;
		if (salt.isEmpty() || !deriveKey(password, salt, kdfN, key))
			return Error::ioError;
		Error e = encryptToFile(path, document, key, salt, true, &m_detail);
		if (e != Error::none)
		{
			wipeBytes(key);
			return e;
		}
		lock();
		m_path = path;
		m_doc = document;
		m_key = key;
		m_salt = salt;
		m_open = true;
		return Error::none;
	}

	ProjectStore::Error ProjectStore::open(const QString& path, const QString& password)
	{
		QFile f(path);
		if (!f.open(QIODevice::ReadOnly) || f.size() > kMaxFileSize)
			return Error::ioError;
		QByteArray bytes = f.readAll();
		f.close();

		QByteArray plain, key, salt;
		quint64 n = 0;
		Error opened = openEnvelope(bytes, kMagic, password, plain, key, salt, n);
		if (opened != Error::none)
			return opened;

		QJsonParseError pe2;
		QJsonDocument doc = QJsonDocument::fromJson(plain, &pe2);
		wipeBytes(plain);
		ProjectDocument parsed;
		if (pe2.error != QJsonParseError::NoError || !doc.isObject() || !ProjectDocument::fromJson(doc.object(), parsed, &m_detail))
		{
			wipeBytes(key);
			return Error::invalidDocument;
		}
		// Invariant: m_key is always scrypt(password, m_salt, kdfN). A file written with another
		// cost gets a fresh salt and a key of the current cost here; the next save upgrades it
		// (open() itself writes nothing).
		const bool upgraded = n != kdfN;
		if (upgraded)
		{
			QByteArray newSalt = randomBytes(kSaltSize), newKey;
			if (newSalt.isEmpty() || !deriveKey(password, newSalt, kdfN, newKey))
			{
				wipeBytes(key);
				return Error::ioError;
			}
			wipeBytes(key);
			key = newKey;
			salt = newSalt;
		}
		// Success: only now replace what was open.
		lock();
		m_path = path;
		m_doc = parsed;
		m_key = key;
		m_salt = salt;
		m_open = true;
		m_upgraded = upgraded;
		return Error::none;
	}

	ProjectStore::Error ProjectStore::save()
	{
		if (!m_open)
			return Error::notOpen;
		const Error e = encryptToFile(m_path, m_doc, m_key, m_salt, false, &m_detail);
		if (e == Error::none)
			m_upgraded = false;
		return e;
	}

	ProjectStore::Error ProjectStore::changePassword(const QString& oldPassword, const QString& newPassword, const KeyHook& beforeCommit)
	{
		if (!m_open)
			return Error::notOpen;
		if (newPassword.size() < minPasswordLength)
			return Error::passwordTooShort;
		QByteArray check;
		bool same = deriveKey(oldPassword, m_salt, kdfN, check) && check.size() == m_key.size() &&
					CRYPTO_memcmp(check.constData(), m_key.constData(), static_cast<size_t>(m_key.size())) == 0;
		wipeBytes(check);
		if (!same)
			return Error::wrongPasswordOrDamaged;

		QByteArray newSalt = randomBytes(kSaltSize), newKey;
		if (newSalt.isEmpty() || !deriveKey(newPassword, newSalt, kdfN, newKey))
			return Error::ioError;
		if (beforeCommit && !beforeCommit(newKey, newSalt))
		{
			wipeBytes(newKey);
			return Error::ioError;
		}
		Error e = encryptToFile(m_path, m_doc, newKey, newSalt, false, &m_detail);
		if (e != Error::none)
		{
			wipeBytes(newKey);   // the old password stays valid
			return e;
		}
		wipeBytes(m_key);
		m_key = newKey;
		m_salt = newSalt;
		m_upgraded = false;
		// The .bak written by that save is the previous file, still under the old password:
		// replace it by a copy of the new file.
		QFile::remove(m_path + ".bak");
		QFile::copy(m_path, m_path + ".bak");
		return Error::none;
	}

	ProjectStore::Error ProjectStore::exportBackup(const QString& destPath)
	{
		if (!m_open)
			return Error::notOpen;
		const QString dest = normalizedPath(destPath);
		if (dest == normalizedPath(m_path) || dest == normalizedPath(m_path + ".bak"))
			return Error::invalidDestination;

		Error e = save();
		if (e != Error::none)
			return e;
		QFile src(m_path);
		if (!src.open(QIODevice::ReadOnly))
			return Error::ioError;
		QByteArray bytes = src.readAll();
		src.close();
		QSaveFile out(destPath);   // atomic: an existing backup survives a failure
		if (!out.open(QIODevice::WriteOnly) || out.write(bytes) != bytes.size() || !out.commit())
			return Error::ioError;

		m_doc.lastBackup = QDateTime::currentDateTimeUtc().toString("yyyy-MM-ddTHH:mm:ss");
		return save();
	}

	QByteArray ProjectStore::serverBackupPlain(const ProjectDocument& doc, const QString& instance, const QByteArray& sql)
	{
		QJsonObject h;
		h["format"] = 1;
		h["project"] = doc.id;
		h["projectName"] = doc.name;
		h["instance"] = instance;
		h["created"] = QDateTime::currentDateTimeUtc().toString("yyyy-MM-ddTHH:mm:ss");
		return QJsonDocument(h).toJson(QJsonDocument::Compact) + '\n' + sql;
	}

	bool ProjectStore::splitServerBackup(const QByteArray& plain, QJsonObject& header, QByteArray& sql)
	{
		const int nl = plain.indexOf('\n');
		QJsonParseError pe;
		const QJsonDocument d = nl > 0 ? QJsonDocument::fromJson(plain.left(nl), &pe) : QJsonDocument();
		if (nl <= 0 || pe.error != QJsonParseError::NoError || !d.isObject())
			return false;
		const QJsonObject h = d.object();
		if (h.value("format").toInt() != 1 || !h.value("project").isString() || !h.value("instance").isString() || !h.value("created").isString())
			return false;
		header = h;
		sql = plain.mid(nl + 1);
		return true;
	}

	ProjectStore::Error ProjectStore::encryptBlob(const QString& magic, const QByteArray& plain, QByteArray& out) const
	{
		if (!m_open)
			return Error::notOpen;
		out = sealEnvelope(magic, plain, m_key, m_salt);
		return out.isEmpty() ? Error::ioError : Error::none;
	}

	QByteArray ProjectStore::sealBlobWith(const QString& magic, const QByteArray& plain, const QByteArray& key, const QByteArray& salt)
	{
		return sealEnvelope(magic, plain, key, salt);
	}

	ProjectStore::Error ProjectStore::decryptBlob(const QString& magic, const QByteArray& bytes, const QString& password, QByteArray& plain)
	{
		QByteArray key, salt;
		quint64 n = 0;
		Error e = openEnvelope(bytes, magic, password, plain, key, salt, n);
		wipeBytes(key);
		return e;
	}

	ProjectStore::Error ProjectStore::decryptBlobOpen(const QString& magic, const QByteArray& bytes, QByteArray& plain) const
	{
		if (!m_open)
			return Error::notOpen;
		QByteArray key, salt;
		quint64 n = 0;
		Error e = openEnvelope(bytes, magic, QString(), plain, key, salt, n, &m_key);
		wipeBytes(key);
		return e;
	}

	void ProjectStore::lock()
	{
		wipeBytes(m_key);
		wipeBytes(m_salt);
		m_doc.wipe();
		m_path.clear();
		m_detail.clear();
		m_open = false;
		m_upgraded = false;
	}
}

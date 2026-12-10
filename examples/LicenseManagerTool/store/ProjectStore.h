#pragma once
// Encrypted license project file (spec 5.2): create, open, save, change password,
// lock, export backup. Qt Core + OpenSSL only.

#include "ProjectModel.h"

#include <QByteArray>
#include <QString>

namespace LicenseTool
{
	class ProjectStore
	{
	public:
		enum class Error
		{
			none,
			passwordTooShort,        // password shorter than minPasswordLength
			wrongPasswordOrDamaged,  // wrong password and any modified/unreadable envelope: deliberately one error
			invalidDocument,         // decrypted fine, but the content is not a valid project document
			ioError,                 // file could not be read or written
			exists,                  // create: the file already exists
			invalidDestination,      // exportBackup: the project file or its .bak as destination
			notOpen
		};
		static const int minPasswordLength = 10;
		static const quint64 kdfN = 131072;   // written; files with 32768..262144 are read
		static QString errorText(Error error);

		ProjectStore() = default;
		~ProjectStore() { lock(); }
		ProjectStore(const ProjectStore&) = delete;
		ProjectStore& operator=(const ProjectStore&) = delete;

		// New project with its keys (spec 5.3): offline RSA pair if the offline mode is
		// enabled, server RSA pair if the online mode is enabled, and always the
		// application key (License::generateAppKey). If a key cannot be generated all
		// keys are left empty, and create() refuses the document.
		static ProjectDocument newDocument(const QString& name, bool offlineMode, bool onlineMode);

		// Writes a new encrypted file and keeps the project open. Refuses to overwrite and
		// refuses a document that is invalid or lacks the keys of an enabled mode.
		// An already open project stays open if this fails.
		Error create(const QString& path, const ProjectDocument& document, const QString& password);
		// An already open project stays open if this fails.
		Error open(const QString& path, const QString& password);
		// Validates the document, re-encrypts it with a new random IV; the previous file
		// becomes <path>.bak. An invalid document (invalidDocument, see detail()) touches neither.
		Error save();
		// Re-encrypts with a new salt and key; <path>.bak is replaced by a copy of the new file.
		Error changePassword(const QString& oldPassword, const QString& newPassword);
		// Saves, writes the encrypted file atomically to destPath, and only then records the
		// date. The project file and its .bak are refused as destination.
		Error exportBackup(const QString& destPath);
		// Other encrypted files of the tool (server backup) use the project's envelope (scrypt,
		// AES-256-GCM) with their own magic. encryptBlob uses the open project's key; decryptBlob
		// derives the key from password and the salt in the file (a backup made before a password
		// change needs the old password). The caller wipes plain.
		static QString serverBackupMagic() { return QStringLiteral("LMSRVBAK"); }   // magic of the .lmserverbackup file
		// Plaintext of a server backup: one compact JSON line {format, project, projectName, instance, created}, a line break,
		// then the SQL dump. splitServerBackup() refuses anything without that header (also older files).
		static QByteArray serverBackupPlain(const ProjectDocument& doc, const QString& instance, const QByteArray& sql);
		static bool splitServerBackup(const QByteArray& plain, QJsonObject& header, QByteArray& sql);
		Error encryptBlob(const QString& magic, const QByteArray& plain, QByteArray& out) const;
		static Error decryptBlob(const QString& magic, const QByteArray& bytes, const QString& password, QByteArray& plain);
		// Wipes the derived key and the decrypted document from memory. Best effort: it does
		// not reach Qt's JSON internals and does not work while anything else shares a copy.
		void lock();

		// Explanation of the last invalidDocument error (never contains project content).
		const QString& detail() const { return m_detail; }

		bool isOpen() const { return m_open; }
		const QString& path() const { return m_path; }
		ProjectDocument& document() { return m_doc; }
		const ProjectDocument& document() const { return m_doc; }

	private:
		static Error encryptToFile(const QString& path, const ProjectDocument& doc, const QByteArray& key,
								   const QByteArray& salt, bool mustNotExist, QString* detail);

		QString m_path;
		ProjectDocument m_doc;
		QByteArray m_key;   // derived AES key
		QByteArray m_salt;
		bool m_open = false;
		QString m_detail;
	};
}

#pragma once
// The open project of the running tool: owns the ProjectStore and the unsaved-changes flag.
// Pages get the session passed in, read the document and call markChanged() after editing it.

#include "ProjectStore.h"
#include "RequestLog.h"

#include <QObject>
#include <QStringList>

class Session : public QObject
{
	Q_OBJECT
public:
	using Error = LicenseTool::ProjectStore::Error;

	explicit Session(QObject* parent = nullptr) : QObject(parent) {}

	bool isOpen() const { return m_store.isOpen(); }
	bool isDirty() const { return m_dirty; }
	QString path() const { return m_store.path(); }
	// Path of the project that was open before lock() (so the unlock dialog can name it).
	const QString& lastPath() const { return m_lastPath; }
	LicenseTool::ProjectDocument& document() { return m_store.document(); }
	const LicenseTool::ProjectDocument& document() const { return m_store.document(); }

	// Call after a page changed the document.
	void markChanged();

	Error create(const QString& path, const LicenseTool::ProjectDocument& doc, const QString& password);
	Error open(const QString& path, const QString& password);
	Error save();
	Error changePassword(const QString& oldPassword, const QString& newPassword);
	Error exportBackup(const QString& destPath);
	// Encrypts data with the open project's key (server backup file); see ProjectStore::encryptBlob.
	Error encryptBlob(const QString& magic, const QByteArray& plain, QByteArray& out) const { return m_store.encryptBlob(magic, plain, out); }
	// The offline copy of the server's request log (LM-62): <project>.lmlog plus the archive files <project>.<n>.lmlog, all
	// encrypted with the project's key. load: no file is an empty log (true); an unreadable or damaged one is false (the
	// caller must not overwrite it). save writes the current file (and first an archive when it grew past
	// RequestLog::kRotateRows rows), reads it back and compares; false means the server must not be cleared.
	bool loadRequestLog(LicenseTool::RequestLog& log) const;
	bool saveRequestLog(LicenseTool::RequestLog& log) const;
	// Wipes key and document; lastPath() keeps naming the file. close() forgets it.
	void lock();
	void close();

	// errorText plus the store's detail when there is one. Never contains project content.
	QString message(Error error) const;

signals:
	void opened();
	void closed();
	void changed();   // dirty flag or document content changed

private:
	QStringList logFiles() const;   // archives in order, then the current file (only existing ones)
	void finish(Error error, bool wroteFile);

	LicenseTool::ProjectStore m_store;
	bool m_dirty = false;
	QString m_lastPath;
};

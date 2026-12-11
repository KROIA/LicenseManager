#include "Session.h"

#include "ProjectOps.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QRegularExpression>
#include <QSaveFile>

using LicenseTool::ProjectStore;

void Session::markChanged()
{
	if (!isOpen())
		return;
	m_dirty = true;
	m_store.document().changedAt = LicenseTool::currentIsoUtc();
	emit changed();
}

void Session::finish(Error error, bool wroteFile)
{
	if (error == Error::none && wroteFile)
	{
		m_dirty = false;
		emit changed();
	}
}

Session::Error Session::create(const QString& path, const LicenseTool::ProjectDocument& doc, const QString& password)
{
	Error e = m_store.create(path, doc, password);
	if (e == Error::none)
	{
		m_dirty = false;
		m_lastPath = path;
		emit opened();
	}
	return e;
}

Session::Error Session::open(const QString& path, const QString& password)
{
	Error e = m_store.open(path, password);
	if (e == Error::none)
	{
		m_dirty = false;
		m_lastPath = path;
		// A key rotated because the file used another scrypt cost is written now: the request log is sealed with it.
		if (m_store.keyUpgraded() && m_store.document().onlineMode)
			m_store.save();
		emit opened();
	}
	return e;
}

Session::Error Session::save()
{
	Error e = m_store.save();
	finish(e, true);
	return e;
}

Session::Error Session::changePassword(const QString& oldPassword, const QString& newPassword)
{
	// The log files are sealed with the project's key. Before the project file is written they are sealed again with the new
	// key into <file>.new (a failure there aborts the change); after the project file is committed only renames are left.
	const QStringList files = isOpen() ? logFiles() : QStringList();
	auto reseal = [this, &files](const QByteArray& key, const QByteArray& salt) {
		bool ok = true;
		for (const QString& path : files)
		{
			QFile f(path);
			QByteArray plain;
			ok = ok && f.open(QIODevice::ReadOnly) && m_store.decryptBlobOpen(LicenseTool::RequestLog::magic(), f.readAll(), plain) == Error::none;
			const QByteArray sealed = ok ? ProjectStore::sealBlobWith(LicenseTool::RequestLog::magic(), plain, key, salt) : QByteArray();
			LicenseTool::wipeBytes(plain);
			QSaveFile out(path + ".new");
			ok = ok && !sealed.isEmpty() && out.open(QIODevice::WriteOnly) && out.write(sealed) == sealed.size() && out.commit();
		}
		if (!ok)
			for (const QString& path : files)
				QFile::remove(path + ".new");
		return ok;
	};
	Error e = m_store.changePassword(oldPassword, newPassword, reseal);
	finish(e, true);   // the store writes the whole document
	if (e == Error::none)
		for (const QString& path : files)
		{
			QFile::remove(path);
			QFile::rename(path + ".new", path);   // a leftover .new file is sealed with the new key and keeps the history
		}
	return e;
}

Session::Error Session::exportBackup(const QString& destPath)
{
	const QString before = m_store.document().lastBackup;
	Error e = m_store.exportBackup(destPath);
	finish(e, true);   // the store saves first and again after recording the date
	if (e != Error::none && m_store.isOpen() && m_store.document().lastBackup != before)
		markChanged();   // the date was recorded in memory but the final save failed
	return e;
}

QStringList Session::logFiles() const
{
	const QFileInfo info(m_store.path());
	QMap<int, QString> archives;
	const QRegularExpression re("^" + QRegularExpression::escape(info.fileName()) + "\\.(\\d+)\\.lmlog$");
	for (const QString& name : info.dir().entryList(QDir::Files))
	{
		const QRegularExpressionMatch m = re.match(name);
		if (m.hasMatch())
			archives.insert(m.captured(1).toInt(), info.dir().filePath(name));
	}
	QStringList out = archives.values();
	if (QFile::exists(LicenseTool::RequestLog::fileFor(m_store.path())))
		out << LicenseTool::RequestLog::fileFor(m_store.path());
	return out;
}

bool Session::loadRequestLog(LicenseTool::RequestLog& log) const
{
	log.clear();
	if (!isOpen())
		return false;
	const QString current = LicenseTool::RequestLog::fileFor(m_store.path());
	bool ok = true;
	for (const QString& path : logFiles())
	{
		QFile f(path);
		QByteArray plain;
		ok = ok && f.open(QIODevice::ReadOnly) && m_store.decryptBlobOpen(LicenseTool::RequestLog::magic(), f.readAll(), plain) == Error::none && log.fromPlain(plain);
		LicenseTool::wipeBytes(plain);
		if (path != current)
			log.setArchived(log.rows().size());
	}
	if (!ok)
		log.clear();
	return ok;
}

namespace
{
	// Writes rows [from, to) of the log as one sealed file and reads it back: the row count and the last id must match.
	bool writeLogFile(const ProjectStore& store, const QString& path, const LicenseTool::RequestLog& log, int from, int to)
	{
		QByteArray plain = log.segmentPlain(from, to), sealed, back;
		const bool sealedOk = !plain.isEmpty() && store.encryptBlob(LicenseTool::RequestLog::magic(), plain, sealed) == ProjectStore::Error::none;
		LicenseTool::wipeBytes(plain);
		QSaveFile out(path);
		if (!sealedOk || !out.open(QIODevice::WriteOnly) || out.write(sealed) != sealed.size() || !out.commit())
			return false;
		// ponytail: read-back doubles the memory of one save; it catches the Qt 5 JSON size limit and a short write.
		QFile in(path);
		LicenseTool::RequestLog check;
		const bool ok = in.open(QIODevice::ReadOnly) && store.decryptBlobOpen(LicenseTool::RequestLog::magic(), in.readAll(), back) == ProjectStore::Error::none &&
						check.fromPlain(back) && check.rows().size() == to - from && (to == from || check.lastId() == log.rows()[to - 1].id);
		LicenseTool::wipeBytes(back);
		return ok;
	}
}

bool Session::saveRequestLog(LicenseTool::RequestLog& log) const
{
	// A key rotated at open() is not in the project file yet: a log sealed with it could not be read after a crash.
	if (!isOpen() || m_store.keyUpgraded())
		return false;
	const int size = log.rows().size();
	if (size - log.archived() > LicenseTool::RequestLog::kRotateRows)
	{
		int n = 1;
		for (const QString& f : logFiles())
		{
			bool isNumber = false;
			const int k = QFileInfo(f).completeBaseName().section('.', -1).toInt(&isNumber);   // "<project>.<n>.lmlog" -> n
			if (isNumber && k >= n)
				n = k + 1;
		}
		if (!writeLogFile(m_store, m_store.path() + "." + QString::number(n) + ".lmlog", log, log.archived(), size))
			return false;
		log.setArchived(size);
	}
	return writeLogFile(m_store, LicenseTool::RequestLog::fileFor(m_store.path()), log, log.archived(), size);
}

void Session::lock()
{
	m_lastPath = m_store.path().isEmpty() ? m_lastPath : m_store.path();
	m_store.lock();
	m_dirty = false;
	emit closed();
}

void Session::close()
{
	m_store.lock();
	m_dirty = false;
	m_lastPath.clear();
	emit closed();
}

QString Session::message(Error error) const
{
	QString text = ProjectStore::errorText(error);
	if (error == Error::invalidDocument && !m_store.detail().isEmpty())
		text += "\n" + m_store.detail();
	return text;
}

#include "Session.h"

#include "ProjectOps.h"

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
	Error e = m_store.changePassword(oldPassword, newPassword);
	finish(e, true);   // the store writes the whole document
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

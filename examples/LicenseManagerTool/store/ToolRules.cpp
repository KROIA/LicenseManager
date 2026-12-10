#include "ToolRules.h"

#include <QDir>
#include <QFileInfo>

namespace LicenseTool
{
	static QString normalized(const QString& path)
	{
		return QDir::cleanPath(QFileInfo(path).absoluteFilePath());
	}
	static bool samePath(const QString& a, const QString& b)
	{
#ifdef Q_OS_WIN
		return normalized(a).compare(normalized(b), Qt::CaseInsensitive) == 0;
#else
		return normalized(a) == normalized(b);
#endif
	}

	static bool hasGitEntry(QString dir)
	{
		// Walk up the path text itself (works for folders that do not exist yet).
		while (true)
		{
			if (QFileInfo::exists(dir + "/.git"))
				return true;
			const QString parent = QFileInfo(dir).path();
			if (parent == dir || parent.isEmpty())
				return false;
			dir = parent;
		}
	}

	bool isInsideGitWorkingTree(const QString& path)
	{
		if (path.isEmpty())
			return false;
		QString dir = QFileInfo(QFileInfo(path).absoluteFilePath()).path();
		if (hasGitEntry(dir))
			return true;
		// The canonical path of the deepest existing parent catches junctions and subst drives.
		QString existing = dir;
		while (!QFileInfo(existing).exists())
		{
			const QString parent = QFileInfo(existing).path();
			if (parent == existing || parent.isEmpty())
				return false;
			existing = parent;
		}
		const QString canonical = QFileInfo(existing).canonicalFilePath();
		return !canonical.isEmpty() && hasGitEntry(canonical);
	}

	QStringList recentRemove(const QStringList& list, const QString& path)
	{
		QStringList out;
		for (const QString& p : list)
			if (!samePath(p, path))
				out.append(p);
		return out;
	}

	QStringList recentAdd(const QStringList& list, const QString& path, int maxCount)
	{
		QStringList out = recentRemove(list, path);
		out.prepend(path);
		while (out.size() > maxCount)
			out.removeLast();
		return out;
	}

	QString defaultProjectPath(const QString& folder, const QString& name)
	{
		QString file;
		for (const QChar c : name.trimmed())
			file += (c.isLetterOrNumber() || c == ' ' || c == '-' || c == '_' || c == '.') ? c : QChar('_');
		file = file.trimmed();
		while (file.endsWith('.'))
			file.chop(1);
		if (file.isEmpty())
			file = "project";
		return QDir::cleanPath(folder + "/" + file + ".lmproj");
	}

	QString withProjectSuffix(const QString& path)
	{
		return path.endsWith(".lmproj", Qt::CaseInsensitive) ? path : path + ".lmproj";
	}

	QString projectPathFromArguments(const QStringList& args)
	{
		for (int i = 1; i < args.size(); ++i)
			if (!args.at(i).startsWith('-'))
				return args.at(i).endsWith(".lmproj", Qt::CaseInsensitive) ? args.at(i) : QString();
		return QString();
	}
}

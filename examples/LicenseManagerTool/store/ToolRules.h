#pragma once
// Small rules of the tool that need no widgets (so they are unit-tested): git working tree
// check, recent-projects list, default project file name. Qt Core only.

#include <QString>
#include <QStringList>

namespace LicenseTool
{
	// True when the file or folder lies inside a git working tree: a ".git" entry (folder or
	// file, as in worktrees) in one of its parent folders. The path need not exist.
	bool isInsideGitWorkingTree(const QString& path);

	// Recent projects (paths only). Add moves the path to the front without duplicates
	// (case-insensitive on Windows) and keeps at most maxCount entries.
	QStringList recentAdd(const QStringList& list, const QString& path, int maxCount = 10);
	QStringList recentRemove(const QStringList& list, const QString& path);

	// <folder>/<name>.lmproj; characters that are not safe in a file name become '_'.
	QString defaultProjectPath(const QString& folder, const QString& name);
	// Appends ".lmproj" when the path has no suffix of that kind.
	QString withProjectSuffix(const QString& path);

	// The .lmproj path from the command line (args as QCoreApplication::arguments(), program name first):
	// the first argument that does not start with '-'. Empty when there is none or it is no .lmproj file.
	QString projectPathFromArguments(const QStringList& args);
}

#pragma once
// Import of existing key material into a new project (spec 5.3, 16). Pure functions:
// they read files, return a model and notes for the user, and change nothing on disk.

#include "ProjectModel.h"

#include <QString>
#include <QStringList>

namespace LicenseTool
{
	struct ImportResult
	{
		bool ok = false;
		QString error;               // set when !ok
		ProjectDocument document;    // valid when ok
		QStringList notes;           // conversions, collisions, skipped files: show to the user
		QStringList plainFiles;      // plain-text secrets the user should now delete by hand
	};

	// Old generator project folder: <name>.json (privateKey, entries) and licenses/*.lic.
	ImportResult importOldProject(const QString& folder);

	// Folder written by setup-cloudflare.bat: private-key.pem, public-key.pem, app-key.txt.
	ImportResult importKeysFolder(const QString& folder);

	// Rule of spec 6.1: ^[a-z][a-z0-9_.]{0,39}$, "lm." is reserved. Always returns a valid key.
	QString convertPropertyKey(const QString& name);
}

#pragma once
// License file check of the diagnostics (spec 12) as text: one implementation for the Licenses page and the Diagnostics page.

#include "ProjectOps.h"

#include <QString>

namespace LicenseTool
{
	struct FileCheckReport
	{
		bool readable = false;   // the file could be read and is small enough (kMaxLicenseFile)
		bool valid = false;      // the file is a license that verifies
		QString text;            // for the user
	};
	// Reads the file (never more than kMaxLicenseFile + 1 bytes) and checks it against the project: the signature against the
	// offline key, then the server key (a cached lease), schema, validity today, binding and the link to a record of the project.
	// machine: optional hardware id or request code of a PC to compare with the file's binding ("" = none).
	FileCheckReport checkLicenseFileAt(const ProjectDocument& doc, const QString& path, const QString& machine = QString());
	// A full hardware id (64 hex characters) or the hardware id inside a request code; "" when the text is neither.
	QString hardwareIdFromInput(const QString& text);
}

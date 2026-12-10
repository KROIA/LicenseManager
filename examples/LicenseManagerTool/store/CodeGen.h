#pragma once
// Code generation of the application header (spec 11). Qt Core only, no widgets.
// The output holds public data only (public keys, server URL, hardware components and salt,
// property definitions): never a private key, the application key or a license id.
// It is deterministic: same document, same text (no timestamp, stable order).

#include "ProjectModel.h"

namespace LicenseTool
{
	// The header text. An invalid namespace or header name in the document falls back to the defaults.
	QString generateLicenseConfig(const ProjectDocument& doc);   // "" if a public key field holds a private key
	// A short snippet that shows how the application uses the generated header.
	QString generateUsageExample(const ProjectDocument& doc);

	// Function name of a property key: "edition.pro" -> "editionPro", "max_projects" -> "maxProjects". Depends on the
	// key alone. A C++ keyword or a name that is a common macro (min, max, linux, ...) gets a trailing '_'.
	QString propertyFunctionName(const QString& key);
	// Empty when the key may be used: its function name is not used by the generated code itself and not by another
	// property (retired ones too). exceptKey: the key being renamed. Otherwise a sentence for the user.
	QString propertyNameClash(const ProjectDocument& doc, const QString& key, const QString& exceptKey = QString());
	// Keys of an (old) project whose function names clash.
	QStringList clashingPropertyKeys(const ProjectDocument& doc);
	// Key -> function name for all valid properties. Only keys that clash get a numeric suffix ("_2", "_3"), in key order.
	QMap<QString, QString> propertyFunctionNames(const ProjectDocument& doc);
	// Reasons why the header must not be previewed, copied or saved: a private or invalid public key, online
	// mode without a server URL, clashing function names. Empty = fine.
	QStringList codegenProblems(const ProjectDocument& doc);

	// The settings the Checks page edits and the generated code depends on (checks, hardware components and salt, online mode).
	QJsonObject codeSettingsSnapshot(const ProjectDocument& doc);
	// SHA-256 (hex) of the generated header; "" when nothing is generated (see codegenProblems).
	QString codeHashOf(const ProjectDocument& doc);
	// The user took the code (copy or save): stores hash and settings snapshot in the document. True if the document changed.
	bool recordCodeTaken(ProjectDocument& doc);

	// Namespace for the generated code: a C++ identifier (letters, digits, '_'; not starting with a digit;
	// no "__"; not a keyword).
	bool isValidCppNamespace(const QString& name);
	// File name written next to the sources: letters, digits, '_', '-', '.' only, ends in .h or .hpp.
	bool isValidHeaderName(const QString& name);
}

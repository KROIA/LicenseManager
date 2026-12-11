#pragma once
// Data model of the license project document (spec 5.1) with strict JSON reading
// and writing. Qt Core only, so it can be unit-tested without widgets.

#include <QByteArray>
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QString>
#include <string>

namespace LicenseTool
{
	struct KeyPair
	{
		QString privatePem;
		QString publicPem;
	};

	struct HistoryEntry
	{
		QString at;
		QString action;
		QString detail;
	};

	struct Property
	{
		QString key;            // ^[a-z][a-z0-9_.]{0,39}$
		QString type = "text";  // bool | int | text
		QString defaultValue;
		QString label;
		QString description;
		bool retired = false;
		QString addedAt;
	};

	struct Template
	{
		QString name;
		QString kind = "offline";  // offline | online
		int seats = 1;
		int validDays = 0;
		QMap<QString, QString> values;
	};

	struct Customer
	{
		QString id, name, company, email, orderRef, notes, created;
	};

	// A PC of a seat list (LM-53, schema 4 license). The name stays in the project, the file has only the hardware id.
	struct SeatPc
	{
		QString name;          // 1..64 characters, unique case-insensitive within the license
		QString hardwareId;    // 64 lowercase hex, unique within the license
	};
	const int kMaxSeatPcs = 250;

	struct LicenseRecord
	{
		QString hash;              // 64 lowercase hex, SHA-256 of the license id
		QString licenseId;
		QString kind = "offline";  // offline | online
		QString customerId;
		QString templateName;
		QMap<QString, QString> values;
		int seats = 1;
		QString validFrom, validUntil, hardwareId;
		bool wrappedKey = false;
		QString file;              // issued offline license text, stored unchanged
		QList<SeatPc> pcs;         // offline: the PCs of a schema 4 license (empty = a classic license); hardwareId is then ""
		bool blocked = false;
		bool onServer = false;
		bool legacy = false;       // imported from the old generator without a licenseId
		bool pending = false;      // online `add` failed after the request was sent: may exist on the server; the next snapshot decides
		QString createdAt;
		QList<HistoryEntry> history;
	};

	// Which opt-in checks the project's licenses use (LM-33). The defaults equal the behaviour before the profile existed.
	struct CheckProfile
	{
		QString time = "optional";     // off / optional / required: validFrom / validUntil
		QString binding = "optional";  // off / optional / required: node-lock to a machine
		QString tpmKey = "off";        // off / preferred / required (only with binding != off)
		bool clock = true, clockRegistry = false, tpmClock = false;
		int onlineComponents = 0;      // 0 = same as hardware.components
	};

	struct ProjectDocument
	{
		static const int currentFormat = 2;   // written only when a license has pcs, else 1; 1 and 2 are read

		// project
		QString id, name, created;
		bool offlineMode = true;
		bool onlineMode = false;
		int hardwareComponents = 0;
		QString hardwareSalt;
		CheckProfile checks;
		QString deliveryText;
		QString codegenFileName = "LicenseConfig.h";
		QString codegenNamespace = "AppLicense";
		QString codegenSaveDir;
		QString codegenLastSavedPath;   // where the header was written last (full path), "" = never
		QString codegenLastSavedAt;     // UTC "yyyy-MM-ddTHH:mm:ss"
		QString codeHash;               // SHA-256 (hex) of the header text the user last took on the Code page, "" = none (not written then)
		QJsonObject codeSettings;       // the code-relevant settings at that moment (see codeSettingsSnapshot)
		QString lastBackup;
		QString lastServerBackup;   // UTC time of the last server database backup (Server page), "" = never
		QString changedAt;   // UTC time of the last change made in the tool ("" = none yet); used by the backup reminder

		// keys
		KeyPair offlineKey;
		KeyPair serverKey;
		QString appKeyHex;         // "" or 64 lowercase hex

		// server
		QString serverInstance, serverUrl, serverDeployedAt;
		int leaseDays = 14;
		int maxReleasesPer30Days = 3;
		int requestLogMaxRows = 100000;   // server request log cap (rows, 0 = off); a missing key reads as the default
		// What the deployed server understands: 1 = before PC lists (LM-53), 2 = knows `allow`. Set to 2 after a deploy
		// with this tool version; a missing key reads as 1. PC-list calls are refused below 2.
		int serverProtocol = 1;

		QList<Property> properties;
		QList<Template> templates;
		QList<Customer> customers;
		QList<LicenseRecord> licenses;

		QJsonObject toJson() const;
		// false (with a message in *error) on a wrong format or any unexpected shape.
		static bool fromJson(const QJsonObject& json, ProjectDocument& out, QString* error = nullptr);

		// Best effort (see wipeString): overwrite the secrets in memory, then reset the document.
		void wipe();
	};

	// Overwrites the characters of a string / buffer (best effort, only this copy) and clears it.
	// Wiping does not reach Qt's JSON internals and does not work while anything else shares
	// a copy of the data; it only lowers the chance that secrets linger in freed memory.
	void wipeString(QString& s);
	void wipeBytes(QByteArray& b);
	void wipeStd(std::string& s);

	// Default hardware salt of a new project: a slug of the name, or a part of the
	// project id when the name has no [a-z0-9] characters.
	QString defaultHardwareSalt(const QString& name, const QString& projectId);

	bool isValidPropertyKey(const QString& key);
}

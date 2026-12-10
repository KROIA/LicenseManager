#pragma once
// Rules of the license project that need no widgets (spec sections 6, 7, 8): property
// definitions, templates, customers, offline licenses, states, delivery text, file check.
// Plain functions on the project document; Qt Core and the library only. They change the
// document in memory and never save it; the caller saves through ProjectStore.
// No function logs, and none puts the private key or the application key into history,
// delivery text or any file.

#include "ProjectModel.h"

#include "LicenseManager.h"

#include <QString>
#include <QStringList>

namespace LicenseTool
{
	const int kMaxProperties = 64;
	const int kMaxTextValue = 256;
	const qint64 kMaxLicenseFile = 256 * 1024;   // a license with 250 PCs is about 50 KB, a lease a few KB: the one limit of every file check

	QString currentIsoUtc();   // "YYYY-MM-DDTHH:MM:SS"

	// ---- History (7.7). Actions the tool writes: created, file issued, re-issued, blocked,
	// unblocked, seats changed, validity changed, properties changed, machine freed, deleted on server.
	void appendHistory(LicenseRecord& record, const QString& action, const QString& detail = QString());

	// ---- Properties (6)
	bool isReservedPropertyKey(const QString& key);   // prefix "lm."
	// bool "0"/"1"; int decimal signed 64 bit (optional '-', digits only); text at most 256 characters.
	bool validatePropertyValue(const Property& property, const QString& value, QString* error = nullptr);
	// Every key must be a defined property and every value valid for its type.
	bool validateValues(const ProjectDocument& doc, const QMap<QString, QString>& values, QString* error = nullptr);
	// A license stores only enabled values (LM-51): bool "1", int != 0, text not empty. A missing key
	// means off / 0 / "". The property default only prefills the editor.
	bool isEnabledValue(const Property& property, const QString& value);
	// The map without its off values. Keys the project does not define stay (validateValues refuses them).
	QMap<QString, QString> enabledValues(const ProjectDocument& doc, const QMap<QString, QString>& values);
	bool propertyUsedByLicense(const ProjectDocument& doc, const QString& key);
	// Warnings to show before a definition is saved (before == nullptr for a new one).
	QStringList propertyWarnings(const Property* before, const Property& after);
	// New property (any time, 6.3). addedAt is set here.
	bool addProperty(ProjectDocument& doc, Property property, QString* error = nullptr);
	// Once a license exists, key and type cannot change. Without licenses a new key is also
	// renamed in the templates.
	bool changeProperty(ProjectDocument& doc, QString key, const Property& changed, QString* error = nullptr);
	bool setPropertyRetired(ProjectDocument& doc, QString key, bool retired, QString* error = nullptr);
	// Refused while a license uses the property (retire it instead). Also removes it from templates.
	bool deleteProperty(ProjectDocument& doc, QString key, QString* error = nullptr);

	// ---- Templates (7.5)
	bool addTemplate(ProjectDocument& doc, const Template& tpl, QString* error = nullptr);
	bool changeTemplate(ProjectDocument& doc, QString name, const Template& tpl, QString* error = nullptr);
	bool deleteTemplate(ProjectDocument& doc, QString name, QString* error = nullptr);

	struct LicenseDraft
	{
		QString kind;
		QString templateName;
		QMap<QString, QString> values;
		int seats = 1;
		QString validFrom;
		QString validUntil;   // end of the day today + validDays, "YYYY-MM-DDT23:59:59"; "" for no end
	};
	// Names, keys, ids and hashes are taken by value on purpose: callers often pass a reference into
	// the document's own lists, which these functions modify.
	// Copies the template; later changes of the template do not touch the license.
	bool draftFromTemplate(const ProjectDocument& doc, const QString& templateName, LicenseDraft& out,
						   QString* error = nullptr, const QString& nowIso = QString());

	// ---- Customers (8)
	// Returns the new id, "" on error. A customer needs a name or a company.
	QString addCustomer(ProjectDocument& doc, Customer customer, QString* error = nullptr);
	bool changeCustomer(ProjectDocument& doc, QString id, const Customer& customer, QString* error = nullptr);
	// Refused while a license is assigned.
	bool deleteCustomer(ProjectDocument& doc, QString id, QString* error = nullptr);

	struct SearchResult
	{
		QStringList customerIds;
		QStringList licenseHashes;   // matching licenses and all licenses of matching customers
	};
	// Customer fields (substring, any case); license id (key with or without dashes, any case, at
	// least 4 characters); hash prefix and hardware id prefix (8 or more hex characters); a request
	// code (its hardware id). Empty text finds nothing.
	SearchResult searchProject(const ProjectDocument& doc, const QString& text);

	// ---- Offline licenses (7.1, 7.4)
	// The project's application key, created once if the document has none. false: no random numbers.
	bool ensureAppKey(ProjectDocument& doc);

	// The reason the project's check profile (project.checks, LM-33) forbids a license with these
	// dates / binding, "" if it conforms. time off: no dates and no template with validDays;
	// time required: an end date; binding off: not bound; binding required: bound; a bound license
	// needs hardware components in the project.
	QString profileRefusal(const ProjectDocument& doc, const QString& validFrom, const QString& validUntil,
						   bool bound, const QString& templateName = QString());

	// One PC of a seat list. A new PC has a request code (or a bare hardware id); a PC kept on a re-issue has
	// no request text and is found by its hardware id.
	struct PcRequest
	{
		QString name;           // 1..64 characters, unique case-insensitive
		QString requestText;
		QString hardwareId;     // only for a kept PC (empty request text)
	};
	// What the online mode uses to identify the machine: its own mask, 0 = the same as the offline one.
	quint32 effectiveOnlineComponents(const ProjectDocument& doc);
	// "" when the list is fine, else a message that names the PC. existing = the PCs the license has already (re-issue).
	// online: the request's online hardware id and mask (project.checks.onlineComponents) count instead of the offline ones;
	// a request code whose mask differs (also a code without "o") is refused as made by an older license header.
	// resolved (optional): name and hardware id (the online id with online) of every PC, in order.
	QString validatePcRequests(const ProjectDocument& doc, const QList<PcRequest>& pcs, const QList<SeatPc>& existing = QList<SeatPc>(),
							   bool online = false, QList<SeatPc>* resolved = nullptr);

	struct OfflineIssue
	{
		QString customerId;    // "" = unassigned
		QString name;          // license name; "" = the customer's name, else company
		bool bind = false;     // bind to a PC: requires requestText; without bind requestText must be empty
		QString requestText;   // pasted request code or bare hardware id
		QString validFrom;     // "" = no bound, else a date or date and time (UTC)
		// "" = no end. A date-only end means "valid through that day (UTC)": the tool writes
		// <date>T23:59:59. Must lie in the future.
		QString validUntil;
		QString templateName;  // for the record only
		QMap<QString, QString> values;
		// LM-53: a license (schema 4) for a list of PCs, 1..250. Exclusive with bind / requestText.
		QList<PcRequest> pcs;
	};
	struct IssueResult
	{
		bool ok = false;
		QString error;
		QString hash;        // key of the record in the document
		QString fileText;    // the .lic file
		QString note;        // something the user should know (e.g. issued without the TPM key although the profile prefers it)
	};
	// Builds, signs and stores a new offline license record. With a machine key in the request the
	// application key is wrapped for it. Refused when the offline mode is off, when bind and
	// requestText disagree (including a whitespace-only text), or when the end is not in the future.
	// The document is unchanged on failure.
	IssueResult issueOfflineLicense(ProjectDocument& doc, const OfflineIssue& issue);

	struct ReissueChanges
	{
		bool setValues = false;
		QMap<QString, QString> values;
		bool setValidity = false;
		QString validFrom, validUntil;
		// LM-53: the new PC list of a license that has one: kept PCs without request text, new PCs with one, the rest is removed.
		bool setPcs = false;
		QList<PcRequest> pcs;
	};
	// New file from the stored record: same license id and hardware binding and wrapped key, new
	// issuedAt and nonce. Legacy records (no license id) cannot be re-issued; neither can a license
	// whose end has passed (change the validity in the same call).
	IssueResult reissueOfflineLicense(ProjectDocument& doc, QString hash, const ReissueChanges& changes = ReissueChanges());

	// Renames a PC of a license in the record only (no new file). The name must be unique in the license.
	bool renamePc(ProjectDocument& doc, QString hash, QString hardwareId, QString name, QString* error = nullptr);

	// Assign to a customer ("" = unassigned); history entry "assigned".
	bool assignLicense(ProjectDocument& doc, QString hash, QString customerId, QString* error = nullptr);
	// Removes the local record. Refused for records that exist on the server (deleted there, stage 5).
	// The typed confirmation is the caller's job. The history goes with the record.
	bool deleteLicenseRecord(ProjectDocument& doc, QString hash, QString* error = nullptr);

	// ---- State (7.3), delivery (7.6), file check
	enum class LicenseState { blocked, expired, notYetValid, expiring, seatsFull, active };
	struct StateInfo
	{
		LicenseState state = LicenseState::active;
		int daysLeft = 0;   // for expiring
	};
	// First matching rule in the order of the enum. machinesInUse < 0: unknown (no seats check).
	StateInfo licenseState(const LicenseRecord& record, const QString& nowIso = QString(), int machinesInUse = -1);
	QString stateText(const StateInfo& info);

	// The project's delivery text with {customer} {company} {licenseId} {validUntil} {seats}.
	// {licenseId} is the product key with dashes. Placeholders are replaced once, in one pass.
	// An empty (or whitespace only) project text uses defaultDeliveryText().
	QString deliveryText(const ProjectDocument& doc, const LicenseRecord& record);
	QString defaultDeliveryText();
	// The same expansion for any text (the editor's live preview).
	QString expandDeliveryText(const ProjectDocument& doc, const LicenseRecord& record, const QString& text);

	struct FileCheck
	{
		bool loaded = false;    // the text is a license file
		LicenseManager::License::VerificationResult result = LicenseManager::License::VerificationResult::malformed;
		QString text;           // License::toString(result), or why it could not be loaded
		QString licenseId;      // product key with dashes
		QString matchedHash;    // record of this project with the same license id, if any
		QString keyName;        // "offline key" or "server key": the key of this project the signature verified against ("" = none)
		QString boundTo;        // first 12 characters of the hardware id the file is bound to ("" = not bound)
	};
	// Verifies a .lic text against the project's offline public key. hardwareId = the machine to
	// check for; "" checks the file itself (its own binding is accepted). licenseId and matchedHash
	// are filled only when the signature verifies; a file without a license id (old generator) is
	// matched to its legacy record by the SHA-256 of the exact file text. The caller checks the file
	// size before reading it (a text over 1 MiB is not loaded here either).
	FileCheck checkLicenseFile(const ProjectDocument& doc, const QString& fileText,
							   const QString& hardwareId = QString(), const QString& nowIso = QString());

	// ---- Check profile (LM-33)
	// Lock rule: the hardware components and the salt are fixed while an issued, non-legacy offline license
	// with a hardware id exists (changing them changes every customer's id); the identity mask of the online
	// mode while an online license exists.
	bool hardwareSettingsLocked(const ProjectDocument& doc);
	bool onlineComponentsLocked(const ProjectDocument& doc);
	// Issued offline licenses (not legacy) that do not meet the profile: time required and no end date,
	// binding required and not bound, TPM key required and the stored file has not the policy "required".
	int countNotMeetingProfile(const ProjectDocument& doc, const CheckProfile& profile);
}

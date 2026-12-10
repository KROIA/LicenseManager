#pragma once
// Online operations of the license project (spec 7.2, 7.3, 7.7, 9.1, 9.2) without widgets and without
// a process: for each operation a call builder (validates the input, returns the script command and
// options for ServerAdmin) and a function that applies a successful script result to the document and
// writes the history entry. The document is the local notebook; `onServer` and `blocked` only remember
// the last view of the server. Nothing here logs; the license id of an added license goes into the
// record only. The caller saves the document through ProjectStore.

#include "ProjectModel.h"
#include "ServerAdmin.h"

#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

namespace LicenseTool
{
	// ---- Server view (result of `snapshot` / `activations`) ----------------------------------------
	struct ServerLicense
	{
		QString hash;
		int seats = 0;
		int inUse = 0;
		QString validFrom, validUntil;   // "" = open
		bool revoked = false;
		QMap<QString, QString> data;
		QString createdAt;
		int releases30d = 0;
		QStringList allowed;   // PC list (hardware ids, sorted): empty = no list. Meaningful only with ServerSnapshot::hasAllowed.
	};
	struct ServerActivation
	{
		QString hash, hardwareId, firstSeen, lastSeen;
	};
	struct ServerRelease
	{
		QString hash, releasedAt;
	};
	struct ServerSnapshot
	{
		QList<ServerLicense> licenses;
		QList<ServerActivation> activations;
		QList<ServerRelease> releases;
		bool hasAllowed = false;   // the server answer had an `allowed` part (protocol 2); an older server has none
		QString readAt;   // UTC start time of the call that read it (ScriptResult::startedAt); "" = unknown
		int indexOf(const QString& hash) const;
	};
	// Strict: wrong shape or type -> false with a message. Values of `data` must be strings.
	// readAt = ScriptResult::startedAt of the snapshot call; applySnapshot refuses a snapshot without it.
	bool parseSnapshot(const QJsonObject& doc, ServerSnapshot& out, QString* error = nullptr, const QString& readAt = QString());
	// Result of `activations`: fills activations and releases only.
	bool parseActivations(const QJsonObject& doc, ServerSnapshot& out, QString* error = nullptr, const QString& readAt = QString());

	// ---- PC lists (LM-53): drift between the project's list and the server's
	struct PcDrift
	{
		bool known = false;          // the record has pcs, the server answered with an `allowed` part
		QStringList onlyLocal;       // names of PCs in the project that the server does not list
		QStringList onlyServer;      // short ids of server-listed PCs the project does not have
		bool inSync() const { return known && onlyLocal.isEmpty() && onlyServer.isEmpty(); }
	};
	PcDrift pcDrift(const LicenseRecord& record, const ServerSnapshot& snapshot);
	// Names the activations of a record: hardware id -> PC name ("" when the PC is not in the record's list).
	QString pcNameOf(const LicenseRecord& record, const QString& hardwareId);

	// ---- Join by hash (9.2) --------------------------------------------------------------------------
	enum class LinkState { linked, serverOnly, localOnly };
	struct OnlineRow
	{
		LinkState link = LinkState::linked;
		QString hash;
		int local = -1;    // index into doc.licenses, -1 for server only
		int server = -1;   // index into snapshot.licenses, -1 for local only
	};
	// Online records (and pending ones) in document order, then the server-only rows in snapshot order.
	QList<OnlineRow> joinSnapshot(const ProjectDocument& doc, const ServerSnapshot& snapshot);

	struct ApplySummary
	{
		int linked = 0, serverOnly = 0, localOnly = 0;
		int confirmedPending = 0, discardedPending = 0;
		int keptPending = 0;      // pending and not on the server, but the snapshot may be older than the add
		bool refused = false;     // the snapshot has no read time: nothing was changed
	};
	// Remembers the last view: onServer and blocked of the online records. A pending record (a failed
	// `add` that carried id and hash) is kept when its hash is on the server and removed when not, but only when
	// the snapshot was started at least 10 s after the record was created (an older snapshot cannot tell).
	ApplySummary applySnapshot(ProjectDocument& doc, const ServerSnapshot& snapshot);

	// ---- Call builders ---------------------------------------------------------------------------------
	struct OnlineCall
	{
		bool ok = false;
		QString error;            // why the input was refused
		QString command;          // for ServerAdmin::runLicense
		QStringList options;      // without --instance / --json; only --hash, never a license id
	};
	struct OnlineIssue
	{
		QString customerId;       // "" = unassigned
		QString templateName;     // for the record only
		QMap<QString, QString> values;
		int seats = 1;
		QString validFrom;        // "" = open
		QString validUntil;       // "" = open; a date-only end means "through that day": T23:59:59
		// LM-53: seats bound to PCs. name + online hardware id of 1..250 PCs; seats is then the number of PCs and is not sent.
		QList<SeatPc> pcs;
	};
	// Refusal text for PC-list calls to a server that does not know them (project.serverProtocol < 2); "" when fine.
	QString pcProtocolRefusal(const ProjectDocument& doc);
	// Dates: YYYY-MM-DD or YYYY-MM-DDTHH:MM:SS, real calendar dates from 1970; "" is allowed (open).
	bool isValidServerDate(const QString& text);
	// Date-only end -> <date>T23:59:59 (same rule as the offline licenses).
	QString serverEnd(const QString& until);

	// Instance name rule of the scripts (instance.mjs normalizeName): lowercase letters, digits and dashes, at most 54
	// characters, no dash at either end; "" when nothing is left.
	QString normalizeInstanceName(const QString& text);
	// The project's server instance, else the normalized project name ("" when neither gives a valid name).
	QString instanceNameFor(const ProjectDocument& doc);

	// The confirmed scripts folder: an absolute path holding scripts/license.mjs, scripts/setup.mjs, scripts/backup.mjs and package.json.
	// A relative path is refused: it would be resolved against whatever the working directory is later.
	bool isScriptsFolder(const QString& dir);

	OnlineCall callSnapshot();
	OnlineCall callActivations(const QString& hash);
	// Seats >= 1, validity dates valid and ordered, values valid for the defined properties (no `lm.`), at most 64 keys.
	OnlineCall callAdd(const ProjectDocument& doc, const OnlineIssue& issue);
	// `add --hash` from the local record (seats, validity, values), for a local-only license.
	// serverProtocol: the project's; a record with pcs needs 2.
	OnlineCall callRestore(const LicenseRecord& record, int serverProtocol = 1);
	OnlineCall callBlock(const QString& hash, bool block);
	// record: when given, a license with a PC list is refused (its seats are its PCs: use callAllow).
	OnlineCall callSeats(const QString& hash, int seats, const LicenseRecord* record = nullptr);
	// `allow --hash H --set ids`: the server's list becomes exactly these PCs (1..250, online hardware ids), the others are freed.
	OnlineCall callAllow(const ProjectDocument& doc, const QString& hash, const QList<SeatPc>& pcs);
	OnlineCall callValidity(const QString& hash, const QString& from, const QString& until);
	// One license (hash) or all (hash empty). `merge` keys must be defined properties with valid values,
	// `remove` keys must be valid keys; `lm.` is refused; at most 64 keys per call.
	OnlineCall callData(const ProjectDocument& doc, const QString& hash, const QMap<QString, QString>& merge, const QStringList& remove);
	// hardwareId "" = all machines of the license.
	OnlineCall callFree(const QString& hash, const QString& hardwareId);
	OnlineCall callDelete(const QString& hash);

	// ---- Applying results ------------------------------------------------------------------------------
	struct AddOutcome
	{
		bool ok = false;         // the license exists on the server and in the document
		bool pending = false;    // failed call that may have created it: record kept, snapshot decides
		QString error;
		QString hash;
		QString licenseId;       // set when the server created the license but no new record was stored (duplicate hash): never lost
	};
	// result of `add`. Success: id and hash are always stored in a new online record (callAdd checked the issue
	// before the call; a validity text that does not check out now is stored as given). A failure document with id
	// and hash (failedId, failedHash) stores a pending record. Any other failure changes nothing.
	AddOutcome applyAdd(ProjectDocument& doc, const OnlineIssue& issue, const ScriptResult& result);

	// The apply functions below return true when a record of the document was changed, false when there
	// is none (a "server only" row): the operation on the server still happened.
	bool applyBlock(ProjectDocument& doc, const QString& hash, bool blocked);
	bool applySeats(ProjectDocument& doc, const QString& hash, int seats);
	// New PC list of the record (names stay in the project); seats = number of PCs; history lists added and removed names.
	bool applyAllow(ProjectDocument& doc, const QString& hash, const QList<SeatPc>& pcs, int freed);
	bool applyValidity(ProjectDocument& doc, const QString& hash, const QString& from, const QString& until);
	bool applyData(ProjectDocument& doc, const QString& hash, const QMap<QString, QString>& merge, const QStringList& remove);
	// `data --all`: every online record that is on the server.
	int applyDataAll(ProjectDocument& doc, const QMap<QString, QString>& merge, const QStringList& remove);
	bool applyFree(ProjectDocument& doc, const QString& hash, const QString& hardwareId, int freed);
	bool applyRestore(ProjectDocument& doc, const QString& hash);
	// Removes the local record (server rows are gone). The typed confirmation is the caller's job.
	bool applyDelete(ProjectDocument& doc, const QString& hash);

	// "Assign to a customer" for a server-only row: creates the local record without a license id.
	bool assignServerOnly(ProjectDocument& doc, const ServerLicense& row, const QString& customerId, QString* error = nullptr);

	// ---- Support lookup (12) -----------------------------------------------------------------------------
	struct SupportHit
	{
		QString hash;
		QString reason;       // product key | hash prefix | hardware id | request code
		QString hardwareId;   // for the hardware reasons
	};
	// Text: product key (with or without dashes), hash prefix (8+ hex), hardware id prefix (8+ hex) or
	// a request code. Looks in the document and, when given, in the snapshot (activations).
	QList<SupportHit> supportLookup(const ProjectDocument& doc, const ServerSnapshot* snapshot, const QString& text);
}

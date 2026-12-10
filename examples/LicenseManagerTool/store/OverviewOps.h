#pragma once
// Overview, expiry list, backup reminder, developer license and diagnostics verdicts (spec 12, 13) without widgets.
// Every function takes the project document and, where the server matters, the last snapshot (nullptr = not read).
// Nothing here changes the document except ensureDeveloperCustomer.

#include "OnlineOps.h"
#include "ProjectOps.h"

#include <QList>
#include <QString>
#include <QStringList>

namespace LicenseTool
{
	QString customerLabelOf(const ProjectDocument& doc, const QString& customerId);   // name, else company, else "(unassigned)"

	// The state of a license as the user should see it: the server's validity, seats and blocked flag win when the
	// license is in the snapshot (srv), the record's own notes otherwise. rec or srv may be nullptr (not both).
	StateInfo effectiveState(const LicenseRecord* rec, const ServerLicense* srv, const QString& nowIso = QString());

	// ---- Overview (13)
	struct OverviewCounts
	{
		int customers = 0, licenses = 0, offline = 0, online = 0, blocked = 0, expiring = 0;
		bool seatsKnown = false;    // a snapshot was read
		int seatsUsed = 0, seatsTotal = 0;   // licenses on the server: linked and server only; local only is left out
		int linked = 0, serverOnly = 0, localOnly = 0;   // consistency (9.2); only with a snapshot
	};
	OverviewCounts overviewCounts(const ProjectDocument& doc, const ServerSnapshot* snap, const QString& nowIso = QString());

	// Backup reminder (5.2): the last backup (or the creation of the project when there never was one) is older than
	// 30 days and the project changed after it.
	bool backupOverdue(const ProjectDocument& doc, const QString& nowIso = QString(), int* daysSince = nullptr);

	// Server backup reminder: an online project whose server was deployed from the tool and has had no server backup
	// (Server page) for more than 30 days (counted from the deployment when there never was one). The server data changes
	// all the time, so unlike the project backup there is no "changed since" test.
	bool serverBackupOverdue(const ProjectDocument& doc, const QString& nowIso = QString(), int* daysSince = nullptr);

	struct AttentionItem
	{
		enum Kind { expiring, seatsFull, serverOnly, localOnly, backup, serverBackup, notLoggedIn };
		Kind kind = expiring;
		QString chip;   // short label
		QString text;
		QString hash;   // the license to open ("" = none)
	};
	// loginKnown: the Cloudflare status was read (loggedIn is meaningful).
	QList<AttentionItem> attentionItems(const ProjectDocument& doc, const ServerSnapshot* snap, bool loginKnown, bool loggedIn, const QString& nowIso = QString());

	struct ExpiryRow
	{
		QString hash, customer, kind, templateName, validUntil;
		int daysLeft = 0;
		StateInfo state;
	};
	// Licenses whose end lies within withinDays days (not yet over), soonest first.
	QList<ExpiryRow> expiryList(const ProjectDocument& doc, const ServerSnapshot* snap, int withinDays, const QString& nowIso = QString());
	// "Extend": the end one year after the current end (or today when it is over or open), as YYYY-MM-DD.
	QString suggestedEnd(const QString& currentEnd, const QString& nowIso = QString());

	// ---- Developer license (this PC)
	// Request code of this machine with the project's hardware components and salt (Default components when the
	// project has none). Contains the machine key: it goes only into the license dialog.
	QString developerRequest(const ProjectDocument& doc);
	// Booleans on, everything else at its default (what a developer wants to test with).
	QMap<QString, QString> developerValues(const ProjectDocument& doc);
	// The customer "Developer": found, or created (created = true).
	QString ensureDeveloperCustomer(ProjectDocument& doc, bool* created = nullptr);

	// ---- Diagnostics (12)
	struct Verdict
	{
		enum Level { good, warn, crit };
		Level level = good;
		QString title;            // "Works", "Blocked since ...", ...
		QString appCheck;         // what License::check reports in the application
		QString appServer;        // what the server answers to a lease request ("" = not applicable)
		QString note;
		QStringList machines;     // for "All N seats in use": hardware id (12 characters) and last contact
		QString hash, customer, license;
	};
	// hardwareId: a machine to check (hex prefix or full id), "" = a machine that is not yet on the server.
	Verdict verdictFor(const ProjectDocument& doc, const ServerSnapshot* snap, const QString& hash, const QString& hardwareId = QString(), const QString& nowIso = QString());
	// Licenses matching what the user typed: product key, hash prefix, hardware id, request code (supportLookup) and
	// customer text (searchProject). Hash and the hardware id of a machine hit; at most `limit`.
	QList<SupportHit> diagnosticsHits(const ProjectDocument& doc, const ServerSnapshot* snap, const QString& text, int limit = 8);
}

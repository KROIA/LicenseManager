#include "OverviewOps.h"

#include "LicenseManager.h"

#include <QDate>
#include <QDateTime>
#include <QSet>

namespace LicenseTool
{
	namespace
	{
		// Seconds since the epoch of "YYYY-MM-DD[THH:MM:SS]" (UTC); false when it is not a date.
		bool epoch(const QString& iso, qint64& out, bool endOfDay = false)
		{
			if (iso.isEmpty())
				return false;
			const QDateTime t = QDateTime::fromString((iso.size() == 10 ? iso + (endOfDay ? "T23:59:59" : "T00:00:00") : iso) + "Z", Qt::ISODate);
			if (!t.isValid())
				return false;
			out = t.toSecsSinceEpoch();
			return true;
		}

		qint64 nowSecs(const QString& nowIso)
		{
			qint64 n = 0;
			return epoch(nowIso, n) ? n : QDateTime::currentSecsSinceEpoch();
		}

		const LicenseRecord* findRecord(const ProjectDocument& doc, const QString& hash)
		{
			for (const LicenseRecord& l : doc.licenses)
				if (l.hash == hash)
					return &l;
			return nullptr;
		}

		const ServerLicense* findServer(const ServerSnapshot* snap, const QString& hash)
		{
			if (!snap)
				return nullptr;
			const int i = snap->indexOf(hash);
			return i >= 0 ? &snap->licenses.at(i) : nullptr;
		}

		int daysUntil(const QString& until, qint64 now)
		{
			qint64 u = 0;
			if (!epoch(until, u, true))
				return 1000000;
			return int((u - now + 86399) / 86400);
		}
	}

	QString customerLabelOf(const ProjectDocument& doc, const QString& id)
	{
		for (const Customer& c : doc.customers)
			if (c.id == id)
				return c.name.isEmpty() ? c.company : c.name;
		return "(unassigned)";
	}

	StateInfo effectiveState(const LicenseRecord* rec, const ServerLicense* srv, const QString& nowIso)
	{
		LicenseRecord t;
		if (rec)
			t = *rec;
		if (srv)
		{
			t.kind = "online";
			t.seats = srv->seats;
			t.validFrom = srv->validFrom;
			t.validUntil = srv->validUntil;
			t.blocked = srv->revoked;
			return licenseState(t, nowIso, srv->inUse);
		}
		return licenseState(t, nowIso);
	}

	OverviewCounts overviewCounts(const ProjectDocument& doc, const ServerSnapshot* snap, const QString& nowIso)
	{
		OverviewCounts c;
		c.customers = doc.customers.size();
		c.seatsKnown = snap != nullptr;
		QSet<QString> seen;
		auto count = [&](const LicenseRecord* rec, const ServerLicense* srv) {
			const StateInfo s = effectiveState(rec, srv, nowIso);
			if (s.state == LicenseState::blocked)
				++c.blocked;
			else if (s.state == LicenseState::expiring)
				++c.expiring;
		};
		for (const LicenseRecord& l : doc.licenses)
		{
			++c.licenses;
			(l.kind == "online" ? c.online : c.offline)++;
			const ServerLicense* srv = l.kind == "online" ? findServer(snap, l.hash) : nullptr;
			count(&l, srv);
			if (l.kind == "online" && snap)
			{
				seen.insert(l.hash);
				if (srv)
				{
					++c.linked;
					c.seatsUsed += srv->inUse;
					c.seatsTotal += srv->seats;
				}
				else
					++c.localOnly;
			}
		}
		if (snap)
			for (const ServerLicense& s : snap->licenses)
				if (!seen.contains(s.hash))
				{
					++c.serverOnly;
					++c.licenses;
					++c.online;
					c.seatsUsed += s.inUse;
					c.seatsTotal += s.seats;
					count(nullptr, &s);
				}
		return c;
	}

	bool backupOverdue(const ProjectDocument& doc, const QString& nowIso, int* daysSince)
	{
		const QString reference = doc.lastBackup.isEmpty() ? doc.created : doc.lastBackup;
		qint64 ref = 0, changed = 0;
		if (!epoch(reference, ref) || !epoch(doc.changedAt, changed))
			return false;   // unknown dates or never changed: nothing to remind of
		const int days = int((nowSecs(nowIso) - ref) / 86400);
		if (daysSince)
			*daysSince = days;
		// With no backup at all the creation itself is the reference: the project holds data from then on.
		return days > 30 && (doc.lastBackup.isEmpty() ? changed >= ref : changed > ref);
	}

	bool serverBackupOverdue(const ProjectDocument& doc, const QString& nowIso, int* daysSince)
	{
		qint64 ref = 0;
		if (!doc.onlineMode || !epoch(doc.lastServerBackup.isEmpty() ? doc.serverDeployedAt : doc.lastServerBackup, ref))
			return false;
		const int days = int((nowSecs(nowIso) - ref) / 86400);
		if (daysSince)
			*daysSince = days;
		return days > 30;
	}

	QList<AttentionItem> attentionItems(const ProjectDocument& doc, const ServerSnapshot* snap, bool loginKnown, bool loggedIn, const QString& nowIso)
	{
		QList<AttentionItem> out;
		auto add = [&out](AttentionItem::Kind k, const QString& chip, const QString& text, const QString& hash) {
			AttentionItem a;
			a.kind = k;
			a.chip = chip;
			a.text = text;
			a.hash = hash;
			out.append(a);
		};
		QSet<QString> seen;
		for (const LicenseRecord& l : doc.licenses)
		{
			const ServerLicense* srv = l.kind == "online" ? findServer(snap, l.hash) : nullptr;
			const StateInfo s = effectiveState(&l, srv, nowIso);
			const QString who = customerLabelOf(doc, l.customerId);
			if (s.state == LicenseState::expiring)
				add(AttentionItem::expiring, QString("Expiring in %1 days").arg(s.daysLeft), who + ": " + (l.templateName.isEmpty() ? l.kind : l.templateName + ", " + l.kind), l.hash);
			// Tested on its own: an expiring or blocked license can be at its seat limit as well.
			if (srv && srv->inUse >= srv->seats)
				add(AttentionItem::seatsFull, "Seats full", QString("%1: %2 of %3 seats in use").arg(who).arg(srv->inUse).arg(srv->seats), l.hash);
			if (l.kind == "online" && snap)
			{
				seen.insert(l.hash);
				if (!srv)
					add(AttentionItem::localOnly, "Local only", who + ": missing on the server", l.hash);
			}
		}
		if (snap)
			for (const ServerLicense& s : snap->licenses)
				if (!seen.contains(s.hash))
				{
					add(AttentionItem::serverOnly, "Server only", "License on the server without a local record (" + s.hash.left(8) + "...)", s.hash);
					if (s.inUse >= s.seats)
						add(AttentionItem::seatsFull, "Seats full", QString("%1 of %2 seats in use (server only)").arg(s.inUse).arg(s.seats), s.hash);
				}
		int days = 0;
		if (backupOverdue(doc, nowIso, &days))
			add(AttentionItem::backup, "Backup overdue",
				(doc.lastBackup.isEmpty() ? QString("No backup yet") : "Last backup " + doc.lastBackup.left(10)) + QString(" (%1 days ago), project changed since.").arg(days), QString());
		if (serverBackupOverdue(doc, nowIso, &days))
			add(AttentionItem::serverBackup, "Server backup overdue",
				(doc.lastServerBackup.isEmpty() ? QString("No server backup yet") : "Last server backup " + doc.lastServerBackup.left(10)) + QString(" (%1 days ago).").arg(days), QString());
		if (doc.onlineMode && loginKnown && !loggedIn)
			add(AttentionItem::notLoggedIn, "Not logged in", "Online functions need the Cloudflare login.", QString());
		return out;
	}

	QList<ExpiryRow> expiryList(const ProjectDocument& doc, const ServerSnapshot* snap, int withinDays, const QString& nowIso)
	{
		QList<ExpiryRow> out;
		const qint64 now = nowSecs(nowIso);
		QSet<QString> seen;
		auto consider = [&](const LicenseRecord* rec, const ServerLicense* srv) {
			const QString until = srv ? srv->validUntil : rec->validUntil;
			if (until.isEmpty())
				return;
			const int days = daysUntil(until, now);
			qint64 u = 0;
			if (!epoch(until, u, true) || u < now || days > withinDays)
				return;
			ExpiryRow r;
			r.hash = rec ? rec->hash : srv->hash;
			r.customer = rec ? customerLabelOf(doc, rec->customerId) : QString("(unassigned)");
			r.kind = rec ? rec->kind : QString("online");
			r.templateName = rec ? rec->templateName : QString();
			r.validUntil = until;
			r.daysLeft = days;
			r.state = effectiveState(rec, srv, nowIso);
			out.append(r);
		};
		for (const LicenseRecord& l : doc.licenses)
		{
			const ServerLicense* srv = l.kind == "online" ? findServer(snap, l.hash) : nullptr;
			seen.insert(l.hash);
			consider(&l, srv);
		}
		if (snap)
			for (const ServerLicense& s : snap->licenses)
				if (!seen.contains(s.hash))
					consider(nullptr, &s);
		std::stable_sort(out.begin(), out.end(), [](const ExpiryRow& a, const ExpiryRow& b) { return a.daysLeft < b.daysLeft; });
		return out;
	}

	QString suggestedEnd(const QString& currentEnd, const QString& nowIso)
	{
		const qint64 now = nowSecs(nowIso);
		qint64 end = 0;
		const qint64 base = epoch(currentEnd, end, true) && end > now ? end : now;
		return QDateTime::fromSecsSinceEpoch(base, Qt::UTC).date().addYears(1).toString(Qt::ISODate);
	}

	QString developerRequest(const ProjectDocument& doc)
	{
		const std::uint32_t components = doc.hardwareComponents != 0 ? static_cast<std::uint32_t>(doc.hardwareComponents)
																	: static_cast<std::uint32_t>(LicenseManager::HardwareId::Default);
		const std::string salt = doc.hardwareSalt.toStdString();
		return QString::fromStdString(doc.checks.tpmKey != "off" ? LicenseManager::HardwareId::makeLicenseRequestTpm(components, salt)
																  : LicenseManager::HardwareId::makeLicenseRequest(components, salt));
	}

	QMap<QString, QString> developerValues(const ProjectDocument& doc)
	{
		QMap<QString, QString> v;
		for (const Property& p : doc.properties)
			if (!p.retired && p.type == "bool")
				v[p.key] = "1";
		return v;
	}

	QString ensureDeveloperCustomer(ProjectDocument& doc, bool* created)
	{
		if (created)
			*created = false;
		for (const Customer& c : doc.customers)
			if (c.name == "Developer")
				return c.id;
		Customer c;
		c.name = "Developer";
		c.notes = "Licenses for the developer's own machines.";
		const QString id = addCustomer(doc, c);
		if (created && !id.isEmpty())
			*created = true;
		return id;
	}

	Verdict verdictFor(const ProjectDocument& doc, const ServerSnapshot* snap, const QString& hash, const QString& hardwareId, const QString& nowIso)
	{
		Verdict v;
		const LicenseRecord* rec = findRecord(doc, hash);
		const ServerLicense* srv = findServer(snap, hash);
		v.hash = hash;
		v.customer = rec ? customerLabelOf(doc, rec->customerId) : QString("(unassigned)");
		const bool online = (rec ? rec->kind == "online" : true);
		const QString from = srv ? srv->validFrom : (rec ? rec->validFrom : QString());
		const QString until = srv ? srv->validUntil : (rec ? rec->validUntil : QString());
		const qint64 now = nowSecs(nowIso);
		qint64 f = 0, u = 0;
		v.license = (online ? "online" : "offline") + QString(rec && !rec->templateName.isEmpty() ? ", " + rec->templateName : QString()) +
					(until.isEmpty() ? ", no end" : ", until " + until.left(10));
		auto set = [&v](Verdict::Level l, const QString& t, const QString& check, const QString& server) {
			v.level = l;
			v.title = t;
			v.appCheck = check;
			v.appServer = server;
		};
		const bool blocked = srv ? srv->revoked : (rec && rec->blocked);
		if (online && snap && !srv)
		{
			set(Verdict::crit, "Not on the server", "revoked", "unknown license");
			v.note = "The project has this license but the server does not (instance re-created?). Restore it to the server in the online view.";
		}
		else if (blocked)
		{
			QString since = "(date not recorded)";
			if (rec)
				for (int i = rec->history.size() - 1; i >= 0; --i)
					if (rec->history.at(i).action == "blocked")
					{
						since = rec->history.at(i).at.left(10);
						break;
					}
			set(Verdict::crit, "Blocked since " + since, "revoked", "revoked");
		}
		else if (epoch(until, u, true) && u < now)
			set(Verdict::crit, "Expired on " + until.left(10), "expired", online ? "expired" : QString());
		else if (epoch(from, f) && f > now)
		{
			set(Verdict::warn, "Not valid before " + from.left(10), "not yet valid", online ? "ok" : QString());
			if (online)
				v.note = "The lease is issued and the machine takes its seat; the application refuses it until the date.";
		}
		else if (online && srv && srv->inUse >= srv->seats)
		{
			bool hasSeat = false;
			for (const ServerActivation& a : snap->activations)
				if (a.hash == hash)
				{
					v.machines << a.hardwareId.left(12) + "...  last contact " + a.lastSeen.left(16).replace('T', ' ');
					hasSeat = hasSeat || (!hardwareId.isEmpty() && a.hardwareId.startsWith(hardwareId));
				}
			if (hasSeat)
				set(Verdict::good, "Works", "valid", "ok");
			else
			{
				set(Verdict::warn, QString("All %1 seats in use").arg(srv->seats), "wrong machine", "no seats");
				v.note = "A new machine gets no seat. Free one in the online view.";
			}
		}
		else if (!online && rec && !rec->hardwareId.isEmpty() && !hardwareId.isEmpty() && !rec->hardwareId.startsWith(hardwareId) && !hardwareId.startsWith(rec->hardwareId))
			set(Verdict::warn, "Wrong machine", "wrong machine", QString());   // the license is bound to another PC
		else
			set(Verdict::good, "Works", "valid", online ? "ok" : QString());
		// The release limit is not a check result (it answers a release, not a check): a note, never the verdict.
		if (online && srv && doc.maxReleasesPer30Days > 0 && srv->releases30d >= doc.maxReleasesPer30Days)
			v.note += (v.note.isEmpty() ? "" : " ") + QString("Release limit reached: %1 releases in the last 30 days, %2 allowed; the server answers a further release with 'too many releases'. Freeing a seat in the tool does not count.")
														  .arg(srv->releases30d).arg(doc.maxReleasesPer30Days);
		if (!online)
		{
			v.note += (v.note.isEmpty() ? "" : " ") + QString("Offline license: no server is involved, and it cannot be blocked.");
			if (rec && !rec->hardwareId.isEmpty() && v.level != Verdict::crit && hardwareId.isEmpty())
				v.note += " It is bound to " + rec->hardwareId.left(12) + "...; other machines get \"wrong machine\".";
		}
		if (online && !snap)
			v.note += (v.note.isEmpty() ? "" : " ") + QString("The server was not read: this verdict uses the project's notes. Refresh the online view for the live answer.");
		return v;
	}

	QList<SupportHit> diagnosticsHits(const ProjectDocument& doc, const ServerSnapshot* snap, const QString& text, int limit)
	{
		QList<SupportHit> out;
		QSet<QString> seen;
		for (const SupportHit& h : supportLookup(doc, snap, text))
			if (!seen.contains(h.hash) && out.size() < limit)
			{
				seen.insert(h.hash);
				out.append(h);
			}
		const SearchResult r = searchProject(doc, text);
		for (const QString& hash : r.licenseHashes)
			if (!seen.contains(hash) && out.size() < limit)
			{
				seen.insert(hash);
				SupportHit h;
				h.hash = hash;
				h.reason = "customer or key";
				out.append(h);
			}
		return out;
	}
}

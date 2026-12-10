#include "OnlineOps.h"

#include "ProjectOps.h"

#include "LicenseManager.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>

namespace LicenseTool
{
	namespace
	{
		const int kMaxSeats = 1000000;

		bool fail(QString* error, const QString& message)
		{
			if (error)
				*error = message;
			return false;
		}

		OnlineCall refuse(const QString& message)
		{
			OnlineCall c;
			c.error = message;
			return c;
		}

		OnlineCall accept(const QString& command, const QStringList& options)
		{
			// the whole command line (node, script, --instance, --json) must fit the Windows limit
			if (ServerAdmin::commandLineLength(options) > 30000)
				return refuse("The command line would be too long (the Windows limit is about 32,000 characters). Use fewer or shorter properties.");
			OnlineCall c;
			c.ok = true;
			c.command = command;
			c.options = options;
			return c;
		}

		bool isHex64(const QString& s)
		{
			static const QRegularExpression re(QRegularExpression::anchoredPattern("[0-9a-f]{64}"));
			return re.match(s).hasMatch();
		}

		QString sha256Hex(const QString& text)
		{
			return QString::fromLatin1(QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha256).toHex());
		}

		int recordIndex(const ProjectDocument& doc, const QString& hash)
		{
			for (int i = 0; i < doc.licenses.size(); ++i)
				if (doc.licenses[i].hash == hash)
					return i;
			return -1;
		}

		// "YYYY-MM-DD[THH:MM:SS]" -> sortable normalized text, "" when invalid
		QString normDate(const QString& t)
		{
			static const QRegularExpression re(QRegularExpression::anchoredPattern("([0-9]{4})-([0-9]{2})-([0-9]{2})(?:[T ]([0-9]{2}):([0-9]{2}):([0-9]{2}))?"));
			const QRegularExpressionMatch m = re.match(t);
			if (!m.hasMatch())
				return QString();
			const int y = m.captured(1).toInt();
			if (y < 1970 || !QDate(y, m.captured(2).toInt(), m.captured(3).toInt()).isValid())
				return QString();
			const int h = m.captured(4).toInt(), mi = m.captured(5).toInt(), s = m.captured(6).toInt();
			if (h > 23 || mi > 59 || s > 59)
				return QString();
			return QString("%1T%2:%3:%4").arg(t.left(10), QString::number(h).rightJustified(2, '0'),
											  QString::number(mi).rightJustified(2, '0'), QString::number(s).rightJustified(2, '0'));
		}

		// Both dates checked and ordered; the texts to send (end of the day applied to a date-only end).
		bool checkValidity(const QString& from, const QString& until, QString& fromOut, QString& untilOut, QString* error)
		{
			if (!isValidServerDate(from))
				return fail(error, "The start of the validity is not a valid date (YYYY-MM-DD or YYYY-MM-DDTHH:MM:SS)");
			if (!isValidServerDate(until))
				return fail(error, "The end of the validity is not a valid date (YYYY-MM-DD or YYYY-MM-DDTHH:MM:SS)");
			fromOut = from;
			untilOut = serverEnd(until);
			if (!fromOut.isEmpty() && !untilOut.isEmpty() && normDate(fromOut) > normDate(untilOut))
				return fail(error, "The validity ends before it starts");
			return true;
		}

		QString dataJson(const QMap<QString, QString>& values)
		{
			QJsonObject o;
			for (auto it = values.begin(); it != values.end(); ++it)
				o[it.key()] = it.value();
			return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
		}

		bool intField(const QJsonObject& o, const char* key, int& out, QString* error)
		{
			const QJsonValue v = o.value(key);
			const double d = v.toDouble(-1);
			if (!v.isDouble() || d < 0 || d > 1e9 || d != double(int(d)))
				return fail(error, QString("Bad number in the server answer: %1").arg(key));
			out = int(d);
			return true;
		}

		// string, null or missing -> "" when allowOpen
		bool strField(const QJsonObject& o, const char* key, QString& out, bool allowOpen, QString* error)
		{
			const QJsonValue v = o.value(key);
			if (v.isString())
			{
				out = v.toString();
				return true;
			}
			if (allowOpen && (v.isNull() || v.isUndefined()))
			{
				out.clear();
				return true;
			}
			return fail(error, QString("Bad text in the server answer: %1").arg(key));
		}

		bool parseTables(const QJsonObject& doc, ServerSnapshot& out, bool withLicenses, QString* error, const QString& readAt)
		{
			ServerSnapshot s;
			if (withLicenses)
			{
				const QJsonValue lv = doc.value("licenses");
				if (!lv.isArray())
					return fail(error, "The server answer has no license list");
				for (const QJsonValue& v : lv.toArray())
				{
					if (!v.isObject())
						return fail(error, "Bad license entry in the server answer");
					const QJsonObject o = v.toObject();
					ServerLicense l;
					if (!strField(o, "hash", l.hash, false, error) || !isHex64(l.hash))
						return fail(error, "Bad license hash in the server answer");
					if (!intField(o, "seats", l.seats, error) || !intField(o, "inUse", l.inUse, error) ||
						!intField(o, "releases30d", l.releases30d, error) ||
						!strField(o, "validFrom", l.validFrom, true, error) || !strField(o, "validUntil", l.validUntil, true, error) ||
						!strField(o, "createdAt", l.createdAt, true, error))
						return false;
					if (!o.value("revoked").isBool())
						return fail(error, "Bad blocked flag in the server answer");
					l.revoked = o.value("revoked").toBool();
					if (!o.value("data").isObject())
						return fail(error, "Bad property data in the server answer");
					const QJsonObject d = o.value("data").toObject();
					for (auto it = d.begin(); it != d.end(); ++it)
					{
						if (!it.value().isString())
							return fail(error, "A property value in the server answer is not a text");
						l.data.insert(it.key(), it.value().toString());
					}
					s.licenses.append(l);
				}
			}
			const QJsonValue av = doc.value("activations"), rv = doc.value("releases");
			if (!av.isArray() || !rv.isArray())
				return fail(error, "The server answer has no activation or release list");
			for (const QJsonValue& v : av.toArray())
			{
				ServerActivation a;
				if (!v.isObject() || !strField(v.toObject(), "hash", a.hash, false, error) || !isHex64(a.hash) ||
					!strField(v.toObject(), "hardwareId", a.hardwareId, false, error) ||
					!strField(v.toObject(), "firstSeen", a.firstSeen, true, error) || !strField(v.toObject(), "lastSeen", a.lastSeen, true, error))
					return fail(error, "Bad activation entry in the server answer");
				s.activations.append(a);
			}
			for (const QJsonValue& v : rv.toArray())
			{
				ServerRelease r;
				if (!v.isObject() || !strField(v.toObject(), "hash", r.hash, false, error) || !isHex64(r.hash) ||
					!strField(v.toObject(), "releasedAt", r.releasedAt, true, error))
					return fail(error, "Bad release entry in the server answer");
				s.releases.append(r);
			}
			if (withLicenses && doc.contains("allowed"))
			{
				// optional part (protocol 2): [{hash, hardwareId}]
				const QJsonValue pv = doc.value("allowed");
				if (!pv.isArray())
					return fail(error, "Bad PC list in the server answer");
				s.hasAllowed = true;
				for (const QJsonValue& v : pv.toArray())
				{
					QString hash, hw;
					if (!v.isObject() || !strField(v.toObject(), "hash", hash, false, error) || !isHex64(hash) ||
						!strField(v.toObject(), "hardwareId", hw, false, error) || !isHex64(hw))
						return fail(error, "Bad PC list entry in the server answer");
					for (ServerLicense& l : s.licenses)
						if (l.hash == hash)
							l.allowed << hw;
				}
				for (ServerLicense& l : s.licenses)
					l.allowed.sort();
			}
			if (withLicenses)
			{
				out.licenses = s.licenses;
				out.hasAllowed = s.hasAllowed;
			}
			out.activations = s.activations;
			out.releases = s.releases;
			out.readAt = readAt;
			return true;
		}

		bool parseIso(const QString& t, qint64& out)
		{
			const QDateTime d = QDateTime::fromString(t, "yyyy-MM-ddTHH:mm:ss");
			if (!d.isValid())
				return false;
			QDateTime u = d;
			u.setTimeSpec(Qt::UTC);
			out = u.toSecsSinceEpoch();
			return true;
		}

		QString keysDetail(const QMap<QString, QString>& merge, const QStringList& remove)
		{
			QStringList k = merge.keys();
			for (const QString& r : remove)
				k << "-" + r;
			return k.join(", ");
		}

		void applyDataTo(LicenseRecord& rec, const QMap<QString, QString>& merge, const QStringList& remove)
		{
			for (auto it = merge.begin(); it != merge.end(); ++it)
				rec.values.insert(it.key(), it.value());
			for (const QString& r : remove)
				rec.values.remove(r);
			appendHistory(rec, "properties changed", keysDetail(merge, remove));
		}
	}

	int ServerSnapshot::indexOf(const QString& hash) const
	{
		for (int i = 0; i < licenses.size(); ++i)
			if (licenses[i].hash == hash)
				return i;
		return -1;
	}

	bool parseSnapshot(const QJsonObject& doc, ServerSnapshot& out, QString* error, const QString& readAt)
	{
		return parseTables(doc, out, true, error, readAt);
	}

	bool parseActivations(const QJsonObject& doc, ServerSnapshot& out, QString* error, const QString& readAt)
	{
		return parseTables(doc, out, false, error, readAt);
	}

	// ---- PC lists ---------------------------------------------------------------------------------------------

	PcDrift pcDrift(const LicenseRecord& record, const ServerSnapshot& snapshot)
	{
		PcDrift d;
		const int i = snapshot.indexOf(record.hash);
		if (record.pcs.isEmpty() || i < 0 || !snapshot.hasAllowed)
			return d;
		d.known = true;
		const QStringList& server = snapshot.licenses[i].allowed;
		for (const SeatPc& p : record.pcs)
			if (!server.contains(p.hardwareId))
				d.onlyLocal << p.name;
		for (const QString& hw : server)
			if (pcNameOf(record, hw).isEmpty())
				d.onlyServer << hw.left(12) + "...";
		return d;
	}

	QString pcNameOf(const LicenseRecord& record, const QString& hardwareId)
	{
		for (const SeatPc& p : record.pcs)
			if (p.hardwareId == hardwareId)
				return p.name;
		return QString();
	}

	// ---- Join ---------------------------------------------------------------------------------------------

	QList<OnlineRow> joinSnapshot(const ProjectDocument& doc, const ServerSnapshot& snapshot)
	{
		QList<OnlineRow> rows;
		QSet<QString> local;
		for (int i = 0; i < doc.licenses.size(); ++i)
		{
			const LicenseRecord& r = doc.licenses[i];
			if (r.kind != "online")
				continue;
			OnlineRow row;
			row.hash = r.hash;
			row.local = i;
			row.server = snapshot.indexOf(r.hash);
			row.link = row.server >= 0 ? LinkState::linked : LinkState::localOnly;
			rows.append(row);
			local.insert(r.hash);
		}
		for (int i = 0; i < snapshot.licenses.size(); ++i)
			if (!local.contains(snapshot.licenses[i].hash))
			{
				OnlineRow row;
				row.link = LinkState::serverOnly;
				row.hash = snapshot.licenses[i].hash;
				row.server = i;
				rows.append(row);
			}
		return rows;
	}

	ApplySummary applySnapshot(ProjectDocument& doc, const ServerSnapshot& snapshot)
	{
		ApplySummary sum;
		qint64 readAt = 0;
		if (snapshot.readAt.isEmpty() || !parseIso(snapshot.readAt, readAt))
		{
			sum.refused = true;
			return sum;
		}
		QList<OnlineRow> rows = joinSnapshot(doc, snapshot);
		QSet<QString> drop;
		for (const OnlineRow& row : rows)
		{
			if (row.link == LinkState::serverOnly)
			{
				++sum.serverOnly;
				continue;
			}
			LicenseRecord& rec = doc.licenses[row.local];
			if (row.link == LinkState::linked)
			{
				++sum.linked;
				rec.onServer = true;
				rec.blocked = snapshot.licenses[row.server].revoked;
				if (rec.pending)
				{
					rec.pending = false;
					appendHistory(rec, "confirmed on server");
					++sum.confirmedPending;
				}
			}
			else if (rec.pending)
			{
				// only a snapshot that started well after the add can say the license does not exist
				qint64 created = 0;
				if (parseIso(rec.createdAt, created) && readAt >= created + 10)
				{
					drop.insert(rec.hash);
					++sum.discardedPending;
				}
				else
					++sum.keptPending;
			}
			else
			{
				++sum.localOnly;
				rec.onServer = false;
			}
		}
		for (int i = doc.licenses.size() - 1; i >= 0; --i)
			if (drop.contains(doc.licenses[i].hash))
				doc.licenses.removeAt(i);
		return sum;
	}

	// ---- Call builders ------------------------------------------------------------------------------------

	bool isValidServerDate(const QString& text)
	{
		return text.isEmpty() || !normDate(text).isEmpty();
	}

	QString serverEnd(const QString& until)
	{
		static const QRegularExpression dateOnly(QRegularExpression::anchoredPattern("[0-9]{4}-[0-9]{2}-[0-9]{2}"));
		return dateOnly.match(until).hasMatch() ? until + "T23:59:59" : until;
	}

	QString normalizeInstanceName(const QString& text)
	{
		static const QRegularExpression other("[^a-z0-9]+");
		QString n = text.toLower().replace(other, "-");
		while (n.startsWith('-'))
			n.remove(0, 1);
		n = n.left(54);
		while (n.endsWith('-'))
			n.chop(1);
		return n;
	}

	QString instanceNameFor(const ProjectDocument& doc)
	{
		const QString n = normalizeInstanceName(doc.serverInstance);
		return !n.isEmpty() ? n : normalizeInstanceName(doc.name);
	}

	bool isScriptsFolder(const QString& dir)
	{
		if (dir.isEmpty() || !QFileInfo(dir).isAbsolute())
			return false;
		return QFileInfo(dir + "/scripts/license.mjs").isFile() && QFileInfo(dir + "/scripts/setup.mjs").isFile() &&
			   QFileInfo(dir + "/scripts/backup.mjs").isFile() &&
			   QFileInfo(dir + "/package.json").isFile();
	}

	QString pcProtocolRefusal(const ProjectDocument& doc)
	{
		return doc.serverProtocol >= 2 ? QString() : QString("Redeploy the server first: an older server ignores PC lists.");
	}

	namespace
	{
		// 1..250 PCs with valid names and distinct online hardware ids; "" when fine.
		QString checkPcs(const QList<SeatPc>& pcs)
		{
			if (pcs.isEmpty() || pcs.size() > kMaxSeatPcs)
				return QString("A license holds 1 to %1 PCs").arg(kMaxSeatPcs);
			QSet<QString> ids, names;
			for (const SeatPc& p : pcs)
			{
				if (!isHex64(p.hardwareId) || p.name.isEmpty() || p.name.size() > 64 || p.name != p.name.trimmed())
					return "Bad PC entry: " + p.name.left(40);
				if (ids.contains(p.hardwareId) || names.contains(p.name.toLower()))
					return "A PC appears twice: " + p.name.left(40);
				ids.insert(p.hardwareId);
				names.insert(p.name.toLower());
			}
			return QString();
		}

		QString idList(const QList<SeatPc>& pcs)
		{
			QStringList ids;
			for (const SeatPc& p : pcs)
				ids << p.hardwareId;
			return ids.join(",");
		}
	}

	OnlineCall callSnapshot()
	{
		return accept("snapshot", {});
	}

	OnlineCall callActivations(const QString& hash)
	{
		if (!isHex64(hash))
			return refuse("Bad license hash");
		return accept("activations", { "--hash", hash });
	}

	OnlineCall callAdd(const ProjectDocument& doc, const OnlineIssue& issue)
	{
		QString err, from, until;
		const bool listed = !issue.pcs.isEmpty();
		if (listed)
		{
			if (!(err = pcProtocolRefusal(doc)).isEmpty() || !(err = checkPcs(issue.pcs)).isEmpty())
				return refuse(err);
		}
		else if (issue.seats < 1 || issue.seats > kMaxSeats)
			return refuse("The seat count must be at least 1");
		if (!checkValidity(issue.validFrom, issue.validUntil, from, until, &err))
			return refuse(err);
		if (issue.values.size() > kMaxProperties)
			return refuse("At most 64 properties per license");
		if (!validateValues(doc, issue.values, &err))
			return refuse(err);
		QStringList o = listed ? QStringList{ "--allow", idList(issue.pcs) } : QStringList{ "--seats", QString::number(issue.seats) };
		if (!from.isEmpty())
			o << "--from" << from;
		if (!until.isEmpty())
			o << "--until" << until;
		const QMap<QString, QString> values = enabledValues(doc, issue.values);
		if (!values.isEmpty())
			o << "--data" << dataJson(values);
		return accept("add", o);
	}

	OnlineCall callRestore(const LicenseRecord& record, int serverProtocol)
	{
		if (record.kind != "online" || !isHex64(record.hash))
			return refuse("Only an online license with a hash can be restored");
		QString err, from, until;
		const bool listed = !record.pcs.isEmpty();
		if (listed && serverProtocol < 2)
			return refuse("Redeploy the server first: an older server ignores PC lists.");
		if (listed && !(err = checkPcs(record.pcs)).isEmpty())
			return refuse(err);
		if (!listed && (record.seats < 1 || record.seats > kMaxSeats))
			return refuse("The seat count must be at least 1");
		if (!checkValidity(record.validFrom, record.validUntil, from, until, &err))
			return refuse(err);
		if (record.values.size() > kMaxProperties)
			return refuse("At most 64 properties per license");
		for (auto it = record.values.begin(); it != record.values.end(); ++it)
			if (isReservedPropertyKey(it.key()) || !isValidPropertyKey(it.key()) || it.value().size() > kMaxTextValue)
				return refuse("Bad property in the record: " + it.key().left(40));
		QStringList o = listed ? QStringList{ "--hash", record.hash, "--allow", idList(record.pcs) }
							   : QStringList{ "--hash", record.hash, "--seats", QString::number(record.seats) };
		if (!from.isEmpty())
			o << "--from" << from;
		if (!until.isEmpty())
			o << "--until" << until;
		if (!record.values.isEmpty())
			o << "--data" << dataJson(record.values);
		return accept("add", o);
	}

	OnlineCall callBlock(const QString& hash, bool block)
	{
		if (!isHex64(hash))
			return refuse("Bad license hash");
		return accept(block ? "revoke" : "unrevoke", { "--hash", hash });
	}

	OnlineCall callSeats(const QString& hash, int seats, const LicenseRecord* record)
	{
		if (!isHex64(hash))
			return refuse("Bad license hash");
		if (record && !record->pcs.isEmpty())
			return refuse("The seats of this license are its PCs: change the PC list instead.");
		if (seats < 1 || seats > kMaxSeats)
			return refuse("The seat count must be at least 1");
		return accept("seats", { "--hash", hash, "--seats", QString::number(seats) });
	}

	OnlineCall callAllow(const ProjectDocument& doc, const QString& hash, const QList<SeatPc>& pcs)
	{
		if (!isHex64(hash))
			return refuse("Bad license hash");
		QString err = pcProtocolRefusal(doc);
		if (err.isEmpty())
			err = checkPcs(pcs);
		if (!err.isEmpty())
			return refuse(err);
		return accept("allow", { "--hash", hash, "--set", idList(pcs) });
	}

	OnlineCall callValidity(const QString& hash, const QString& from, const QString& until)
	{
		QString err, f, u;
		if (!isHex64(hash))
			return refuse("Bad license hash");
		if (!checkValidity(from, until, f, u, &err))
			return refuse(err);
		return accept("validity", { "--hash", hash, "--from", f, "--until", u });   // empty value = open
	}

	OnlineCall callData(const ProjectDocument& doc, const QString& hash, const QMap<QString, QString>& merge, const QStringList& remove)
	{
		QString err;
		if (!hash.isEmpty() && !isHex64(hash))
			return refuse("Bad license hash");
		if (merge.isEmpty() && remove.isEmpty())
			return refuse("Nothing to change");
		if (merge.size() + remove.size() > kMaxProperties)
			return refuse("At most 64 properties per call");
		if (!validateValues(doc, merge, &err))
			return refuse(err);
		for (const QString& k : remove)
		{
			if (isReservedPropertyKey(k))
				return refuse("The prefix 'lm.' is reserved");
			if (!isValidPropertyKey(k))
				return refuse("Bad property key: " + k.left(40));
			if (merge.contains(k))
				return refuse("A property cannot be set and removed in one call: " + k);
		}
		QStringList o = hash.isEmpty() ? QStringList{ "--all" } : QStringList{ "--hash", hash };
		if (!merge.isEmpty())
			o << "--merge" << dataJson(merge);
		if (!remove.isEmpty())
			o << "--remove" << remove.join(",");
		return accept("data", o);
	}

	OnlineCall callFree(const QString& hash, const QString& hardwareId)
	{
		if (!isHex64(hash))
			return refuse("Bad license hash");
		if (!hardwareId.isEmpty() && !isHex64(hardwareId))
			return refuse("Bad hardware id");
		return accept("free", hardwareId.isEmpty() ? QStringList{ "--hash", hash, "--all" } : QStringList{ "--hash", hash, "--hardware", hardwareId });
	}

	OnlineCall callDelete(const QString& hash)
	{
		if (!isHex64(hash))
			return refuse("Bad license hash");
		return accept("delete", { "--hash", hash });
	}

	// ---- Applying results ---------------------------------------------------------------------------------

	AddOutcome applyAdd(ProjectDocument& doc, const OnlineIssue& issue, const ScriptResult& result)
	{
		AddOutcome out;
		static const QRegularExpression idRe(QRegularExpression::anchoredPattern("[A-Za-z0-9_-]{1,128}"));
		QString id, hash;
		bool pending = false;
		if (result.ok())
		{
			id = result.doc.value("id").toString();
			hash = result.doc.value("hash").toString();
		}
		else if (!result.failedId.isEmpty())
		{
			id = result.failedId;
			hash = result.failedHash;
			pending = true;
			out.error = result.message;
		}
		else
		{
			out.error = result.message;
			return out;
		}
		if (!idRe.match(id).hasMatch() || !isHex64(hash) || sha256Hex(id) != hash)
		{
			out.pending = false;
			out.error = "The server answer does not hold a consistent license id and hash";
			return out;
		}
		if (recordIndex(doc, hash) >= 0)
		{
			out.error = "A license with this hash exists in the project";
			out.hash = hash;
			out.licenseId = id;   // the caller must not lose it
			return out;
		}
		QString err, from, until;
		if (!checkValidity(issue.validFrom, issue.validUntil, from, until, &err))
		{
			from = issue.validFrom;   // callAdd checked this before the call; the license exists now, so store it as given
			until = serverEnd(issue.validUntil);
		}
		LicenseRecord rec;
		rec.hash = hash;
		rec.licenseId = id;
		rec.kind = "online";
		rec.customerId = issue.customerId;
		rec.templateName = issue.templateName;
		rec.values = enabledValues(doc, issue.values);
		rec.seats = issue.pcs.isEmpty() ? issue.seats : static_cast<int>(issue.pcs.size());
		rec.pcs = issue.pcs;
		rec.validFrom = from;
		rec.validUntil = until;
		rec.onServer = !pending;
		rec.pending = pending;
		rec.createdAt = currentIsoUtc();
		appendHistory(rec, pending ? "created (not confirmed)" : "created", issue.templateName);
		doc.licenses.append(rec);
		out.ok = !pending;
		out.pending = pending;
		out.hash = hash;
		return out;
	}

	bool applyBlock(ProjectDocument& doc, const QString& hash, bool blocked)
	{
		const int i = recordIndex(doc, hash);
		if (i < 0)
			return false;
		doc.licenses[i].blocked = blocked;
		appendHistory(doc.licenses[i], blocked ? "blocked" : "unblocked");
		return true;
	}

	bool applySeats(ProjectDocument& doc, const QString& hash, int seats)
	{
		const int i = recordIndex(doc, hash);
		if (i < 0)
			return false;
		LicenseRecord& r = doc.licenses[i];
		appendHistory(r, "seats changed", QString("%1 -> %2").arg(r.seats).arg(seats));
		r.seats = seats;
		return true;
	}

	bool applyAllow(ProjectDocument& doc, const QString& hash, const QList<SeatPc>& pcs, int freed)
	{
		const int i = recordIndex(doc, hash);
		if (i < 0)
			return false;
		LicenseRecord& r = doc.licenses[i];
		QStringList added, removed;
		for (const SeatPc& p : pcs)
			if (pcNameOf(r, p.hardwareId).isEmpty())
				added << p.name;
		for (const SeatPc& p : r.pcs)
		{
			bool kept = false;
			for (const SeatPc& q : pcs)
				kept = kept || q.hardwareId == p.hardwareId;
			if (!kept)
				removed << p.name;
		}
		r.pcs = pcs;
		r.seats = static_cast<int>(pcs.size());
		QStringList parts;
		if (!added.isEmpty())
			parts << "added " + added.join(", ");
		if (!removed.isEmpty())
			parts << "removed " + removed.join(", ");
		parts << QString("%1 seat(s) freed").arg(freed);
		appendHistory(r, "PC list changed", parts.join("; "));
		return true;
	}

	bool applyValidity(ProjectDocument& doc, const QString& hash, const QString& from, const QString& until)
	{
		const int i = recordIndex(doc, hash);
		if (i < 0)
			return false;
		LicenseRecord& r = doc.licenses[i];
		const QString u = serverEnd(until);
		appendHistory(r, "validity changed", QString("%1 - %2 -> %3 - %4").arg(r.validFrom, r.validUntil, from, u));
		r.validFrom = from;
		r.validUntil = u;
		return true;
	}

	bool applyData(ProjectDocument& doc, const QString& hash, const QMap<QString, QString>& merge, const QStringList& remove)
	{
		const int i = recordIndex(doc, hash);
		if (i < 0)
			return false;
		applyDataTo(doc.licenses[i], merge, remove);
		return true;
	}

	int applyDataAll(ProjectDocument& doc, const QMap<QString, QString>& merge, const QStringList& remove)
	{
		int n = 0;
		for (LicenseRecord& r : doc.licenses)
			if (r.kind == "online" && r.onServer)
			{
				applyDataTo(r, merge, remove);
				++n;
			}
		return n;
	}

	bool applyFree(ProjectDocument& doc, const QString& hash, const QString& hardwareId, int freed)
	{
		const int i = recordIndex(doc, hash);
		if (i < 0)
			return false;
		appendHistory(doc.licenses[i], "machine freed",
					  hardwareId.isEmpty() ? QString("all machines (%1)").arg(freed) : hardwareId.left(12));
		return true;
	}

	bool applyRestore(ProjectDocument& doc, const QString& hash)
	{
		const int i = recordIndex(doc, hash);
		if (i < 0)
			return false;
		doc.licenses[i].onServer = true;
		doc.licenses[i].pending = false;
		appendHistory(doc.licenses[i], "restored to server");
		return true;
	}

	bool applyDelete(ProjectDocument& doc, const QString& hash)
	{
		const int i = recordIndex(doc, hash);
		if (i < 0)
			return false;
		doc.licenses.removeAt(i);
		return true;
	}

	bool assignServerOnly(ProjectDocument& doc, const ServerLicense& row, const QString& customerId, QString* error)
	{
		if (!isHex64(row.hash))
			return fail(error, "Bad license hash");
		if (recordIndex(doc, row.hash) >= 0)
			return fail(error, "The project already has a record of this license");
		QString who = "unassigned";
		if (!customerId.isEmpty())
		{
			const Customer* c = nullptr;
			for (const Customer& x : doc.customers)
				if (x.id == customerId)
					c = &x;
			if (!c)
				return fail(error, "No such customer");
			who = c->name.isEmpty() ? c->company : c->name;
		}
		LicenseRecord rec;
		rec.hash = row.hash;
		rec.kind = "online";
		rec.customerId = customerId;
		rec.values = row.data;
		rec.seats = row.seats;
		for (const QString& hw : row.allowed)   // a list on the server: the record gets it, named by the id
			rec.pcs.append({ "PC " + hw.left(12), hw });
		rec.validFrom = row.validFrom;
		rec.validUntil = row.validUntil;
		rec.blocked = row.revoked;
		rec.onServer = true;
		rec.createdAt = currentIsoUtc();
		appendHistory(rec, "created", "assigned from the server, license id unknown");
		appendHistory(rec, "assigned", who);
		doc.licenses.append(rec);
		return true;
	}

	// ---- Support lookup -----------------------------------------------------------------------------------

	QList<SupportHit> supportLookup(const ProjectDocument& doc, const ServerSnapshot* snapshot, const QString& textIn)
	{
		QList<SupportHit> hits;
		const QString text = textIn.trimmed();
		if (text.isEmpty())
			return hits;
		QSet<QString> seen;
		auto add = [&](const QString& hash, const QString& reason, const QString& hw = QString()) {
			const QString k = hash + "|" + reason + "|" + hw;
			if (seen.contains(k))
				return;
			seen.insert(k);
			hits.append({ hash, reason, hw });
		};
		auto known = [&](const QString& hash) { return recordIndex(doc, hash) >= 0 || (snapshot && snapshot->indexOf(hash) >= 0); };
		static const QRegularExpression hexRe(QRegularExpression::anchoredPattern("[0-9a-f]{8,64}"));

		// product key
		const std::string stdText = text.toStdString();
		if (LicenseManager::License::isProductKey(stdText))
		{
			const QString hash = sha256Hex(QString::fromStdString(LicenseManager::License::normalizeLicenseId(stdText)));
			if (known(hash))
				add(hash, "product key");
		}
		// request code or bare hardware id
		std::string hw, key;
		QString exactHw;
		if (LicenseManager::HardwareId::parseLicenseRequest(stdText, hw, key))
			exactHw = QString::fromStdString(hw);
		wipeStd(key);
		const QString lower = text.toLower();
		const bool isHex = hexRe.match(lower).hasMatch();
		const QString hwReason = text.startsWith("LMREQ") ? "request code" : "hardware id";

		auto byHardware = [&](const QString& prefix, const QString& reason) {
			if (snapshot)
				for (const ServerActivation& a : snapshot->activations)
					if (a.hardwareId.startsWith(prefix))
						add(a.hash, reason, a.hardwareId);
			for (const LicenseRecord& r : doc.licenses)
				if (!r.hardwareId.isEmpty() && r.hardwareId.startsWith(prefix))
					add(r.hash, reason, r.hardwareId);
		};
		if (!exactHw.isEmpty())
			byHardware(exactHw, hwReason);
		if (isHex)
		{
			for (const LicenseRecord& r : doc.licenses)
				if (r.hash.startsWith(lower))
					add(r.hash, "hash prefix");
			if (snapshot)
				for (const ServerLicense& l : snapshot->licenses)
					if (l.hash.startsWith(lower))
						add(l.hash, "hash prefix");
			if (lower != exactHw)
				byHardware(lower, "hardware id");
		}
		return hits;
	}
}

#include "LogAnalysis.h"

#include <QHash>
#include <algorithm>

namespace LicenseTool
{
	namespace
	{
		const qint64 kDay = 86400;

		struct Event { const LogRow* row; qint64 day, sec; };
		struct Hop { QString releasedHw; bool pending = false; QList<qint64> days; QStringList pcs; };
		struct Refusals { QMap<QString, int> pcs; };
		struct Still { qint64 first = 0, last = 0; bool any = false; QStringList pcs; };
		struct Burst { qint64 first = 0, last = 0, maxDay = 0; int max = 0; QString hash; };

		QString dayText(qint64 julian) { return QDate::fromJulianDay(julian).toString(Qt::ISODate); }
		bool refusedForSeat(const QString& r) { return r == "no_seats" || r == "not_listed"; }

		void add(QList<Finding>& out, FindingKind kind, Severity sev, const QString& hash, QStringList pcs, qint64 from, qint64 to, const QString& text)
		{
			pcs.removeDuplicates();
			out.append({kind, sev, hash, pcs, dayText(from), dayText(to), text});
		}

		int digit2(const QString& s, int i) { return s.at(i).digitValue() * 10 + s.at(i + 1).digitValue(); }
	}

	int LicenseStats::distinctPcs() const
	{
		int n = 0;
		for (const PcActivity& p : pcs)
			n += p.lastLease >= fromDay;
		return n;
	}

	QList<DayBucket> makeBuckets(const QDate& first, const QDate& last, bool weekly)
	{
		const int step = weekly ? 7 : 1;
		const int count = int((first.daysTo(last) + step) / step);   // ceil(days / step)
		QList<DayBucket> out;
		for (int i = 0; i < count; ++i)
		{
			DayBucket b;
			b.start = last.addDays(-(step * (count - i) - 1));
			b.days = step;
			out.append(b);
		}
		return out;
	}

	LogAnalysis analyzeLog(const QList<LogRow>& rows, const AnalysisInput& in)
	{
		LogAnalysis a;
		const int maxReleases = in.maxReleases > 0 ? in.maxReleases : kDefaultMaxReleases;

		// Parse every time once (consecutive rows mostly share the day) and bring the rows into time order: the ids can be out of order.
		QVector<Event> ev;
		ev.reserve(rows.size());
		QString cacheKey;
		qint64 cacheDay = 0;
		for (const LogRow& r : rows)
		{
			if (r.at.size() < 10)
				continue;
			const QStringView k = QStringView(r.at).left(10);
			if (k != cacheKey)
			{
				cacheKey = k.toString();
				const QDate d = QDate::fromString(cacheKey, Qt::ISODate);
				cacheDay = d.isValid() ? d.toJulianDay() : 0;
			}
			if (cacheDay == 0)
				continue;
			const qint64 tod = r.at.size() >= 19 ? digit2(r.at, 11) * 3600 + digit2(r.at, 14) * 60 + digit2(r.at, 17) : 0;
			ev.append({&r, cacheDay, cacheDay * kDay + tod});
		}
		if (ev.isEmpty())
			return a;
		if (!std::is_sorted(ev.begin(), ev.end(), [](const Event& x, const Event& y) { return x.sec < y.sec; }))
			std::stable_sort(ev.begin(), ev.end(), [](const Event& x, const Event& y) { return x.sec < y.sec; });

		const qint64 asOf = ev.last().day, asOfSec = ev.last().sec;
		const qint64 firstDay = in.rangeDays > 0 ? asOf - in.rangeDays + 1 : ev.first().day;
		const qint64 windowFrom = asOf - kLogWindowDays + 1;
		const qint64 detFrom = qMin(firstDay, windowFrom);
		a.first = QDate::fromJulianDay(firstDay);
		a.last = QDate::fromJulianDay(asOf);
		const int nDays = int(asOf - firstDay + 1);
		a.weekly = nDays > kWeeklyAboveDays;
		a.timeline = makeBuckets(a.first, a.last, a.weekly);
		const int step = a.weekly ? 7 : 1;

		QMap<QString, PcActivity> allPcs;                // hash + '|' + hardware id: every license, for the detectors
		QMap<QString, int> pcCount;                      // license -> entries in allPcs
		QMap<QString, Refusals> refused30;               // license -> PC -> refusals (no_seats / not_listed) in the window
		QMap<QString, Hop> hops;
		QMap<QString, Still> still;
		QHash<QString, QStringList> guessed;             // hw -> up to kGuessHashes different unknown hashes
		QMap<QString, QPair<qint64, qint64>> guessSpan;
		QMap<QString, Burst> flood, bad;                 // by hardware id ("" in `bad` = requests without one)
		// Per-day counters: the rows are in time order, so only the current day is kept.
		qint64 curDay = 0;
		QHash<QString, int> perPcToday, badToday;
		int unknownToday = 0;
		Burst unknownBurst;

		for (const Event& e : ev)
		{
			const LogRow& r = *e.row;
			const qint64 day = e.day, t = e.sec;
			if (day < detFrom)
				continue;
			const bool ok = r.result == "ok";
			const bool inWindow = day >= windowFrom;
			if (day != curDay)
			{
				curDay = day;
				perPcToday.clear();
				badToday.clear();
				unknownToday = 0;
			}

			const QString shownHash = in.foldUnknown ? foldHash(r.hash, in.known) : r.hash;
			if (day >= firstDay && (in.onlyHash.isEmpty() || shownHash == in.onlyHash))
			{
				const int bi = a.timeline.size() - 1 - int((asOf - day) / step);
				if (bi >= 0 && bi < a.timeline.size())
					(ok ? a.timeline[bi].ok : a.timeline[bi].refused)++;
				LicenseStats& s = a.licenses[shownHash];
				if (s.perDay.isEmpty())
				{
					s.hash = shownHash;
					s.seats = in.seats.value(shownHash);
					s.fromDay = firstDay;
					s.perDay.fill(0, nDays);
				}
				s.requests++;
				(ok ? s.ok : s.refused)++;
				if (r.at > s.lastAt)
					s.lastAt = r.at;
				s.perDay[int(day - firstDay)]++;
			}

			if (r.result == "bad_request" && ++badToday[r.hardwareId] > kBadRequestPerDay)
			{
				Burst& b = bad[r.hardwareId];
				if (b.first == 0) b.first = day;
				b.last = day;
			}
			if (!r.hash.isEmpty() && (r.result == "revoked" || r.result == "expired"))
			{
				Still& s = still[r.hash];
				if (!s.any) { s.any = true; s.first = day; }
				s.last = day;
				if (!r.hardwareId.isEmpty() && s.pcs.size() < 50) s.pcs << r.hardwareId;
			}
			if (r.result == "unknown_license" && ++unknownToday > kUnknownLicensePerDay)
			{
				if (unknownBurst.first == 0) unknownBurst.first = day;
				unknownBurst.last = day;
				if (unknownToday > unknownBurst.max) { unknownBurst.max = unknownToday; unknownBurst.maxDay = day; }
			}
			if (r.hardwareId.isEmpty())
				continue;   // without a hardware id nothing can be attributed to a PC

			if (r.result == "unknown_license")
			{
				if (!r.hash.isEmpty() && (guessed.contains(r.hardwareId) || guessed.size() < kMaxGuessPcs))
				{
					QStringList& g = guessed[r.hardwareId];
					if (g.size() < kGuessHashes && !g.contains(r.hash))
						g << r.hash;
					auto& span = guessSpan[r.hardwareId];
					if (span.first == 0) span.first = day;
					span.second = day;
				}
			}
			else
			{
				// The state of a license / PC pair exists only for licenses the server knows (an answer other than unknown_license).
				const QString key = r.hash + '|' + r.hardwareId;
				auto it = allPcs.find(key);
				if (it == allPcs.end() && (ok || pcCount[r.hash] < kMaxPcsPerLicense))
				{
					it = allPcs.insert(key, PcActivity());
					it->hardwareId = r.hardwareId;
					pcCount[r.hash]++;
				}
				if (it != allPcs.end())
				{
					PcActivity& pc = *it;
					pc.lastActive = qMax(pc.lastActive, day);
					if (!ok)
						pc.refusedDays.insert(day);
					if (r.endpoint == "lease" && ok)
					{
						const bool covered = !pc.coverage.isEmpty() && pc.coverage.last().second > t;   // before the update: a new activation has none
						pc.leaseDays.insert(day);
						pc.lastLease = qMax(pc.lastLease, day);
						pc.released = false;
						if (!pc.coverage.isEmpty() && pc.coverage.last().second >= t)
							pc.coverage.last().second = qMax(pc.coverage.last().second, t + in.leaseDays * kDay);
						else
							pc.coverage.append({t, t + in.leaseDays * kDay});
						pc.lastActive = qMax(pc.lastActive, (pc.coverage.last().second) / kDay);
						Hop& h = hops[r.hash];
						if (h.pending && h.releasedHw != r.hardwareId && !covered)
						{
							if (inWindow) { h.days.append(day); h.pcs << h.releasedHw << r.hardwareId; }
							h.pending = false;
						}
					}
					else if (r.endpoint == "release" && ok)
					{
						pc.released = true;
						if (!pc.coverage.isEmpty() && pc.coverage.last().first <= t && pc.coverage.last().second > t)
							pc.coverage.last().second = t;
						Hop& h = hops[r.hash];
						h.pending = true;
						h.releasedHw = r.hardwareId;
					}
				}
				if (!ok && inWindow && refusedForSeat(r.result))
					refused30[r.hash].pcs[r.hardwareId]++;
			}

			const int n = ++perPcToday[r.hardwareId];
			if (n > kFloodPerDay)
			{
				Burst& b = flood[r.hardwareId];
				if (b.first == 0) b.first = day;
				b.last = day;
				b.max = qMax(b.max, n);
				b.hash = in.foldUnknown ? foldHash(r.hash, in.known) : r.hash;
			}
		}
		// The PCs of each shown license for the chart: those with any activity or coverage in the range.
		for (auto it = allPcs.begin(); it != allPcs.end(); ++it)
		{
			const QString hash = it.key().left(it.key().indexOf('|'));
			const QString shownHash = in.foldUnknown ? foldHash(hash, in.known) : hash;
			auto lic = a.licenses.find(shownHash);
			if (lic != a.licenses.end() && it->lastActive >= firstDay)
				lic->pcs.insert(it->hardwareId, *it);
		}

		QList<Finding>& f = a.findings;
		// 1. More PCs than seats: PCs holding a seat (last ok request in the window was a lease, not a release).
		QMap<QString, QStringList> holding;
		for (auto it = allPcs.begin(); it != allPcs.end(); ++it)
			if (it->lastLease >= windowFrom && !it->released)
				holding[it.key().left(it.key().indexOf('|'))] << it->hardwareId;
		for (auto it = holding.begin(); it != holding.end(); ++it)
		{
			const int s = in.seats.value(it.key());
			if (s > 0 && it->size() > s)
				add(f, FindingKind::MorePcsThanSeats, it->size() > 2 * s ? Severity::Suspicion : Severity::Warning, it.key(), *it, windowFrom, asOf,
					QString("%1 different PCs hold a seat (lease in the last %2 days, not released), the license has %3 seat(s).").arg(it->size()).arg(kLogWindowDays).arg(s));
		}
		// 2. Refused from unknown PCs (never got a seat on this license).
		for (auto it = refused30.begin(); it != refused30.end(); ++it)
		{
			QStringList strangers;
			for (auto p = it->pcs.begin(); p != it->pcs.end(); ++p)
				if (allPcs.value(it.key() + '|' + p.key()).leaseDays.isEmpty())
					strangers << p.key();
			if (strangers.size() >= kUnknownPcsWarn)
				add(f, FindingKind::UnknownPcs, Severity::Warning, it.key(), strangers.mid(0, 20), windowFrom, asOf,
					QString("%1 PCs that never got a seat were refused (no_seats / not_listed) in the last %2 days: the key may be handed around.").arg(strangers.size()).arg(kLogWindowDays));
		}
		// 3. Seat hopping.
		for (auto it = hops.begin(); it != hops.end(); ++it)
			if (it->days.size() >= maxReleases)
				add(f, FindingKind::SeatHopping, it->days.size() > maxReleases ? Severity::Suspicion : Severity::Warning, it.key(), it->pcs,
					*std::min_element(it->days.begin(), it->days.end()), *std::max_element(it->days.begin(), it->days.end()),
					QString("A seat was released and taken by another PC %1 times in the last %2 days (the server allows %3 releases).").arg(it->days.size()).arg(kLogWindowDays).arg(maxReleases));
		// 4. Overlapping use: more PCs with lease coverage at one moment than seats (coverage up to the newest row).
		QMap<QString, QMap<qint64, int>> deltas;
		QMap<QString, QStringList> coverPcs;
		for (auto it = allPcs.begin(); it != allPcs.end(); ++it)
		{
			const QString hash = it.key().left(it.key().indexOf('|'));
			if (in.seats.value(hash) <= 0)
				continue;
			for (const auto& c : it->coverage)
			{
				if (c.first >= asOfSec)
					continue;
				deltas[hash][c.first]++;
				deltas[hash][qMin(c.second, asOfSec)]--;
			}
			coverPcs[hash] << it->hardwareId;
		}
		for (auto it = deltas.begin(); it != deltas.end(); ++it)
		{
			const int s = in.seats.value(it.key());
			int count = 0, peak = 0;
			qint64 from = 0, to = 0, prev = 0, excess = 0;
			for (auto e = it->begin(); e != it->end(); ++e)
			{
				if (count > s)
				{
					excess += e.key() - prev;
					to = e.key();
				}
				count += e.value();
				if (count > s && from == 0) from = e.key();
				peak = qMax(peak, count);
				prev = e.key();
			}
			if (excess > 0)
			{
				const double days = double(excess) / kDay;
				add(f, FindingKind::Overlap, days > kOverlapSuspicionDays ? Severity::Suspicion : Severity::Warning, it.key(), coverPcs.value(it.key()), from / kDay, to / kDay,
					QString("Up to %1 PCs held a lease at the same time, the license has %2 seat(s) (%3 day(s) over the limit).").arg(peak).arg(s).arg(days, 0, 'f', 1));
			}
		}
		// 5. Request flood from one PC.
		for (auto it = flood.begin(); it != flood.end(); ++it)
			add(f, FindingKind::Flood, it->max > 4 * kFloodPerDay ? Severity::Suspicion : Severity::Warning, it->hash, {it.key()}, it->first, it->last,
				QString("One PC sent up to %1 requests in a day (more than %2): a script, tampering or clock games.").arg(it->max).arg(kFloodPerDay));
		for (auto it = bad.begin(); it != bad.end(); ++it)
			add(f, FindingKind::KeyGuessing, Severity::Warning, QString(), it.key().isEmpty() ? QStringList() : QStringList{it.key()}, it->first, it->last,
				QString("More than %1 bad_request answers per day from %2 (a script or a broken client).").arg(kBadRequestPerDay).arg(it.key().isEmpty() ? QString("clients without a hardware id") : QString("one PC")));
		if (unknownBurst.max > 0)
			add(f, FindingKind::KeyGuessing, Severity::Warning, QString(), QStringList(), unknownBurst.first, unknownBurst.last,
				QString("%1 requests with unknown license keys on %2 (more than %3 a day over all PCs): somebody is trying keys.").arg(unknownBurst.max).arg(dayText(unknownBurst.maxDay)).arg(kUnknownLicensePerDay));
		// 6. Revoked / expired licenses still being tried.
		for (auto it = still.begin(); it != still.end(); ++it)
			if (it->last - it->first > kStillTryingDays)
				add(f, FindingKind::StillTrying, Severity::Warning, it.key(), it->pcs, it->first, it->last,
					QString("Requests for a revoked or expired license continue %1 days after the first refusal.").arg(it->last - it->first));
		// 7. Key guessing.
		for (auto it = guessed.begin(); it != guessed.end(); ++it)
			if (it->size() >= kGuessHashes)
				add(f, FindingKind::KeyGuessing, Severity::Suspicion, QString(), {it.key()}, guessSpan.value(it.key()).first, guessSpan.value(it.key()).second,
					QString("One PC asked for at least %1 different license keys that do not exist (unknown_license): guessing.").arg(it->size()));

		std::stable_sort(f.begin(), f.end(), [](const Finding& x, const Finding& y) { return x.severity > y.severity; });
		return a;
	}
}

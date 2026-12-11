#pragma once
// Analysis of the request log (LM-63): per-day buckets, per-license statistics, PC activity spans and the abuse detectors.
// Qt Core only (no widgets), so it is unit-tested. One pass over the rows; the page calls it once per data / range change.

#include "RequestLog.h"

#include <QDate>
#include <QList>
#include <QMap>
#include <QPair>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

namespace LicenseTool
{
	// ponytail: thresholds are fixed constants (spec of LM-63); make them project settings only if a vendor needs other values.
	const int kLogWindowDays = 30;          // "within 30 days" of the newest row; the detectors always look at least this far back, whatever range is shown
	const int kUnknownPcsWarn = 3;          // refused (no_seats / not_listed) hardware ids that never got a seat: Warning at this many
	// Seat hopping (release, then a new PC activates) is capped by the server at maxReleasesPer30Days: that many hops in 30 days is a Warning,
	// more can only happen through an admin's unlogged "free seats" or a raised limit: Suspicion.
	const int kDefaultMaxReleases = 3;
	const int kOverlapSuspicionDays = 7;    // days with more covered PCs than seats before the finding becomes a Suspicion
	const int kFloodPerDay = 50;            // requests per day from one hardware id; more is a Warning, more than 4x that a Suspicion
	const int kStillTryingDays = 7;         // revoked / expired requests continuing longer than this after the first one
	const int kGuessHashes = 3;             // unknown_license answers for this many different hashes from one hardware id
	const int kBadRequestPerDay = 20;       // bad_request answers per day from one hardware id (or all without one)
	const int kUnknownLicensePerDay = 20;   // unknown_license answers per day over all PCs and hashes (an attacker varying both); more is a Warning
	const int kMaxGuessPcs = 5000;          // ponytail: hardware ids tracked for key guessing; further ones only count in the daily total above
	const int kWeeklyAboveDays = 180;       // ranges longer than this are drawn in week buckets
	const int kMaxPcsPerLicense = 500;      // ponytail: PCs that were only refused are not tracked per PC beyond this many per license (a flood of random hardware ids)
	const QString kUnknownLicenses = QStringLiteral("?");   // table / filter / timeline entry for every hash neither the project nor the server knows

	enum class Severity { Warning, Suspicion };
	enum class FindingKind { MorePcsThanSeats, UnknownPcs, SeatHopping, Overlap, Flood, StillTrying, KeyGuessing };

	struct Finding
	{
		FindingKind kind = FindingKind::MorePcsThanSeats;
		Severity severity = Severity::Warning;
		QString hash;              // "" = not tied to one license (key guessing, flood)
		QStringList hardwareIds;
		QString from, to;          // YYYY-MM-DD
		QString text;
	};

	struct DayBucket
	{
		QDate start;
		int days = 1;       // 1 or 7
		int ok = 0, refused = 0;
	};

	// What one PC did with one license. Days are QDate::toJulianDay, coverage is in seconds (julian day * 86400 + time of day).
	struct PcActivity
	{
		QString hardwareId;
		QSet<qint64> leaseDays;                 // days with an ok lease
		QSet<qint64> refusedDays;
		QList<QPair<qint64, qint64>> coverage;  // [from, to] second a lease holds the seat (lease + leaseDays; an ok release ends it)
		qint64 lastLease = 0, lastActive = 0;   // last lease day / last day of any activity or coverage
		bool released = false;                  // the last ok request was a release
	};

	struct LicenseStats
	{
		QString hash;
		int requests = 0, ok = 0, refused = 0, seats = 0;   // seats 0 = unknown
		QString lastAt;
		QVector<int> perDay;                    // requests per day of the range (index = day - range first day)
		QMap<QString, PcActivity> pcs;          // by hardware id: the PCs active in the range
		qint64 fromDay = 0;                     // first day of the range
		int distinctPcs() const;                // PCs with an ok lease in the range
	};

	struct LogAnalysis
	{
		QDate first, last;                      // the range shown: newest row's day back rangeDays (0 = all)
		bool weekly = false;
		QList<DayBucket> timeline;
		QMap<QString, LicenseStats> licenses;   // by license hash (kUnknownLicenses for all unknown ones)
		QList<Finding> findings;                // Suspicion first, then by license and kind
	};

	struct AnalysisInput
	{
		QMap<QString, int> seats;               // license hash -> seats (0 / missing = unknown)
		QSet<QString> known;                    // hashes of the project and the server; with foldUnknown every other hash becomes kUnknownLicenses
		bool foldUnknown = false;
		int leaseDays = 14;
		int maxReleases = kDefaultMaxReleases;  // the server's releases per 30 days
		int rangeDays = 0;                      // 0 = all rows; else the last N days up to the newest row
		QString onlyHash;                       // timeline and licenses cover this one only (a display hash); findings always cover everything
	};

	// rows: any order (sorted by time inside). Rows with an unreadable time are ignored. The detectors always see at least the last
	// kLogWindowDays days; the range only limits what timeline and licenses show.
	LogAnalysis analyzeLog(const QList<LogRow>& rows, const AnalysisInput& in);
	// The display hash of a row's license.
	inline QString foldHash(const QString& hash, const QSet<QString>& known) { return hash.isEmpty() || known.contains(hash) ? hash : kUnknownLicenses; }
	// The buckets of [first, last], counted back from last so that only the oldest week is partial.
	QList<DayBucket> makeBuckets(const QDate& first, const QDate& last, bool weekly);
}

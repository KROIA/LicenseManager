#pragma once

#include "UnitTest.h"
#include "LogAnalysis.h"
#include "AppSettingsImpl.h"
#include "LogAnalysisPage.h"
#include "OnlineAdmin.h"
#include "Session.h"
#include <QApplication>
#include <QMouseEvent>

/* Log analysis (LM-63): day / week buckets, distinct PCs, PC activity spans and every abuse detector (positive, negative, edge). */

class TST_LogAnalysis : public UnitTest::Test
{
	TEST_CLASS(TST_LogAnalysis)
public:
	TST_LogAnalysis()
		: Test("TST_LogAnalysis")
	{
		ADD_TEST(TST_LogAnalysis::buckets);
		ADD_TEST(TST_LogAnalysis::statsAndPcs);
		ADD_TEST(TST_LogAnalysis::coverage);
		ADD_TEST(TST_LogAnalysis::morePcsThanSeats);
		ADD_TEST(TST_LogAnalysis::unknownPcs);
		ADD_TEST(TST_LogAnalysis::seatHopping);
		ADD_TEST(TST_LogAnalysis::overlap);
		ADD_TEST(TST_LogAnalysis::flood);
		ADD_TEST(TST_LogAnalysis::stillTrying);
		ADD_TEST(TST_LogAnalysis::keyGuessing);
		ADD_TEST(TST_LogAnalysis::rangeKeepsDetectors);
		ADD_TEST(TST_LogAnalysis::foldAndOrder);
		ADD_TEST(TST_LogAnalysis::unknownBurst);
		ADD_TEST(TST_LogAnalysis::chartsTakeMouseMoves);
	}

private:
	using Row = LicenseTool::LogRow;
	using Kind = LicenseTool::FindingKind;
	using Sev = LicenseTool::Severity;

	static QString hash(char c) { return QString(64, c); }
	static QString pc(int n) { return QString("%1").arg(n, 64, 16, QChar('0')); }
	// Newest row of every test: 2026-12-31, so "the last 30 days" are 2026-12-02 .. 2026-12-31.
	static QDate day(int dayOfDecember) { return QDate(2026, 12, dayOfDecember); }

	struct Rows
	{
		QList<Row> list;
		void add(int d, const QString& h, const QString& hw, const QString& endpoint = "lease", const QString& result = "ok", int month = 12, int year = 2026)
		{
			list.append({ qint64(list.size() + 1), QString("%1-%2-%3T10:00:00").arg(year).arg(month, 2, 10, QChar('0')).arg(d, 2, 10, QChar('0')), h, hw, endpoint, result });
		}
		void addAt(const QString& at, const QString& h, const QString& hw, const QString& endpoint = "lease", const QString& result = "ok")
		{
			list.append({ qint64(list.size() + 1), at, h, hw, endpoint, result });
		}
		// The anchor row that fixes "now".
		const QList<Row>& done() { add(31, hash('z'), pc(9999), "status"); return list; }
	};

	static int count(const LicenseTool::LogAnalysis& a, Kind k, Sev* sev = nullptr)
	{
		int n = 0;
		for (const LicenseTool::Finding& f : a.findings)
			if (f.kind == k)
			{
				++n;
				if (sev)
					*sev = f.severity;
			}
		return n;
	}
	static LicenseTool::LogAnalysis run(const QList<Row>& rows, int seats = 0, int leaseDays = 14, int range = 0, int maxReleases = 3)
	{
		LicenseTool::AnalysisInput in;
		in.seats = {{hash('a'), seats}};
		in.leaseDays = leaseDays;
		in.rangeDays = range;
		in.maxReleases = maxReleases;
		return LicenseTool::analyzeLog(rows, in);
	}
	static qint64 sec(int dayOfDecember, int hour = 10, int minute = 0) { return day(dayOfDecember).toJulianDay() * 86400 + hour * 3600 + minute * 60; }

	TEST_FUNCTION(buckets)
	{
		TEST_START;
		Rows r;
		r.add(1, hash('a'), pc(1));
		r.add(1, hash('a'), pc(1), "lease", "no_seats");
		r.add(2, hash('a'), pc(1));
		LicenseTool::LogAnalysis a = run(r.done());   // all rows: 2026-12-01 .. 2026-12-31
		TEST_ASSERT(!a.weekly && a.timeline.size() == 31);
		TEST_ASSERT(a.timeline[0].ok == 1 && a.timeline[0].refused == 1 && a.timeline[1].ok == 1 && a.timeline[2].ok == 0);
		a = run(r.list, 0, 14, 7);   // last 7 days: the early rows fall out
		TEST_ASSERT(a.timeline.size() == 7 && a.first == day(25) && a.licenses.value(hash('a')).requests == 0);
		// Over 180 days: weeks.
		Rows w;
		w.add(1, hash('a'), pc(1), "lease", "ok", 1);
		w.add(31, hash('a'), pc(1), "lease", "ok", 12);
		a = run(w.list);
		TEST_ASSERT(a.weekly && a.timeline.size() == (QDate(2026, 1, 1).daysTo(day(31)) / 7) + 1);
		TEST_ASSERT(a.timeline.first().ok == 1 && a.timeline.last().ok + a.timeline[a.timeline.size() - 2].ok == 1);
		const QList<LicenseTool::DayBucket> wk = LicenseTool::makeBuckets(day(1), day(15), true);
		TEST_ASSERT(wk.size() == 3 && wk.last().start == day(9) && wk.last().days == 7 && LicenseTool::makeBuckets(day(1), day(1), false).size() == 1);   // counted back: the oldest week is the partial one
		TEST_ASSERT(LicenseTool::analyzeLog({}, LicenseTool::AnalysisInput()).timeline.isEmpty());
	}

	TEST_FUNCTION(statsAndPcs)
	{
		TEST_START;
		Rows r;
		r.add(1, hash('a'), pc(1));
		r.add(2, hash('a'), pc(1));
		r.add(3, hash('a'), pc(2));
		r.add(3, hash('a'), pc(3), "lease", "no_seats");   // refused: no distinct PC
		r.add(3, hash('b'), pc(4));
		LicenseTool::LogAnalysis a = run(r.done(), 2);
		const LicenseTool::LicenseStats& s = a.licenses[hash('a')];
		TEST_ASSERT(s.requests == 4 && s.ok == 3 && s.refused == 1 && s.seats == 2);
		TEST_ASSERT(s.distinctPcs() == 2 && s.pcs.size() == 3);
		TEST_ASSERT(s.perDay[0] == 1 && s.perDay[2] == 2 && s.lastAt.startsWith("2026-12-03"));
		LicenseTool::AnalysisInput only;
		only.onlyHash = hash('b');
		a = LicenseTool::analyzeLog(r.list, only);   // license filter
		TEST_ASSERT(a.licenses.size() == 1 && a.licenses.contains(hash('b')));
	}

	TEST_FUNCTION(coverage)
	{
		TEST_START;
		Rows r;
		r.add(1, hash('a'), pc(1));                       // covers 1..4 (leaseDays 3)
		r.add(3, hash('a'), pc(1));                       // extends to 6
		r.add(10, hash('a'), pc(1));                      // a new span 10..13
		r.add(11, hash('a'), pc(1), "release");           // ends it on day 11
		r.add(12, hash('a'), pc(1), "lease", "no_seats"); // refused tick
		const LicenseTool::PcActivity p = run(r.done(), 0, 3).licenses[hash('a')].pcs[pc(1)];
		TEST_ASSERT(p.coverage.size() == 2);
		TEST_ASSERT(p.coverage[0].first == sec(1) && p.coverage[0].second == sec(6));
		TEST_ASSERT(p.coverage[1].first == sec(10) && p.coverage[1].second == sec(11));
		TEST_ASSERT(p.leaseDays.size() == 3 && p.refusedDays.contains(day(12).toJulianDay()));
	}

	TEST_FUNCTION(morePcsThanSeats)
	{
		TEST_START;
		Sev sev = Sev::Warning;
		auto build = [](int pcs, int d = 10) { Rows r; for (int i = 0; i < pcs; ++i) r.add(d, hash('a'), pc(i + 1)); return r; };
		Rows two = build(2);
		TEST_ASSERT(count(run(two.done(), 2), Kind::MorePcsThanSeats) == 0);                         // = seats
		Rows three = build(3);
		TEST_ASSERT(count(run(three.done(), 2), Kind::MorePcsThanSeats, &sev) == 1 && sev == Sev::Warning);
		Rows four = build(4);
		TEST_ASSERT(count(run(four.done(), 2), Kind::MorePcsThanSeats, &sev) == 1 && sev == Sev::Warning);   // = 2x seats
		Rows five = build(5);
		TEST_ASSERT(count(run(five.done(), 2), Kind::MorePcsThanSeats, &sev) == 1 && sev == Sev::Suspicion);
		Rows moved = build(2);   // a normal seat move: the first PC released, so only one holds a seat
		moved.add(11, hash('a'), pc(1), "release");
		TEST_ASSERT(count(run(moved.done(), 1), Kind::MorePcsThanSeats) == 0);
		Rows old = build(3, 1);   // before the 30-day window
		TEST_ASSERT(count(run(old.done(), 2), Kind::MorePcsThanSeats) == 0);
		Rows noSeats = build(3);
		TEST_ASSERT(count(run(noSeats.done(), 0), Kind::MorePcsThanSeats) == 0);                     // seats unknown
	}

	TEST_FUNCTION(unknownPcs)
	{
		TEST_START;
		auto build = [](int refused) { Rows r; for (int i = 0; i < refused; ++i) r.add(10, hash('a'), pc(i + 1), "lease", i % 2 ? "no_seats" : "not_listed"); return r; };
		Rows two = build(2);
		TEST_ASSERT(count(run(two.done(), 2), Kind::UnknownPcs) == 0);
		Rows three = build(3);
		LicenseTool::LogAnalysis a = run(three.done(), 2);
		TEST_ASSERT(count(a, Kind::UnknownPcs) == 1 && a.findings[0].hardwareIds.size() == 3 && a.findings[0].severity == Sev::Warning);
		Rows known = build(3);
		known.add(11, hash('a'), pc(1));   // pc(1) got a seat at some point: not a stranger any more
		TEST_ASSERT(count(run(known.done(), 2), Kind::UnknownPcs) == 0);
		Rows other = build(3);
		other.add(10, hash('a'), pc(1), "lease", "revoked");   // other results do not count
		other.list.removeFirst();
		TEST_ASSERT(count(run(other.done(), 2), Kind::UnknownPcs) == 0);
	}

	// lease A, release A, lease B, ...: every lease after a release by another PC is one hop
	static Rows hops(int n)
	{
		Rows r;
		r.add(10, hash('a'), pc(1));
		for (int i = 0; i < n; ++i)
		{
			r.add(11 + i, hash('a'), pc(1 + i % 2), "release");
			r.add(11 + i, hash('a'), pc(2 - i % 2));
		}
		return r;
	}

	TEST_FUNCTION(seatHopping)
	{
		TEST_START;
		Sev sev = Sev::Warning;
		Rows two = hops(2);
		TEST_ASSERT(count(run(two.done(), 1), Kind::SeatHopping) == 0);   // below the release limit of 3
		Rows three = hops(3);
		TEST_ASSERT(count(run(three.done(), 1), Kind::SeatHopping, &sev) == 1 && sev == Sev::Warning);   // = limit
		Rows four = hops(4);
		TEST_ASSERT(count(run(four.done(), 1), Kind::SeatHopping, &sev) == 1 && sev == Sev::Suspicion);  // above the limit: an unlogged free
		Rows limit2 = hops(2);
		TEST_ASSERT(count(run(limit2.done(), 1, 14, 0, 2), Kind::SeatHopping, &sev) == 1 && sev == Sev::Warning);   // the project's own limit
		Rows same;   // the same PC releasing and taking the seat again is no hop
		for (int i = 0; i < 6; ++i) { same.add(10 + i, hash('a'), pc(1), "release"); same.add(10 + i, hash('a'), pc(1)); }
		TEST_ASSERT(count(run(same.done(), 1), Kind::SeatHopping) == 0);
		Rows renew;   // a hop, then the new PC renews its lease again and again: still one hop
		renew.add(10, hash('a'), pc(1));
		renew.add(11, hash('a'), pc(1), "release");
		for (int i = 0; i < 8; ++i) renew.add(11 + i, hash('a'), pc(2));
		TEST_ASSERT(count(run(renew.done(), 1, 14, 0, 1), Kind::SeatHopping) == 1);
		TEST_ASSERT(count(run(renew.done(), 1, 14, 0, 2), Kind::SeatHopping) == 0);
		Rows old = hops(4);
		for (Row& x : old.list) x.at.replace("2026-12-", "2026-10-");   // outside the 30-day window
		TEST_ASSERT(count(run(old.done(), 1, 14, 0), Kind::SeatHopping) == 0);
	}

	TEST_FUNCTION(overlap)
	{
		TEST_START;
		Sev sev = Sev::Warning;
		Rows over;   // seats 1: A holds the seat until day 15 10:00, B leases on day 10: 5 days over
		over.add(1, hash('a'), pc(1));
		over.add(10, hash('a'), pc(2));
		TEST_ASSERT(count(run(over.done(), 1, 14), Kind::Overlap, &sev) == 1 && sev == Sev::Warning);
		Rows long_;  // B on day 3: 12 days over
		long_.add(1, hash('a'), pc(1));
		long_.add(3, hash('a'), pc(2));
		TEST_ASSERT(count(run(long_.done(), 1, 14), Kind::Overlap, &sev) == 1 && sev == Sev::Suspicion);
		Rows edge;   // B at the very second A's lease ends
		edge.add(1, hash('a'), pc(1));
		edge.add(15, hash('a'), pc(2));
		TEST_ASSERT(count(run(edge.done(), 1, 14), Kind::Overlap) == 0);
		Rows one;    // B on day 14: one day over
		one.add(1, hash('a'), pc(1));
		one.add(14, hash('a'), pc(2));
		LicenseTool::LogAnalysis a = run(one.done(), 1, 14);
		TEST_ASSERT(count(a, Kind::Overlap) == 1 && a.findings[0].from == "2026-12-14" && a.findings[0].to == "2026-12-15");
		Rows released;   // release before the second PC: no overlap
		released.add(1, hash('a'), pc(1));
		released.add(2, hash('a'), pc(1), "release");
		released.add(3, hash('a'), pc(2));
		TEST_ASSERT(count(run(released.done(), 1, 14), Kind::Overlap) == 0);
		Rows sameDay;   // a normal seat move on one day: release 09:00, the other PC leases 09:05
		sameDay.add(1, hash('a'), pc(1));
		sameDay.addAt("2026-12-03T09:00:00", hash('a'), pc(1), "release");
		sameDay.addAt("2026-12-03T09:05:00", hash('a'), pc(2));
		TEST_ASSERT(count(run(sameDay.done(), 1, 14), Kind::Overlap) == 0 && count(run(sameDay.done(), 1, 14), Kind::MorePcsThanSeats) == 0);
		TEST_ASSERT(count(run(over.done(), 2, 14), Kind::Overlap) == 0);   // two seats: fine
	}

	TEST_FUNCTION(flood)
	{
		TEST_START;
		Sev sev = Sev::Warning;
		auto build = [](int n) { Rows r; for (int i = 0; i < n; ++i) r.add(10, hash('a'), pc(1), "status"); return r; };
		Rows fifty = build(50);
		TEST_ASSERT(count(run(fifty.done()), Kind::Flood) == 0);
		Rows more = build(51);
		TEST_ASSERT(count(run(more.done()), Kind::Flood, &sev) == 1 && sev == Sev::Warning);
		Rows lots = build(201);
		TEST_ASSERT(count(run(lots.done()), Kind::Flood, &sev) == 1 && sev == Sev::Suspicion);
		Rows twoLicenses;   // the count is per hardware id, not per license
		for (int i = 0; i < 51; ++i) twoLicenses.add(10, hash(i % 2 ? 'a' : 'b'), pc(1), "status");
		TEST_ASSERT(count(run(twoLicenses.done()), Kind::Flood) == 1);
		Rows spread;   // 100 requests over two days: not a flood
		for (int i = 0; i < 100; ++i) spread.add(10 + i % 2, hash('a'), pc(1), "status");
		TEST_ASSERT(count(run(spread.done()), Kind::Flood) == 0);
	}

	TEST_FUNCTION(stillTrying)
	{
		TEST_START;
		Rows seven;   // first refusal day 1, last day 8: 7 days, not more
		seven.add(1, hash('a'), pc(1), "lease", "revoked");
		seven.add(8, hash('a'), pc(1), "lease", "revoked");
		TEST_ASSERT(count(run(seven.done()), Kind::StillTrying) == 0);
		Rows eight;
		eight.add(1, hash('a'), pc(1), "lease", "expired");
		eight.add(9, hash('a'), pc(2), "status", "expired");
		LicenseTool::LogAnalysis a = run(eight.done());
		TEST_ASSERT(count(a, Kind::StillTrying) == 1 && a.findings[0].hardwareIds.size() == 2);
		Rows once;
		once.add(1, hash('a'), pc(1), "lease", "revoked");
		once.add(20, hash('a'), pc(1));   // an ok request is not a refusal
		TEST_ASSERT(count(run(once.done()), Kind::StillTrying) == 0);
	}

	TEST_FUNCTION(keyGuessing)
	{
		TEST_START;
		Sev sev = Sev::Warning;
		Rows two;
		two.add(10, hash('1'), pc(1), "lease", "unknown_license");
		two.add(10, hash('2'), pc(1), "lease", "unknown_license");
		two.add(10, hash('2'), pc(1), "lease", "unknown_license");
		TEST_ASSERT(count(run(two.done()), Kind::KeyGuessing) == 0);   // 2 different hashes
		Rows three = two;
		three.add(11, hash('3'), pc(1), "lease", "unknown_license");
		TEST_ASSERT(count(run(three.done()), Kind::KeyGuessing, &sev) == 1 && sev == Sev::Suspicion);
		Rows spread;   // three hashes from three PCs: nobody is guessing
		for (int i = 0; i < 3; ++i) spread.add(10, hash('1' + i), pc(i + 1), "lease", "unknown_license");
		TEST_ASSERT(count(run(spread.done()), Kind::KeyGuessing) == 0);
		Rows bad20;
		for (int i = 0; i < 20; ++i) bad20.add(10, QString(), pc(1), "lease", "bad_request");
		TEST_ASSERT(count(run(bad20.done()), Kind::KeyGuessing) == 0);
		Rows noHw;   // bad requests without a hardware id are counted together
		for (int i = 0; i < 21; ++i) noHw.add(10, QString(), QString(), "lease", "bad_request");
		TEST_ASSERT(count(run(noHw.done()), Kind::KeyGuessing) == 1);
		Rows bad21;
		for (int i = 0; i < 21; ++i) bad21.add(10, QString(), pc(1), "lease", "bad_request");
		TEST_ASSERT(count(run(bad21.done()), Kind::KeyGuessing, &sev) == 1 && sev == Sev::Warning);
	}

	TEST_FUNCTION(rangeKeepsDetectors)
	{
		TEST_START;
		Rows r;   // three PCs on a 2-seat license, 20 days before the newest request
		for (int i = 0; i < 3; ++i) r.add(10, hash('a'), pc(i + 1));
		r.add(3, hash('b'), pc(1), "lease", "revoked");
		r.add(11, hash('b'), pc(1), "lease", "revoked");
		LicenseTool::LogAnalysis a = run(r.done(), 2, 14, 7);   // the 7 day view
		TEST_ASSERT(count(a, Kind::MorePcsThanSeats) == 1 && count(a, Kind::StillTrying) == 1);
		TEST_ASSERT(a.licenses.value(hash('a')).requests == 0 && a.timeline.size() == 7);   // the view itself only shows the range
	}

	TEST_FUNCTION(foldAndOrder)
	{
		TEST_START;
		Rows r;
		for (int i = 0; i < 200; ++i)
			r.add(10, QString("%1").arg(i, 64, 16, QChar('0')), pc(1 + i), "lease", "unknown_license");
		r.add(10, hash('a'), pc(1));
		LicenseTool::AnalysisInput in;
		in.known = {hash('a')};
		in.foldUnknown = true;
		LicenseTool::LogAnalysis a = LicenseTool::analyzeLog(r.done(), in);
		TEST_ASSERT(a.licenses.size() == 2 && a.licenses[LicenseTool::kUnknownLicenses].requests == 201);   // 200 unknown + the anchor
		TEST_ASSERT(a.licenses[hash('a')].requests == 1);
		in.onlyHash = LicenseTool::kUnknownLicenses;
		TEST_ASSERT(LicenseTool::analyzeLog(r.list, in).licenses.size() == 1);
		// Rows out of time order, one with a broken time: the newest valid row decides the range.
		Rows o;
		o.add(20, hash('a'), pc(1));
		o.add(5, hash('a'), pc(1));
		o.addAt("garbage", hash('a'), pc(1));
		LicenseTool::LogAnalysis b = LicenseTool::analyzeLog(o.list, LicenseTool::AnalysisInput());
		TEST_ASSERT(b.last == day(20) && b.first == day(5) && b.licenses[hash('a')].requests == 2);
	}

	TEST_FUNCTION(unknownBurst)
	{
		TEST_START;
		auto build = [](int n) { Rows r; for (int i = 0; i < n; ++i) r.add(10, QString("%1").arg(i, 64, 16, QChar('0')), pc(i + 1), "lease", "unknown_license"); return r; };
		Rows twenty = build(20);
		TEST_ASSERT(count(run(twenty.done()), Kind::KeyGuessing) == 0);   // every PC and hash different: only the daily total can show it
		Rows more = build(21);
		LicenseTool::LogAnalysis a = run(more.done());
		TEST_ASSERT(count(a, Kind::KeyGuessing) == 1 && a.findings[0].severity == Sev::Warning && a.findings[0].text.startsWith("21 requests") && a.findings[0].to == "2026-12-10");
		Rows spread;   // 40 over two days: not a burst
		for (int i = 0; i < 40; ++i) spread.add(10 + i % 2, QString("%1").arg(i, 64, 16, QChar('0')), pc(i + 1), "lease", "unknown_license");
		TEST_ASSERT(count(run(spread.done()), Kind::KeyGuessing) == 0);
	}

	// The charts handle mouse moves (a Qt 5 helper once called itself and overflowed the stack).
	TEST_FUNCTION(chartsTakeMouseMoves)
	{
		TEST_START;
		Session session;
		Preferences prefs;
		prefs.persistent = false;
		OnlineAdmin online(&session, &prefs);
		LogAnalysisPage page(&session, &online);
		page.resize(900, 900);
		int moved = 0;
		for (QWidget* w : page.findChildren<QWidget*>())
			if (w->accessibleName() == "Requests per day" || w->accessibleName() == "PC usage")
			{
				QMouseEvent e(QEvent::MouseMove, QPointF(60, 20), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
				QApplication::sendEvent(w, &e);
				++moved;
			}
		TEST_ASSERT(moved == 2);
	}
};

TEST_INSTANTIATE(TST_LogAnalysis);

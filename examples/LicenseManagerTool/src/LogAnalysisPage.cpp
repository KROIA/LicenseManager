#include "LogAnalysisPage.h"

#include "OnlineAdmin.h"
#include "PageUtil.h"
#include "Session.h"
#include "Theme.h"

#include <QComboBox>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QTimer>
#include <QToolTip>
#include <QVBoxLayout>
#include <algorithm>

using namespace LicenseTool;
using PageUtil::label;

namespace
{
	QPoint localPos(const QMouseEvent* e)
	{
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
		return e->position().toPoint();
#else
		return e->pos();
#endif
	}
	QPoint globalPos(const QMouseEvent* e)
	{
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
		return e->globalPosition().toPoint();
#else
		return e->globalPos();
#endif
	}
	const int kSparkBuckets = 150;

	bool isDark(const QWidget* w) { return w->palette().window().color().lightness() < 128; }

	// A number that sorts as a number.
	QTableWidgetItem* num(qint64 n)
	{
		QTableWidgetItem* it = new QTableWidgetItem;
		it->setData(Qt::DisplayRole, n);
		return it;
	}

	// Requests per day of the range as small bars (data: Qt::UserRole, a list of ints).
	class SparkDelegate : public QStyledItemDelegate
	{
	public:
		using QStyledItemDelegate::QStyledItemDelegate;
		void paint(QPainter* p, const QStyleOptionViewItem& opt, const QModelIndex& index) const override
		{
			QStyledItemDelegate::paint(p, opt, index);
			const QVariantList v = index.data(Qt::UserRole).toList();
			if (v.isEmpty())
				return;
			int top = 1;
			for (const QVariant& x : v)
				top = qMax(top, x.toInt());
			const QRectF r = QRectF(opt.rect).adjusted(4, 4, -4, -4);
			p->save();
			p->setPen(Qt::NoPen);
			p->setBrush(Theme::color("accent", isDark(opt.widget)));
			const double w = r.width() / v.size();
			for (int i = 0; i < v.size(); ++i)
			{
				const double h = r.height() * v[i].toInt() / top;
				if (h > 0)
					p->drawRect(QRectF(r.left() + i * w, r.bottom() - qMax(1.0, h), qMax(1.0, w - 0.5), qMax(1.0, h)));
			}
			p->restore();
		}
	};
}

// Requests per day (week buckets for long ranges): ok and refused stacked.
class LogTimelineChart : public QWidget
{
public:
	LogTimelineChart(QWidget* parent) : QWidget(parent)
	{
		setMinimumHeight(150);
		setMouseTracking(true);
		setAccessibleName("Requests per day");
	}
	void setData(const QList<DayBucket>& b) { m_buckets = b; update(); }

protected:
	QRectF plot() const { return QRectF(46, 8, qMax(10, width() - 56), height() - 30); }
	int indexAt(const QPointF& pos) const
	{
		const QRectF r = plot();
		if (m_buckets.isEmpty() || !r.contains(pos))
			return -1;
		return qBound(0, int((pos.x() - r.left()) / r.width() * m_buckets.size()), int(m_buckets.size()) - 1);
	}
	void mouseMoveEvent(QMouseEvent* e) override
	{
		const int i = indexAt(localPos(e));
		if (i < 0)
		{
			QToolTip::hideText();
			return;
		}
		const DayBucket& b = m_buckets[i];
		const QString when = b.days == 1 ? b.start.toString(Qt::ISODate) : b.start.toString(Qt::ISODate) + " (week)";
		QToolTip::showText(globalPos(e), QString("%1\n%2 ok, %3 refused").arg(when).arg(b.ok).arg(b.refused), this);
	}
	void paintEvent(QPaintEvent*) override
	{
		const bool dk = isDark(this);
		QPainter p(this);
		p.fillRect(rect(), Theme::color("surface", dk));
		const QRectF r = plot();
		int top = 1;
		for (const DayBucket& b : m_buckets)
			top = qMax(top, b.ok + b.refused);
		p.setPen(Theme::color("line", dk));
		p.drawLine(r.bottomLeft(), r.bottomRight());
		p.drawLine(r.topLeft(), r.bottomLeft());
		p.setPen(Theme::color("muted", dk));
		p.drawText(QRectF(0, r.top() - 6, 42, 14), Qt::AlignRight, QString::number(top));
		p.drawText(QRectF(0, r.bottom() - 10, 42, 14), Qt::AlignRight, "0");
		if (m_buckets.isEmpty())
		{
			p.drawText(r, Qt::AlignCenter, "No requests in this range");
			return;
		}
		p.drawText(QRectF(r.left(), r.bottom() + 4, 120, 16), Qt::AlignLeft, m_buckets.first().start.toString(Qt::ISODate));
		p.drawText(QRectF(r.right() - 120, r.bottom() + 4, 120, 16), Qt::AlignRight, m_buckets.last().start.toString(Qt::ISODate));
		const double w = r.width() / m_buckets.size();
		p.setPen(Qt::NoPen);
		for (int i = 0; i < m_buckets.size(); ++i)
		{
			const double okH = r.height() * m_buckets[i].ok / top, badH = r.height() * m_buckets[i].refused / top;
			const double x = r.left() + i * w, bw = qMax(1.0, w - (w > 3 ? 1.0 : 0.0));
			if (okH > 0)
			{
				p.setBrush(Theme::color("good", dk));
				p.drawRect(QRectF(x, r.bottom() - okH, bw, okH));
			}
			if (badH > 0)
			{
				p.setBrush(Theme::color("crit", dk));
				p.drawRect(QRectF(x, r.bottom() - okH - badH, bw, badH));
			}
		}
		// Legend
		p.setBrush(Theme::color("good", dk));
		p.drawRect(QRectF(r.left() + 8, r.top() + 2, 10, 10));
		p.setBrush(Theme::color("crit", dk));
		p.drawRect(QRectF(r.left() + 70, r.top() + 2, 10, 10));
		p.setPen(Theme::color("ink", dk));
		p.drawText(QPointF(r.left() + 22, r.top() + 11), "ok");
		p.drawText(QPointF(r.left() + 84, r.top() + 11), "refused");
	}

private:
	QList<DayBucket> m_buckets;
};

// One row per hardware id: filled on days with an ok lease, lighter while the lease holds the seat, red tick for a refusal.
class PcUsageChart : public QWidget
{
public:
	PcUsageChart(QWidget* parent) : QWidget(parent)
	{
		setMouseTracking(true);
		setAccessibleName("PC usage");
	}
	void setData(const LicenseStats* stats, const QDate& first, const QDate& last)
	{
		m_pcs.clear();
		if (stats)
			m_pcs = stats->pcs.values();
		// Earliest activity first.
		auto firstDay = [](const PcActivity& a) {
			qint64 d = Q_INT64_C(1) << 60;
			for (qint64 x : a.leaseDays) d = qMin(d, x);
			for (qint64 x : a.refusedDays) d = qMin(d, x);
			return d;
		};
		std::sort(m_pcs.begin(), m_pcs.end(), [&](const PcActivity& a, const PcActivity& b) { return firstDay(a) < firstDay(b); });
		m_first = first;
		m_last = last;
		setMinimumHeight(kTop + kRow * qMax(1, int(m_pcs.size())) + 24);
		update();
	}

protected:
	static const int kLeft = 110, kTop = 4, kRow = 20;
	QRectF plot() const { return QRectF(kLeft, kTop, qMax(10, width() - kLeft - 10), kRow * qMax(1, int(m_pcs.size()))); }
	int days() const { return int(m_first.daysTo(m_last)) + 1; }
	void mouseMoveEvent(QMouseEvent* e) override
	{
		const QRectF r = plot();
		const int row = int((localPos(e).y() - r.top()) / kRow);
		if (!r.contains(localPos(e)) || row < 0 || row >= m_pcs.size() || days() <= 0)
		{
			QToolTip::hideText();
			return;
		}
		const qint64 day = m_first.toJulianDay() + qBound(0, int((localPos(e).x() - r.left()) / r.width() * days()), days() - 1);
		const PcActivity& pc = m_pcs[row];
		QString what = pc.leaseDays.contains(day) ? "lease" : QString();
		for (const auto& c : pc.coverage)
			if (what.isEmpty() && day >= c.first / 86400 && day <= c.second / 86400)
				what = "holds the seat";
		if (pc.refusedDays.contains(day))
			what += (what.isEmpty() ? "" : ", ") + QString("refused request");
		QToolTip::showText(globalPos(e), pc.hardwareId + "\n" + QDate::fromJulianDay(day).toString(Qt::ISODate) + (what.isEmpty() ? QString() : ": " + what), this);
	}
	void paintEvent(QPaintEvent*) override
	{
		const bool dk = isDark(this);
		QPainter p(this);
		p.fillRect(rect(), Theme::color("surface", dk));
		const QRectF r = plot();
		p.setPen(Theme::color("muted", dk));
		if (m_pcs.isEmpty())
		{
			p.drawText(r, Qt::AlignCenter, "No PC activity: pick a license");
			return;
		}
		const int n = days();
		const double w = r.width() / n;
		const qint64 base = m_first.toJulianDay();
		QColor accent = Theme::color("accent", dk), light = accent;
		light.setAlpha(70);
		for (int row = 0; row < m_pcs.size(); ++row)
		{
			const PcActivity& pc = m_pcs[row];
			const double y = r.top() + row * kRow;
			p.setPen(Theme::color("line", dk));
			p.drawLine(QPointF(r.left(), y + kRow), QPointF(r.right(), y + kRow));
			p.setPen(Theme::color("ink", dk));
			p.drawText(QRectF(2, y, kLeft - 6, kRow), Qt::AlignVCenter | Qt::AlignLeft, pc.hardwareId.left(8) + "…" + pc.hardwareId.right(4));
			p.setPen(Qt::NoPen);
			for (const auto& c : pc.coverage)
			{
				const qint64 a = qMax(c.first / 86400, base), b = qMin(c.second / 86400, base + n - 1);
				if (b >= a)
				{
					p.setBrush(light);
					p.drawRect(QRectF(r.left() + (a - base) * w, y + 3, (b - a + 1) * w, kRow - 6));
				}
			}
			p.setBrush(accent);
			for (qint64 d : pc.leaseDays)
				p.drawRect(QRectF(r.left() + (d - base) * w, y + 3, qMax(1.0, w), kRow - 6));
			p.setBrush(Theme::color("crit", dk));
			for (qint64 d : pc.refusedDays)
				p.drawRect(QRectF(r.left() + (d - base) * w + qMax(0.0, w / 2 - 1), y + 1, 2, kRow - 2));
		}
		p.setPen(Theme::color("muted", dk));
		const double axis = r.bottom() + 4;
		p.drawText(QRectF(r.left(), axis, 120, 16), Qt::AlignLeft, m_first.toString(Qt::ISODate));
		p.drawText(QRectF(r.right() - 120, axis, 120, 16), Qt::AlignRight, m_last.toString(Qt::ISODate));
		p.drawText(QRectF(r.center().x() - 150, axis, 300, 16), Qt::AlignCenter, "filled: lease    light: seat held    red: refused");
	}

private:
	QList<PcActivity> m_pcs;
	QDate m_first, m_last;
};

LogAnalysisPage::LogAnalysisPage(Session* session, OnlineAdmin* online, QWidget* parent)
	: QFrame(parent), m_session(session), m_online(online)
{
	setObjectName("page");
	m_status = label(QString(), "muted");
	m_range = new QComboBox;
	m_range->setAccessibleName("Time range");
	m_range->addItem("7 days", 7);
	m_range->addItem("30 days", 30);
	m_range->addItem("90 days", 90);
	m_range->addItem("1 year", 365);
	m_range->addItem("All", 0);
	m_range->setCurrentIndex(1);
	m_license = new QComboBox;
	m_license->setAccessibleName("License filter");
	m_findings = new QListWidget;
	m_findings->setAccessibleName("Findings");
	m_findings->setMaximumHeight(130);
	m_timeline = new LogTimelineChart(this);
	m_table = PageUtil::makeTable({"License", "Requests", "ok", "refused", "per day", "PCs", "Seats", "Last request", "Per day (graph)"});
	m_table->setSortingEnabled(true);
	m_table->setMinimumHeight(160);
	m_table->setItemDelegateForColumn(8, new SparkDelegate(m_table));
	m_table->horizontalHeader()->setSectionResizeMode(8, QHeaderView::Fixed);
	m_table->setColumnWidth(8, 150);
	m_pcTitle = label("PC USAGE", "h2");
	m_pcs = new PcUsageChart(this);
	QScrollArea* scroll = new QScrollArea;
	scroll->setWidgetResizable(true);
	scroll->setWidget(m_pcs);
	scroll->setMinimumHeight(120);

	QHBoxLayout* filters = new QHBoxLayout;
	filters->addWidget(label("Range", "muted"));
	filters->addWidget(m_range);
	filters->addWidget(label("License", "muted"));
	filters->addWidget(m_license, 1);
	m_refresh = new QPushButton("Refresh");
	m_refresh->setToolTip("Downloads the request log from the server again and updates the analysis.");
	filters->addWidget(m_refresh);
	QVBoxLayout* top = new QVBoxLayout(this);
	top->setContentsMargins(20, 16, 20, 16);
	top->addWidget(label("Log analysis", "h1"));
	top->addWidget(label("The downloaded request log as charts, with automatic checks for a license that is shared or abused. "
						 "A finding is a hint, not proof: click it to see which PCs used the license when. Ranges end at the newest stored request.", "muted"));
	top->addWidget(m_status);
	top->addLayout(filters);
	top->addWidget(label("FINDINGS", "h2"));
	top->addWidget(m_findings);
	top->addWidget(label("REQUESTS PER DAY", "h2"));
	top->addWidget(m_timeline);
	top->addWidget(label("PER LICENSE", "h2"));
	top->addWidget(m_table, 1);
	top->addWidget(m_pcTitle);
	top->addWidget(scroll, 1);

	m_timer = new QTimer(this);
	m_timer->setSingleShot(true);
	m_timer->setInterval(150);   // the log arrives in batches: analyse once they settle
	connect(m_timer, &QTimer::timeout, this, &LogAnalysisPage::refreshNow);
	connect(m_refresh, &QPushButton::clicked, this, [this] {
		if (m_online->downloadLogAgain())
			m_refresh->setEnabled(false);   // the end of the download re-analyses and enables the button again
		else
			refreshNow();
	});
	connect(m_range, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &LogAnalysisPage::schedule);
	connect(m_license, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this] {
		m_selected = m_license->currentData().toString();
		schedule();
	});
	connect(m_findings, &QListWidget::itemClicked, this, [this](QListWidgetItem* it) { selectLicense(it->data(Qt::UserRole).toString()); });
	connect(m_table, &QTableWidget::itemSelectionChanged, this, [this] {
		const QList<QTableWidgetItem*> sel = m_table->selectedItems();
		if (!sel.isEmpty())
			selectLicense(m_table->item(sel.first()->row(), 0)->data(Qt::UserRole).toString());
	});
	connect(online, &OnlineAdmin::requestLogChanged, this, &LogAnalysisPage::schedule);
	connect(online, &OnlineAdmin::snapshotChanged, this, &LogAnalysisPage::schedule);
	connect(session, &Session::opened, this, &LogAnalysisPage::schedule);
	connect(session, &Session::closed, this, &LogAnalysisPage::schedule);
	connect(session, &Session::changed, this, &LogAnalysisPage::schedule);
	schedule();
}

QString LogAnalysisPage::nameOf(const QString& hash) const
{
	return hash == kUnknownLicenses ? QString("unknown licenses (all others)") : PageUtil::licenseName(m_names, hash);
}

void LogAnalysisPage::showEvent(QShowEvent* event)
{
	QFrame::showEvent(event);
	if (m_dirty)
		refreshNow();
}

void LogAnalysisPage::schedule()
{
	m_dirty = true;
	if (m_online->logSyncRunning())
		return;   // the download ends with one more change signal: analyse once then
	if (isVisible())
		m_timer->start();
}

// Selecting a license shows its PCs; an empty hash (a finding without a license) only keeps the page as it is.
void LogAnalysisPage::selectLicense(const QString& hash)
{
	if (hash.isEmpty() || hash == m_selected)
		return;
	m_selected = hash;
	// With a license filter active the filter follows (its handler re-analyses); otherwise only the PC chart changes.
	const int i = m_license->findData(hash);
	if (i >= 0 && !m_license->currentData().toString().isEmpty())
		m_license->setCurrentIndex(i);
	else
		showPcs();
}

void LogAnalysisPage::showPcs()
{
	const auto it = m_analysis.licenses.constFind(m_selected);
	m_pcTitle->setText("PC USAGE" + (it == m_analysis.licenses.constEnd() ? QString() : ": " + nameOf(m_selected)));
	m_pcs->setData(it == m_analysis.licenses.constEnd() ? nullptr : &it.value(), m_analysis.first, m_analysis.last);
	// The table row of the license is highlighted without re-entering the selection handler.
	QSignalBlocker b(m_table);
	m_table->clearSelection();
	for (int r = 0; r < m_table->rowCount(); ++r)
		if (m_table->item(r, 0)->data(Qt::UserRole).toString() == m_selected)
			m_table->selectRow(r);
}

void LogAnalysisPage::refreshNow()
{
	m_timer->stop();
	m_dirty = false;
	m_refresh->setEnabled(!m_online->logSyncRunning());
	const QList<LogRow>& rows = m_online->requestLog().rows();
	m_names = m_session->isOpen() ? PageUtil::licenseNames(m_session->document()) : QMap<QString, QString>();
	// Seats: the project's online licenses, overridden by what the server reported.
	LicenseTool::AnalysisInput in;
	in.foldUnknown = true;
	if (m_session->isOpen())
	{
		const ProjectDocument& doc = m_session->document();
		in.leaseDays = doc.leaseDays;
		in.maxReleases = doc.maxReleasesPer30Days;
		for (const LicenseRecord& l : doc.licenses)
		{
			in.known.insert(l.hash);
			if (l.kind == "online")
				in.seats[l.hash] = l.seats;
		}
	}
	for (const ServerLicense& l : m_online->snapshot().licenses)
	{
		in.known.insert(l.hash);
		in.seats[l.hash] = l.seats;
	}
	in.rangeDays = m_range->currentData().toInt();

	// License filter: the licenses that occur in the log (every unknown hash is one entry). A filter of another project is dropped.
	QString only = m_license->currentData().toString();
	{
		QSet<QString> hashes;
		for (const LogRow& r : rows)
			hashes.insert(LicenseTool::foldHash(r.hash, in.known));
		QList<QPair<QString, QString>> list;
		for (const QString& h : hashes)
			list.append({nameOf(h), h});
		std::sort(list.begin(), list.end());
		if (!hashes.contains(only))
			only.clear();
		QSignalBlocker b(m_license);
		m_license->clear();
		m_license->addItem("All licenses", QString());
		for (const auto& p : list)
			m_license->addItem(p.first, p.second);
		m_license->setCurrentIndex(qMax(0, m_license->findData(only)));
	}
	in.onlyHash = only;
	m_analysis = analyzeLog(rows, in);
	int shown = 0;
	for (const LicenseStats& s : m_analysis.licenses)
		shown += s.requests;
	// Rows without a hardware id (noLog clients, LM-64) count as requests but belong to no PC: the PC findings cannot see them.
	const int hidden = int(std::count_if(rows.begin(), rows.end(), [](const LogRow& r) { return r.hardwareId.isEmpty(); }));
	m_status->setText((rows.isEmpty() ? QString("No requests stored.") : QString("%1 requests stored, %2 in the range.").arg(rows.size()).arg(shown))
					  + (hidden ? QString(" %1 without a hardware id (not logged): they are in the counts but not in the PC checks.").arg(hidden) : QString())
					  + " " + m_online->logStatus());

	m_findings->clear();
	for (const Finding& f : m_analysis.findings)
	{
		const QString who = f.hash.isEmpty() ? QString("PC " + f.hardwareIds.value(0).left(8)) : nameOf(f.hash);
		QListWidgetItem* it = new QListWidgetItem(QString("[%1] %2 (%3 to %4): %5").arg(f.severity == Severity::Suspicion ? "Suspicion" : "Warning", who, f.from, f.to, f.text));
		it->setData(Qt::UserRole, f.hash);
		it->setForeground(Theme::color(f.severity == Severity::Suspicion ? "crit" : "warn", dark()));
		it->setToolTip(f.hardwareIds.join("\n"));
		m_findings->addItem(it);
	}
	if (m_analysis.findings.isEmpty())
		m_findings->addItem("No findings in this range.");

	m_timeline->setData(m_analysis.timeline);

	const int days = qMax(1, int(m_analysis.first.daysTo(m_analysis.last)) + 1);
	m_table->setSortingEnabled(false);
	m_table->setRowCount(0);
	for (const LicenseStats& s : m_analysis.licenses)
	{
		const int row = m_table->rowCount();
		m_table->insertRow(row);
		QTableWidgetItem* name = new QTableWidgetItem(nameOf(s.hash));
		name->setData(Qt::UserRole, s.hash);
		m_table->setItem(row, 0, name);
		m_table->setItem(row, 1, num(s.requests));
		m_table->setItem(row, 2, num(s.ok));
		m_table->setItem(row, 3, num(s.refused));
		QTableWidgetItem* perDay = new QTableWidgetItem;
		perDay->setData(Qt::DisplayRole, qRound(100.0 * s.requests / days) / 100.0);
		m_table->setItem(row, 4, perDay);
		m_table->setItem(row, 5, num(s.distinctPcs()));
		m_table->setItem(row, 6, s.seats > 0 ? num(s.seats) : new QTableWidgetItem("?"));
		m_table->setItem(row, 7, new QTableWidgetItem(QString(s.lastAt.left(16)).replace('T', ' ')));
		QTableWidgetItem* spark = new QTableWidgetItem;
		QVariantList v;   // at most kSparkBuckets bars
		const int group = (s.perDay.size() + kSparkBuckets - 1) / kSparkBuckets;
		for (int i = 0; i < s.perDay.size(); i += group)
		{
			int sum = 0;
			for (int j = i; j < qMin<int>(i + group, s.perDay.size()); ++j)
				sum += s.perDay[j];
			v.append(sum);
		}
		spark->setData(Qt::UserRole, v);
		m_table->setItem(row, 8, spark);
	}
	m_table->setSortingEnabled(true);
	m_table->sortByColumn(1, Qt::DescendingOrder);

	if (!m_analysis.licenses.contains(m_selected))
		m_selected = m_analysis.licenses.isEmpty() ? QString() : m_table->item(0, 0)->data(Qt::UserRole).toString();
	showPcs();
}

bool LogAnalysisPage::dark() const { return isDark(this); }

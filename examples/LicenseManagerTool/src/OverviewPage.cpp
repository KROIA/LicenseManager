#include "OverviewPage.h"

#include "OnlineAdmin.h"
#include "OverviewOps.h"
#include "PageUtil.h"
#include "Session.h"

#include <QButtonGroup>
#include <QDateTime>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QRadioButton>
#include <QVBoxLayout>

using namespace LicenseTool;
using PageUtil::label;

OverviewPage::OverviewPage(Session* session, OnlineAdmin* online, QWidget* parent)
	: QFrame(parent), m_session(session), m_online(online)
{
	setObjectName("page");
	m_area = PageUtil::makeDetailArea();
	QVBoxLayout* top = new QVBoxLayout(this);
	top->setContentsMargins(0, 0, 0, 0);
	top->addWidget(m_area);
	connect(session, &Session::opened, this, &OverviewPage::refresh);
	connect(session, &Session::changed, this, &OverviewPage::refresh);
	connect(session, &Session::closed, this, &OverviewPage::refresh);
	connect(online, &OnlineAdmin::snapshotChanged, this, &OverviewPage::refresh);
	connect(online, &OnlineAdmin::statusChanged, this, &OverviewPage::refresh);
	connect(online, &OnlineAdmin::connectionTestChanged, this, &OverviewPage::refresh);
	connect(online, &OnlineAdmin::busyChanged, this, &OverviewPage::refresh);   // the extend buttons wait for a running server call
	refresh();
}

void OverviewPage::setExpiryWindow(int days)
{
	m_window = days;
	refresh();
}

void OverviewPage::refresh()
{
	QWidget* w = new QWidget;
	QVBoxLayout* v = new QVBoxLayout(w);
	v->setContentsMargins(20, 16, 20, 16);
	v->setSpacing(8);
	v->addWidget(label("Overview", "h1"));
	if (!m_session->isOpen())
	{
		v->addStretch(1);
		PageUtil::setDetail(m_area, w);
		return;
	}
	const ProjectDocument& d = m_session->document();
	const bool online = d.onlineMode;
	const ServerSnapshot* snap = online && m_online->hasSnapshot() ? &m_online->snapshot() : nullptr;
	const OverviewCounts c = overviewCounts(d, snap);

	// ---- project
	QStringList modes;
	if (d.offlineMode) modes << "Offline";
	if (d.onlineMode) modes << "Online";
	// The store writes UTC without a zone suffix: parse as UTC (Qt 5 and 6).
	const QDateTime t = QDateTime::fromString(d.lastBackup + "Z", Qt::ISODate).toUTC();
	QFormLayout* info = new QFormLayout;
	info->setHorizontalSpacing(24);
	info->addRow("Application", label(d.name));
	info->addRow("Modes", label(modes.join(", ")));
	info->addRow("Project file", label(m_session->path()));
	QPushButton* backup = new QPushButton("Export backup...");
	QHBoxLayout* backupRow = new QHBoxLayout;
	backupRow->addWidget(label(t.isValid() ? t.toLocalTime().toString("yyyy-MM-dd HH:mm") : "never", nullptr, false));
	backupRow->addWidget(backup);
	backupRow->addStretch(1);
	info->addRow("Last backup", backupRow);
	v->addLayout(info);
	connect(backup, &QPushButton::clicked, this, &OverviewPage::exportBackupRequested);

	// ---- figures
	QHBoxLayout* figs = new QHBoxLayout;
	auto fig = [&figs](const QString& value, const QString& text, const QString& detail = QString()) {
		QVBoxLayout* b = new QVBoxLayout;
		b->setSpacing(2);
		b->addWidget(label(value, "h1", false));
		b->addWidget(label(text, "muted", false));   // one line each, the tile takes the width it needs
		if (!detail.isEmpty())
			b->addWidget(label(detail, "muted", false));
		figs->addLayout(b);
		figs->addSpacing(18);
	};
	fig(QString::number(c.customers), "Customers");
	fig(QString::number(c.licenses), "Licenses", QString("%1 offline, %2 online").arg(c.offline).arg(c.online));
	fig(QString::number(c.blocked), "Blocked");
	fig(QString::number(c.expiring), "Expiring within 30 days");
	if (online)
		fig(c.seatsKnown ? QString("%1 / %2").arg(c.seatsUsed).arg(c.seatsTotal) : QString("-"), c.seatsKnown ? "Seats used of total" : "Seats: server not read yet");
	figs->addStretch(1);
	v->addSpacing(6);
	v->addLayout(figs);

	// ---- needs attention
	v->addWidget(label("NEEDS ATTENTION", "h2"));
	const QList<AttentionItem> items = attentionItems(d, snap, online && m_online->statusKnown(), m_online->loggedIn());
	if (items.isEmpty())
		v->addWidget(label("Nothing needs attention.", "muted"));
	QGridLayout* att = new QGridLayout;
	att->setHorizontalSpacing(10);
	att->setColumnStretch(1, 1);
	for (int i = 0; i < items.size(); ++i)
	{
		const AttentionItem& a = items.at(i);
		QLabel* chip = label(a.chip, "chipWarn", false);   // text, not colour alone
		chip->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);   // as wide as its text
		att->addWidget(chip, i, 0, Qt::AlignTop | Qt::AlignLeft);
		att->addWidget(label(a.text), i, 1);
		QPushButton* b = new QPushButton(a.kind == AttentionItem::backup ? "Export backup..." : a.kind == AttentionItem::notLoggedIn || a.kind == AttentionItem::serverBackup ? "Open server page" : "Open license");
		att->addWidget(b, i, 2, Qt::AlignTop);
		const QString hash = a.hash;
		if (a.kind == AttentionItem::backup)
			connect(b, &QPushButton::clicked, this, &OverviewPage::exportBackupRequested);
		else if (a.kind == AttentionItem::notLoggedIn || a.kind == AttentionItem::serverBackup)
			connect(b, &QPushButton::clicked, this, &OverviewPage::openServerRequested);
		else
			connect(b, &QPushButton::clicked, this, [this, hash]() { emit openLicenseRequested(hash); });
	}
	v->addLayout(att);

	// ---- server box
	if (online)
	{
		v->addWidget(label("SERVER", "h2"));
		const QJsonObject st = m_online->statusDoc();
		const OnlineAdmin::ConnectionRecord test = m_online->lastConnectionTest();
		QFormLayout* srv = new QFormLayout;
		srv->setHorizontalSpacing(24);
		srv->addRow("Instance", label(m_online->instance()));
		srv->addRow("URL", label(d.serverUrl.isEmpty() ? QString("(not set)") : d.serverUrl));
		srv->addRow("Last deployment", label(st.contains("lastDeployment") && !st.value("lastDeployment").toString().isEmpty() ? st.value("lastDeployment").toString() : QString("not known (read the status on the Server page)")));
		srv->addRow("Last connection test", label(test.done ? QString(test.ok ? "OK: " : "Failed: ") + test.text + " (" + test.at.left(16).replace('T', ' ') + " UTC)" : QString("not run in this session")));
		v->addLayout(srv);
		QPushButton* open = new QPushButton("Open server page");
		v->addWidget(open, 0, Qt::AlignLeft);
		connect(open, &QPushButton::clicked, this, &OverviewPage::openServerRequested);
	}

	// ---- expiry list
	v->addWidget(label("EXPIRY LIST", "h2"));
	QHBoxLayout* win = new QHBoxLayout;
	win->addWidget(label("Expires within", nullptr, false));
	QButtonGroup* group = new QButtonGroup(w);
	for (int days : {30, 60, 90})
	{
		QRadioButton* r = new QRadioButton(QString("%1 days").arg(days));
		r->setChecked(days == m_window);
		group->addButton(r);
		win->addWidget(r);
		connect(r, &QRadioButton::toggled, this, [this, days](bool on) {
			if (on && m_window != days)
				setExpiryWindow(days);
		});
	}
	win->addStretch(1);
	v->addLayout(win);
	const QList<ExpiryRow> rows = expiryList(d, snap, m_window);
	QTableWidget* table = PageUtil::makeTable({"Customer", "Kind", "Template", "Valid until", "Days left", "State", ""}, 0);
	table->setSelectionMode(QAbstractItemView::NoSelection);
	table->setAccessibleName("Expiry list");
	table->horizontalHeader()->setSectionResizeMode(6, QHeaderView::Fixed);   // room for the action button
	table->setColumnWidth(6, 200);
	for (const ExpiryRow& r : rows)
	{
		const int row = table->rowCount();
		table->insertRow(row);
		const QStringList cells = {r.customer, r.kind, r.templateName, PageUtil::dateOnly(r.validUntil), QString::number(r.daysLeft), stateText(r.state)};
		for (int col = 0; col < cells.size(); ++col)
			table->setItem(row, col, new QTableWidgetItem(cells.at(col)));
		QPushButton* b = new QPushButton(r.kind == "online" ? "Extend..." : "Re-issue with new end...");
		b->setAccessibleName(QString("Extend the license of %1").arg(r.customer));
		b->setEnabled(!m_online->busy());
		const QString hash = r.hash;
		connect(b, &QPushButton::clicked, this, [this, hash]() { emit extendRequested(hash); });
		table->setCellWidget(row, 6, b);
	}
	if (rows.isEmpty())
		v->addWidget(label(QString("No license ends within %1 days.").arg(m_window), "muted"));
	else
	{
		table->setFixedHeight(36 + 34 * qMin(rows.size(), 10));
		table->verticalHeader()->setDefaultSectionSize(34);
		v->addWidget(table);
	}
	v->addStretch(1);
	PageUtil::setDetail(m_area, w);
}

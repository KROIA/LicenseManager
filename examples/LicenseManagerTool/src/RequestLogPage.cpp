#include "RequestLogPage.h"

#include "OnlineAdmin.h"
#include "PageUtil.h"
#include "Session.h"

#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QSet>
#include <QTableWidget>
#include <QVBoxLayout>

using namespace LicenseTool;
using PageUtil::label;

namespace
{
	const int kMaxShown = 5000;   // rows of the table (newest first); the summary counts all filtered rows

	// Sorts numbers as numbers and everything else as text.
	QTableWidgetItem* item(const QString& text, qint64 number = -1)
	{
		QTableWidgetItem* it = new QTableWidgetItem(text);
		if (number >= 0)
			it->setData(Qt::DisplayRole, number);
		return it;
	}
}

RequestLogPage::RequestLogPage(Session* session, OnlineAdmin* online, QWidget* parent)
	: QFrame(parent), m_session(session), m_online(online)
{
	setObjectName("page");
	m_status = label(QString(), "muted");
	m_count = label(QString(), "muted");
	m_license = new QLineEdit;
	m_license->setPlaceholderText("License (customer, product key or hash)");
	m_license->setAccessibleName("Filter license");
	m_hardware = new QLineEdit;
	m_hardware->setPlaceholderText("Hardware id (start)");
	m_hardware->setAccessibleName("Filter hardware id");
	m_result = new QComboBox;
	m_result->setAccessibleName("Filter result");
	m_from = new QLineEdit;
	m_from->setPlaceholderText("From (YYYY-MM-DD)");
	m_from->setAccessibleName("Filter from");
	m_to = new QLineEdit;
	m_to->setPlaceholderText("To (YYYY-MM-DD)");
	m_to->setAccessibleName("Filter to");
	m_summary = PageUtil::makeTable({"License", "Requests", "Hardware ids", "no_seats", "not_listed", "Last request"});
	m_summary->setSortingEnabled(true);
	m_summary->setMinimumHeight(200);
	m_rows = PageUtil::makeTable({"Time (UTC)", "License", "Hardware id", "Endpoint", "Result"}, 1);
	m_rows->setSortingEnabled(true);
	m_rows->setMinimumHeight(300);

	QHBoxLayout* filters = new QHBoxLayout;
	filters->addWidget(m_license, 2);
	filters->addWidget(m_hardware, 2);
	filters->addWidget(m_result, 1);
	filters->addWidget(m_from, 1);
	filters->addWidget(m_to, 1);
	QVBoxLayout* top = new QVBoxLayout(this);
	top->setContentsMargins(20, 16, 20, 16);
	top->addWidget(label("Request log", "h1"));
	top->addWidget(label("Every lease, release and status request the server answered, refused ones included (no IP address). The tool downloads it when "
						 "the project opens, stores it encrypted next to the project and clears it on the server. Many hardware ids or many no_seats / not_listed "
						 "for one license point to a shared key.", "muted"));
	top->addWidget(m_status);
	top->addLayout(filters);
	top->addWidget(label("PER LICENSE", "h2"));
	top->addWidget(m_summary, 1);
	top->addWidget(label("REQUESTS", "h2"));
	top->addWidget(m_count);
	top->addWidget(m_rows, 2);

	for (QLineEdit* e : {m_license, m_hardware, m_from, m_to})
		connect(e, &QLineEdit::textChanged, this, &RequestLogPage::refresh);
	connect(m_result, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &RequestLogPage::refresh);
	connect(online, &OnlineAdmin::requestLogChanged, this, &RequestLogPage::refresh);
	connect(session, &Session::opened, this, &RequestLogPage::refresh);
	connect(session, &Session::closed, this, &RequestLogPage::refresh);
	connect(session, &Session::changed, this, &RequestLogPage::refresh);
	refresh();
}

void RequestLogPage::refresh()
{
	const QList<LogRow>& all = m_online->requestLog().rows();
	QString status = m_online->logStatus();
	if (m_online->logLost() > 0)
		status += (status.isEmpty() ? "" : "  ") + QString("%1 log entries were lost: open the tool more often or raise the request log size on the Server page.").arg(m_online->logLost());
	m_status->setText(!m_session->isOpen() ? QString() : (all.isEmpty() ? "No requests stored. " : QString("%1 requests stored. ").arg(all.size())) + status);

	// The results offered by the filter are the ones that occur.
	const QString wantedResult = m_result->currentText();
	QStringList results;
	for (const LogRow& r : all)
		if (!results.contains(r.result))
			results.append(r.result);
	results.sort();
	if (m_result->count() != results.size() + 1)
	{
		QSignalBlocker b(m_result);
		m_result->clear();
		m_result->addItem("All results");
		m_result->addItems(results);
		const int i = m_result->findText(wantedResult);
		m_result->setCurrentIndex(i < 0 ? 0 : i);
	}

	// What a license is called: its customer, else its hash.
	QMap<QString, QString> names;
	if (m_session->isOpen())
		for (const LicenseRecord& l : m_session->document().licenses)
		{
			QString who = "(unassigned)";
			for (const Customer& c : m_session->document().customers)
				if (c.id == l.customerId)
					who = c.name.isEmpty() ? c.company : c.name;
			names[l.hash] = who + " " + l.hash.left(8);
		}
	auto nameOf = [&names](const QString& hash) { return names.value(hash, hash.isEmpty() ? QString("(no license)") : "unknown " + hash.left(8)); };

	const QString lic = m_license->text().trimmed().toLower(), hw = m_hardware->text().trimmed().toLower();
	const QString from = m_from->text().trimmed(), to = m_to->text().trimmed();
	const QString result = m_result->currentIndex() > 0 ? m_result->currentText() : QString();
	QList<LogRow> shown;
	for (const LogRow& r : all)
	{
		if (!lic.isEmpty() && !nameOf(r.hash).toLower().contains(lic) && !r.hash.startsWith(lic))
			continue;
		if (!hw.isEmpty() && !r.hardwareId.startsWith(hw))
			continue;
		if (!result.isEmpty() && r.result != result)
			continue;
		if (!from.isEmpty() && r.at.left(from.size()) < from)
			continue;
		if (!to.isEmpty() && r.at.left(to.size()) > to)   // an end date includes that day
			continue;
		shown.append(r);
	}

	m_summary->setSortingEnabled(false);
	m_summary->setRowCount(0);
	const QMap<QString, LogSummary> sums = summarize(shown);
	for (auto it = sums.begin(); it != sums.end(); ++it)
	{
		const int row = m_summary->rowCount();
		m_summary->insertRow(row);
		m_summary->setItem(row, 0, item(nameOf(it.key())));
		m_summary->setItem(row, 1, item(QString::number(it->requests), it->requests));
		m_summary->setItem(row, 2, item(QString::number(it->hardware.size()), it->hardware.size()));
		m_summary->setItem(row, 3, item(QString::number(it->noSeats), it->noSeats));
		m_summary->setItem(row, 4, item(QString::number(it->notListed), it->notListed));
		m_summary->setItem(row, 5, item(QString(it->lastAt.left(16)).replace('T', ' ')));
	}
	m_summary->setSortingEnabled(true);
	m_summary->sortByColumn(2, Qt::DescendingOrder);   // most hardware ids first

	m_rows->setSortingEnabled(false);
	m_rows->setRowCount(0);
	const int n = qMin<int>(shown.size(), kMaxShown);
	m_rows->setRowCount(n);
	for (int i = 0; i < n; ++i)
	{
		const LogRow& r = shown[shown.size() - 1 - i];   // newest first
		m_rows->setItem(i, 0, item(QString(r.at.left(19)).replace('T', ' ')));
		m_rows->setItem(i, 1, item(nameOf(r.hash)));
		m_rows->setItem(i, 2, item(r.hardwareId));
		m_rows->setItem(i, 3, item(r.endpoint));
		m_rows->setItem(i, 4, item(r.result));
	}
	m_rows->setSortingEnabled(true);
	m_count->setText(QString("%1 of %2 requests match%3").arg(shown.size()).arg(all.size())
					 .arg(shown.size() > kMaxShown ? QString("; the newest %1 are listed").arg(kMaxShown) : QString()));
}

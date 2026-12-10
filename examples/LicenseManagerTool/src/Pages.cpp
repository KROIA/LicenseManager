#include "Pages.h"

#include "Session.h"

#include <QDateTime>
#include <QFormLayout>
#include <QLabel>
#include <QVBoxLayout>

static QLabel* heading(const QString& text)
{
	QLabel* l = new QLabel(text);
	l->setObjectName("h1");
	return l;
}

OverviewPage::OverviewPage(Session* session, QWidget* parent)
	: QFrame(parent), m_session(session)
{
	setObjectName("page");
	auto value = []() { QLabel* l = new QLabel; l->setTextInteractionFlags(Qt::TextSelectableByMouse); l->setWordWrap(true); return l; };
	m_app = value();
	m_modes = value();
	m_customers = value();
	m_licenses = value();
	m_file = value();
	m_backup = value();

	QFormLayout* form = new QFormLayout;
	form->setHorizontalSpacing(24);
	form->setVerticalSpacing(8);
	form->addRow("Application", m_app);
	form->addRow("Modes", m_modes);
	form->addRow("Customers", m_customers);
	form->addRow("Licenses", m_licenses);
	form->addRow("Project file", m_file);
	form->addRow("Last backup", m_backup);

	QLabel* note = new QLabel("Expiry list, seat usage and backup reminders follow in a later stage.");
	note->setObjectName("muted");

	QVBoxLayout* top = new QVBoxLayout(this);
	top->setContentsMargins(20, 16, 20, 16);
	top->addWidget(heading("Overview"));
	top->addSpacing(6);
	top->addLayout(form);
	top->addSpacing(12);
	top->addWidget(note);
	top->addStretch(1);

	connect(session, &Session::opened, this, &OverviewPage::refresh);
	connect(session, &Session::changed, this, &OverviewPage::refresh);
	connect(session, &Session::closed, this, &OverviewPage::refresh);
	refresh();
}

void OverviewPage::refresh()
{
	if (!m_session->isOpen())
	{
		for (QLabel* l : {m_app, m_modes, m_customers, m_licenses, m_file, m_backup})
			l->clear();
		return;
	}
	const LicenseTool::ProjectDocument& d = m_session->document();
	QStringList modes;
	if (d.offlineMode) modes << "Offline";
	if (d.onlineMode) modes << "Online";
	m_app->setText(d.name);
	m_modes->setText(modes.join(", "));
	m_customers->setText(QString::number(d.customers.size()));
	m_licenses->setText(QString::number(d.licenses.size()));
	m_file->setText(m_session->path());
	// The store writes UTC without a zone suffix: parse as UTC (Qt 5 and 6).
	QDateTime t = QDateTime::fromString(d.lastBackup + "Z", Qt::ISODate).toUTC();
	m_backup->setText(t.isValid() ? t.toLocalTime().toString("yyyy-MM-dd HH:mm") : "never");
}

PlaceholderPage::PlaceholderPage(const QString& title, const QString& stageText, QWidget* parent)
	: QFrame(parent)
{
	setObjectName("page");
	QLabel* text = new QLabel(stageText);
	text->setObjectName("muted");
	text->setWordWrap(true);
	QVBoxLayout* top = new QVBoxLayout(this);
	top->setContentsMargins(20, 16, 20, 16);
	top->addWidget(heading(title));
	top->addWidget(text);
	top->addStretch(1);
}

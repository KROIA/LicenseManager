#include "DiagnosticsPage.h"

#include "AppSettingsImpl.h"
#include "FileCheckReport.h"
#include "OnlineAdmin.h"
#include "OverviewOps.h"
#include "PageUtil.h"
#include "Session.h"

#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QStandardPaths>
#include <QVBoxLayout>

using namespace LicenseTool;
using PageUtil::label;

DiagnosticsPage::DiagnosticsPage(Session* session, OnlineAdmin* online, QWidget* parent)
	: QFrame(parent), m_session(session), m_online(online)
{
	setObjectName("page");
	m_query = new QLineEdit;
	m_query->setPlaceholderText("Product key, hash or hardware id prefix, request code, customer");
	m_query->setAccessibleName("Support lookup");
	m_lookup = new QPushButton("Look up");
	m_lookup->setObjectName("primary");
	m_results = new QWidget;
	m_resultsLayout = new QVBoxLayout(m_results);
	m_resultsLayout->setContentsMargins(0, 0, 0, 0);
	m_machine = new QLineEdit;
	m_machine->setPlaceholderText("Optional: hardware id (64 characters) or request code of a PC to compare with the file's binding");
	m_machine->setAccessibleName("Machine to compare");
	m_file = new QPushButton("Choose license file...");
	m_fileResult = label(QString(), "muted");
	m_fileResult->setTextInteractionFlags(Qt::TextSelectableByMouse);
	m_test = new QPushButton("Run connection test");
	m_testResult = label(QString(), "muted");
	m_consistency = label(QString(), "muted");
	m_linked = new QPushButton("Show linked");
	m_serverOnly = new QPushButton("Show server only");
	m_localOnly = new QPushButton("Show local only");

	QHBoxLayout* q = new QHBoxLayout;
	q->addWidget(m_query, 1);
	q->addWidget(m_lookup);
	QVBoxLayout* left = new QVBoxLayout;
	left->addWidget(label("SUPPORT LOOKUP", "h2"));
	left->addLayout(q);
	left->addWidget(label("Finds the license by product key, hash, hardware id, request code or customer text and says in plain words why it does or does not work.", "muted"));
	left->addWidget(m_results);
	left->addStretch(1);

	QHBoxLayout* cons = new QHBoxLayout;
	cons->addWidget(m_linked);
	cons->addWidget(m_serverOnly);
	cons->addWidget(m_localOnly);
	cons->addStretch(1);
	QVBoxLayout* right = new QVBoxLayout;
	right->addWidget(label("LICENSE FILE CHECK", "h2"));
	right->addWidget(label("Checks a license file or a cached lease (at most 256 KB) against the keys and definitions of this project.", "muted"));
	right->addWidget(m_machine);
	right->addWidget(m_file, 0, Qt::AlignLeft);
	right->addWidget(m_fileResult);
	right->addWidget(label("CONNECTION TEST", "h2"));
	right->addWidget(m_test, 0, Qt::AlignLeft);
	right->addWidget(m_testResult);
	right->addWidget(label("CONSISTENCY WITH THE SERVER", "h2"));
	right->addWidget(m_consistency);
	right->addLayout(cons);
	right->addStretch(1);

	QWidget* content = new QWidget;
	QHBoxLayout* cols = new QHBoxLayout(content);
	cols->setContentsMargins(20, 16, 20, 16);
	cols->setSpacing(24);
	QVBoxLayout* lw = new QVBoxLayout;
	lw->addWidget(label("Diagnostics", "h1"));
	lw->addLayout(left);
	cols->addLayout(lw, 1);
	cols->addLayout(right, 1);
	QScrollArea* area = PageUtil::makeDetailArea();
	area->setWidget(content);
	QVBoxLayout* top = new QVBoxLayout(this);
	top->setContentsMargins(0, 0, 0, 0);
	top->addWidget(area);

	connect(m_lookup, &QPushButton::clicked, this, [this]() { lookup(m_query->text()); });
	connect(m_query, &QLineEdit::returnPressed, this, [this]() { lookup(m_query->text()); });
	connect(m_file, &QPushButton::clicked, this, &DiagnosticsPage::chooseFile);
	connect(m_test, &QPushButton::clicked, this, [this]() { m_online->startConnectionTest(this); });
	connect(m_linked, &QPushButton::clicked, this, [this]() { emit showLinkRequested(static_cast<int>(LinkState::linked)); });
	connect(m_serverOnly, &QPushButton::clicked, this, [this]() { emit showLinkRequested(static_cast<int>(LinkState::serverOnly)); });
	connect(m_localOnly, &QPushButton::clicked, this, [this]() { emit showLinkRequested(static_cast<int>(LinkState::localOnly)); });
	connect(session, &Session::opened, this, [this]() { m_query->clear(); m_fileResult->clear(); lookup(QString()); refresh(); });
	connect(session, &Session::closed, this, [this]() { m_query->clear(); m_fileResult->clear(); lookup(QString()); refresh(); });
	connect(session, &Session::changed, this, &DiagnosticsPage::refresh);
	connect(online, &OnlineAdmin::snapshotChanged, this, &DiagnosticsPage::refresh);
	connect(online, &OnlineAdmin::connectionTestChanged, this, &DiagnosticsPage::refresh);
	refresh();
}

void DiagnosticsPage::refresh()
{
	const bool open = m_session->isOpen();
	const bool online = open && m_session->document().onlineMode;
	for (QWidget* w : {static_cast<QWidget*>(m_test), static_cast<QWidget*>(m_testResult), static_cast<QWidget*>(m_consistency), static_cast<QWidget*>(m_linked),
					   static_cast<QWidget*>(m_serverOnly), static_cast<QWidget*>(m_localOnly)})
		w->setVisible(online);
	m_file->setEnabled(open);
	m_lookup->setEnabled(open);
	m_test->setEnabled(online && !m_online->connectionTestRunning());
	const OnlineAdmin::ConnectionRecord t = m_online->lastConnectionTest();
	m_testResult->setText(m_online->connectionTestRunning() ? "Testing..." : t.done ? (t.ok ? "OK: " : "Failed: ") + t.text : QString("Not run in this session."));
	if (!online)
	{
		showResults(m_lastQuery);
		return;
	}
	const ServerSnapshot* snap = m_online->hasSnapshot() ? &m_online->snapshot() : nullptr;
	const OverviewCounts c = overviewCounts(m_session->document(), snap);
	m_consistency->setText(snap ? QString("%1 linked, %2 server only, %3 local only (server read %4 UTC).")
									.arg(c.linked).arg(c.serverOnly).arg(c.localOnly).arg(QString(snap->readAt.left(16)).replace('T', ' '))
								: QString("The server was not read yet. Press \"Refresh from server\" on the Licenses page."));
	for (QPushButton* b : {m_linked, m_serverOnly, m_localOnly})
		b->setEnabled(snap != nullptr);
	showResults(m_lastQuery);   // the verdicts follow the project and the server view
}

void DiagnosticsPage::lookup(const QString& text)
{
	m_query->setText(text);
	m_lastQuery = text;
	showResults(text);
}

void DiagnosticsPage::showResults(const QString& text)
{
	while (QLayoutItem* it = m_resultsLayout->takeAt(0))
	{
		delete it->widget();
		delete it;
	}
	if (!m_session->isOpen() || text.trimmed().isEmpty())
		return;
	const ProjectDocument& doc = m_session->document();
	const ServerSnapshot* snap = doc.onlineMode && m_online->hasSnapshot() ? &m_online->snapshot() : nullptr;
	const QList<SupportHit> hits = diagnosticsHits(doc, snap, text);
	if (hits.isEmpty())
	{
		m_resultsLayout->addWidget(label("No match in the project" + QString(snap ? " or on the server." : "."), "warn"));
		return;
	}
	for (const SupportHit& h : hits)
	{
		const Verdict v = verdictFor(doc, snap, h.hash, h.hardwareId);
		QFrame* card = new QFrame;
		card->setObjectName("card");
		QVBoxLayout* l = new QVBoxLayout(card);
		l->setSpacing(4);
		const char* level = v.level == Verdict::crit ? "crit" : v.level == Verdict::warn ? "warn" : "h1";
		l->addWidget(label(v.title, level));
		l->addWidget(label("Customer: " + v.customer + "  |  License: " + v.license + "  |  Found by: " + h.reason));
		l->addWidget(label("Hash: " + v.hash.left(16) + "...", "mono", false));
		l->addWidget(label("Application, license check: " + v.appCheck + (v.appServer.isEmpty() ? QString() : "  |  server answer: " + v.appServer)));
		for (const QString& m : v.machines)
			l->addWidget(label("Machine " + m, "mono", false));
		if (!v.note.isEmpty())
			l->addWidget(label(v.note, "muted"));
		QPushButton* open = new QPushButton("Open license");
		const QString hash = v.hash;
		connect(open, &QPushButton::clicked, this, [this, hash]() { emit openLicenseRequested(hash); });
		l->addWidget(open, 0, Qt::AlignLeft);
		m_resultsLayout->addWidget(card);
	}
}

void DiagnosticsPage::chooseFile()
{
	if (!m_session->isOpen())
		return;
	const QString start = m_prefs && !m_prefs->lastFolder.isEmpty() ? m_prefs->lastFolder : QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
	const QString path = QFileDialog::getOpenFileName(this, "Check a license file", start, "License file (*.lic);;All files (*)");
	if (path.isEmpty())
		return;
	if (m_prefs)
	{
		m_prefs->lastFolder = QFileInfo(path).absolutePath();
		m_prefs->save();
	}
	m_fileResult->setText(checkLicenseFileAt(m_session->document(), path, m_machine->text()).text);
	m_machine->clear();   // a request code holds a machine key
}

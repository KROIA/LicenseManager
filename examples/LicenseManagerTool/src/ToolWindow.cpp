#include "ToolWindow.h"

#include "CustomersPage.h"
#include "DiagnosticsPage.h"
#include "LogAnalysisPage.h"
#include "RequestLogPage.h"
#include "OverviewOps.h"
#include "OverviewPage.h"
#include "Dialogs.h"
#include "LicensesPage.h"
#include "OnlineAdmin.h"
#include "Pages.h"
#include "ChecksPage.h"
#include "CodeGen.h"
#include "CodePage.h"
#include "PropertiesPage.h"
#include "ProjectImport.h"
#include "ServerPage.h"
#include "ProjectOps.h"
#include "WelcomePage.h"
#include "Theme.h"
#include "ToolRules.h"

#include <QAbstractSpinBox>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QCloseEvent>
#include <QKeyEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStatusBar>
#include <QVBoxLayout>

using LicenseTool::ProjectDocument;
using LicenseTool::ProjectStore;

static const char* kPageNames[ToolWindow::PageCount] = {"Overview", "Customers", "Licenses", "Properties and templates", "Checks", "Server", "Code", "Diagnostics", "Request log", "Log analysis"};

ToolWindow::ToolWindow(Preferences& prefs, QWidget* parent)
	: QMainWindow(parent), m_prefs(prefs)
{
	setWindowTitle("License Manager Tool");
	// Fits a 1366x768 screen; a page that needs more room scrolls (see the scroll areas around the pages).
	setMinimumSize(900, 600);
	{
		const QRect avail = screen() ? screen()->availableGeometry() : QRect(0, 0, 1280, 800);
		resize(qMin(1800, avail.width() - 40), qMin(760, avail.height() - 40));
	}

	m_root = new QStackedWidget;
	m_start = new WelcomePage;
	m_projectView = new QWidget;
	buildProjectView(m_projectView);
	m_root->addWidget(m_start);
	m_root->addWidget(m_projectView);
	setCentralWidget(m_root);

	m_status = new QLabel;
	statusBar()->addWidget(m_status, 1);
	buildMenus();

	auto clearSearch = [this]() {
		m_search->blockSignals(true);
		m_search->clear();
		m_search->blockSignals(false);
		m_results->clear();
		m_results->hide();
	};
	connect(&m_session, &Session::opened, this, clearSearch);
	connect(&m_session, &Session::closed, this, clearSearch);
	connect(&m_session, &Session::opened, this, &ToolWindow::refreshState);
	connect(&m_session, &Session::closed, this, &ToolWindow::refreshState);
	connect(&m_session, &Session::opened, this, &ToolWindow::checkBackupBar);
	connect(&m_session, &Session::closed, this, [this]() { m_backupBar->hide(); });
	connect(&m_session, &Session::opened, m_online, &OnlineAdmin::projectChanged);
	connect(&m_session, &Session::closed, m_online, &OnlineAdmin::projectChanged);
	connect(&m_session, &Session::changed, this, &ToolWindow::refreshState);
	connect(m_online, &OnlineAdmin::requestLogChanged, this, &ToolWindow::updateLogNav);   // per downloaded batch: only the entry, not the whole state
	connect(m_start, &WelcomePage::newRequested, this, &ToolWindow::newProject);
	connect(m_start, &WelcomePage::openRequested, this, &ToolWindow::openProject);
	connect(m_start, &WelcomePage::openRecentRequested, this, &ToolWindow::openPath);
	connect(m_start, &WelcomePage::removeRecentRequested, this, [this](const QString& p) {
		m_prefs.recent = LicenseTool::recentRemove(m_prefs.recent, p);
		m_prefs.save();
		refreshRecent();
	});
	connect(m_start, &WelcomePage::importOldRequested, this, [this]() { importProject(true); });
	connect(m_start, &WelcomePage::importKeysRequested, this, [this]() { importProject(false); });

	setDark(m_prefs.dark);
	refreshRecent();
	refreshState();
}

ToolWindow::~ToolWindow()
{
	qApp->removeEventFilter(this);
	disconnect(qApp, nullptr, this, nullptr);
}

void ToolWindow::buildProjectView(QWidget* view)
{
	// Top bar
	QFrame* bar = new QFrame;
	bar->setObjectName("topbar");
	bar->setFixedHeight(46);
	m_projectName = new QLabel;
	m_projectName->setObjectName("project");
	m_projectName->setMinimumWidth(170);
	m_dirtyMarker = new QLabel("\u25CF Unsaved changes");   // text plus symbol, not colour alone
	m_dirtyMarker->setObjectName("chipWarn");
	QLineEdit* search = new QLineEdit;
	m_search = search;
	search->setPlaceholderText("Search customer, product key, hash or hardware id (Ctrl+F)");
	search->setMaximumWidth(480);
	search->setClearButtonEnabled(true);
	search->setAccessibleName("Search");
	search->installEventFilter(this);
	// Login state of Cloudflare; a click reads it again (and asks for the scripts folder the first time).
	m_online = new OnlineAdmin(&m_session, &m_prefs, this);
	m_cloud = new QPushButton("Cloudflare: not checked");
	m_cloud->setAccessibleName("Cloudflare login state");
	QPushButton* login = m_cloud;
	m_themeButton = new QPushButton;
	QPushButton* lock = new QPushButton("Lock");
	lock->setObjectName("lockButton");
	m_dirtyMarker->setProperty("testId", "dirtyMarker");
	m_projectName->setProperty("testId", "projectName");
	lock->setToolTip("Lock project (Ctrl+L)");
	QHBoxLayout* barLayout = new QHBoxLayout(bar);
	barLayout->setContentsMargins(12, 0, 12, 0);
	barLayout->setSpacing(10);
	barLayout->addWidget(m_projectName);
	barLayout->addWidget(m_dirtyMarker);
	barLayout->addWidget(search, 1);
	barLayout->addStretch(1);
	barLayout->addWidget(login);
	barLayout->addWidget(m_themeButton);
	barLayout->addWidget(lock);
	barLayout->setAlignment(m_dirtyMarker, Qt::AlignVCenter);
	barLayout->setAlignment(login, Qt::AlignVCenter);

	// Navigation and pages
	m_nav = new QListWidget;
	m_nav->setObjectName("nav");
	m_nav->setFixedWidth(190);
	m_nav->setAccessibleName("Navigation");
	m_pages = new QStackedWidget;
	const QString stage[PageCount] = {
		QString(), "Customer records follow in stage 3.", "Offline licenses follow in stage 3, online licenses in stage 5.",
		"Property definitions and templates follow in stage 3.", QString(), "Server status, setup and settings follow in stage 6.",
		QString(), "Diagnostics follow in a later stage.", QString(), QString()};
	for (int i = 0; i < PageCount; ++i)
	{
		m_nav->addItem(kPageNames[i]);
		QWidget* page = nullptr;
		switch (i)
		{
		case Overview: page = m_overview = new OverviewPage(&m_session, m_online); break;
		case Diagnostics: page = m_diag = new DiagnosticsPage(&m_session, m_online); break;
		case RequestLog: page = new RequestLogPage(&m_session, m_online); break;
		case LogAnalysis: page = m_logAnalysis = new LogAnalysisPage(&m_session, m_online); break;
		case Customers: page = m_customers = new CustomersPage(&m_session); break;
		case Licenses: page = m_licenses = new LicensesPage(&m_session); break;
		case Properties: page = m_properties = new PropertiesPage(&m_session); break;
		case Server: page = m_server = new ServerPage(&m_session, m_online); break;
		case Checks: page = new ChecksPage(&m_session); break;
		case Code: page = new CodePage(&m_session); break;
		default: page = new PlaceholderPage(kPageNames[i], stage[i]); break;
		}
		// A page keeps at least its minimum size: a smaller window scrolls instead of squeezing its rows together.
		QScrollArea* scroll = new QScrollArea;
		scroll->setWidgetResizable(true);
		scroll->setFrameShape(QFrame::NoFrame);
		scroll->setWidget(page);
		m_pages->addWidget(scroll);
	}
	m_licenses->setPreferences(&m_prefs);
	m_licenses->setOnline(m_online);
	connect(m_online, &OnlineAdmin::statusChanged, this, &ToolWindow::updateCloudChip);
	connect(m_online, &OnlineAdmin::openServerPageRequested, this, [this]() { showPage(Server); });
	connect(m_cloud, &QPushButton::clicked, this, [this]() {
		m_online->checkStatus(this, true);
		if (!m_online->statusDetail().isEmpty() && !m_online->loggedIn() && m_online->statusText() != "Cloudflare: checking...")
			QMessageBox::information(this, "Cloudflare", m_online->statusDetail());
	});
	m_diag->setPreferences(&m_prefs);
	auto openLicense = [this](const QString& hash) { showPage(Licenses); m_licenses->selectLicense(hash); };
	connect(m_overview, &OverviewPage::openLicenseRequested, this, openLicense);
	connect(m_overview, &OverviewPage::extendRequested, this, [this](const QString& hash) { showPage(Licenses); m_licenses->extendLicense(hash); });
	connect(m_overview, &OverviewPage::exportBackupRequested, this, &ToolWindow::exportBackup);
	connect(m_overview, &OverviewPage::openServerRequested, this, [this]() { showPage(Server); });
	connect(m_diag, &DiagnosticsPage::openLicenseRequested, this, openLicense);
	connect(m_diag, &DiagnosticsPage::showLinkRequested, this, [this](int link) { showPage(Licenses); m_licenses->showLink(link); });
	connect(m_customers, &CustomersPage::openLicenseRequested, this, [this](const QString& hash) { showPage(Licenses); m_licenses->selectLicense(hash); });
	connect(m_customers, &CustomersPage::newLicenseRequested, this, [this](const QString& id) { showPage(Licenses); m_licenses->newLicense(id, QString()); });
	connect(m_licenses, &LicensesPage::openCustomerRequested, this, [this](const QString& id) { showPage(Customers); m_customers->selectCustomer(id); });
	connect(m_properties, &PropertiesPage::newLicenseRequested, this, [this](const QString& tpl) { showPage(Licenses); m_licenses->newLicense(QString(), tpl); });
	m_nav->setCurrentRow(Overview);
	connect(m_nav, &QListWidget::currentRowChanged, m_pages, &QStackedWidget::setCurrentIndex);

	QHBoxLayout* body = new QHBoxLayout;
	body->setContentsMargins(0, 0, 0, 0);
	body->setSpacing(0);
	body->addWidget(m_nav);
	body->addWidget(m_pages, 1);
	QVBoxLayout* v = new QVBoxLayout(view);
	v->setContentsMargins(0, 0, 0, 0);
	v->setSpacing(0);
	v->addWidget(bar);
	// Backup reminder: a bar shown once per opened project when the backup is overdue (spec 5.2, 13).
	QFrame* banner = new QFrame;
	banner->setObjectName("banner");
	m_backupBar = banner;
	m_backupText = new QLabel;
	m_backupText->setTextFormat(Qt::PlainText);
	QPushButton* bannerExport = new QPushButton("Export backup...");
	QPushButton* bannerHide = new QPushButton("Dismiss");
	QHBoxLayout* bl = new QHBoxLayout(banner);
	bl->setContentsMargins(12, 6, 12, 6);
	bl->addWidget(m_backupText, 1);
	bl->addWidget(bannerExport);
	bl->addWidget(bannerHide);
	banner->hide();
	connect(bannerExport, &QPushButton::clicked, this, &ToolWindow::exportBackup);
	connect(bannerHide, &QPushButton::clicked, banner, &QWidget::hide);
	v->addWidget(banner);
	v->addLayout(body, 1);

	m_results = new QListWidget(view);
	m_results->setAccessibleName("Search results");
	m_results->hide();
	connect(search, &QLineEdit::textChanged, this, &ToolWindow::runSearch);
	connect(search, &QLineEdit::returnPressed, this, [this]() { if (m_results->isVisible() && m_results->count() > 0 && (m_results->item(0)->flags() & Qt::ItemIsEnabled)) jumpToResult(m_results->item(0)->data(Qt::UserRole).toString()); });
	connect(m_results, &QListWidget::itemActivated, this, [this](QListWidgetItem* it) { jumpToResult(it->data(Qt::UserRole).toString()); });
	qApp->installEventFilter(this);
	// Focus moving elsewhere (Tab, another window) also closes the results.
	connect(qApp, &QApplication::focusChanged, this, [this](QWidget*, QWidget* now) {
		if (m_results->isVisible() && now != m_search && now != m_results && !(now && m_results->isAncestorOf(now)))
			m_results->hide();
	});
	QAction* find = new QAction(this);
	find->setShortcut(QKeySequence::Find);
	connect(find, &QAction::triggered, this, [this]() { m_search->setFocus(); m_search->selectAll(); });
	addAction(find);
	connect(lock, &QPushButton::clicked, this, &ToolWindow::lockProject);
	connect(m_themeButton, &QPushButton::clicked, this, [this]() { m_actDark->toggle(); });
}

void ToolWindow::buildMenus()
{
	auto add = [this](QMenu* menu, const QString& text, const QKeySequence& key, void (ToolWindow::*slot)()) {
		QAction* a = menu->addAction(text, this, slot);
		a->setShortcut(key);
		return a;
	};
	QMenu* m = menuBar()->addMenu("&Project");
	m_actNew = add(m, "&New project...", QKeySequence::New, &ToolWindow::newProject);
	m_actOpen = add(m, "&Open project...", QKeySequence::Open, &ToolWindow::openProject);
	m->addSeparator();
	m_actSave = add(m, "&Save", QKeySequence::Save, &ToolWindow::saveProject);
	m_actLock = add(m, "&Lock", QKeySequence("Ctrl+L"), &ToolWindow::lockProject);
	m_actClose = add(m, "&Close project", QKeySequence(), &ToolWindow::closeProject);
	m->addSeparator();
	m_actPassword = add(m, "Change &password...", QKeySequence(), &ToolWindow::changePassword);
	m_actBackup = add(m, "&Export backup...", QKeySequence(), &ToolWindow::exportBackup);
	m->addSeparator();
	m->addAction("Import old &project...", this, [this]() { importProject(true); });
	m->addAction("Import &keys folder...", this, [this]() { importProject(false); });
	m->addSeparator();
	QAction* quit = m->addAction("&Quit", this, &QWidget::close);
	quit->setShortcut(QKeySequence("Ctrl+Q"));

	QMenu* v = menuBar()->addMenu("&View");
	m_actDark = v->addAction("&Dark theme");
	m_actDark->setCheckable(true);
	connect(m_actDark, &QAction::toggled, this, [this](bool dark) {
		setDark(dark);
		m_prefs.dark = dark;
		m_prefs.save();
	});
}

void ToolWindow::setDark(bool dark)
{
	Theme::apply(*qApp, dark);
	m_themeButton->setText(dark ? "Theme: dark" : "Theme: light");
	m_themeButton->setToolTip("Switch to the " + QString(dark ? "light" : "dark") + " theme");
	QSignalBlocker b(m_actDark);
	m_actDark->setChecked(dark);
}

void ToolWindow::showPage(int page)
{
	m_results->hide();
	m_nav->setCurrentRow(page);
}

void ToolWindow::checkBackupBar()
{
	int days = 0;
	const bool overdue = m_session.isOpen() && LicenseTool::backupOverdue(m_session.document(), QString(), &days);
	if (overdue)
		m_backupText->setText(QString("Backup overdue: the last backup is %1 days old and the project changed since.").arg(days));
	m_backupBar->setVisible(overdue);
}

void ToolWindow::updateCloudChip()
{
	m_cloud->setText(m_online->statusText());
	m_cloud->setToolTip(m_online->statusDetail().isEmpty() ? "Click to read the Cloudflare login state" : m_online->statusDetail());
}

void ToolWindow::refreshRecent()
{
	m_start->setRecent(m_prefs.recent);
}

void ToolWindow::updateLogNav()
{
	if (!m_session.isOpen())
		return;
	const LicenseTool::ProjectDocument& d = m_session.document();
	m_nav->item(LogAnalysis)->setHidden(!((d.onlineMode && d.requestLogMaxRows > 0) || !m_online->requestLog().rows().isEmpty()));
	if (m_nav->currentItem() && m_nav->currentItem()->isHidden())
		m_nav->setCurrentRow(Overview);
}

void ToolWindow::refreshState()
{
	const bool open = m_session.isOpen();
	m_root->setCurrentWidget(open ? m_projectView : m_start);
	for (QAction* a : {m_actSave, m_actLock, m_actClose, m_actPassword, m_actBackup})
		a->setEnabled(open);
	if (open)
	{
		const LicenseTool::ProjectDocument& d = m_session.document();
		m_projectName->setText(d.name);
		m_dirtyMarker->setVisible(m_session.isDirty());
		m_status->setText(m_session.path() + (m_session.isDirty() ? "   |   unsaved changes" : "   |   saved") +
						 (LicenseTool::isInsideGitWorkingTree(m_session.path()) ? "   |   WARNING: inside a git working tree, do not commit this file" : ""));
		// Modes: an offline-only project has no use for the server page.
		m_nav->item(Server)->setHidden(!d.onlineMode);
		m_cloud->setVisible(d.onlineMode);
		// Log analysis: while the server logs (online, size > 0) or when stored log data exists (old data stays viewable).
		updateLogNav();
		// Code page out of date (same rule as its note): orange entry.
		QListWidgetItem* codeItem = m_nav->item(Code);
		const bool outOfDate = !d.codeHash.isEmpty() && !LicenseTool::codeHashOf(d).isEmpty() && LicenseTool::codeHashOf(d) != d.codeHash;
		codeItem->setForeground(outOfDate ? QBrush(QColor(palette().window().color().lightness() < 128 ? "#e6b04a" : "#85560a")) : QBrush());
		codeItem->setToolTip(outOfDate ? "The C++ code is out of date: copy or save it again." : QString());
		if (m_nav->currentItem() && m_nav->currentItem()->isHidden())
			m_nav->setCurrentRow(Overview);
	}
	else
	{
		m_nav->setCurrentRow(Overview);
		m_status->setText("No project open");
		refreshRecent();
	}
}

bool ToolWindow::eventFilter(QObject* watched, QEvent* event)
{
	// The wheel over a combo box or spin box inside a scrollable area scrolls the area instead of changing the value.
	if (event->type() == QEvent::Wheel && (qobject_cast<QComboBox*>(watched) || qobject_cast<QAbstractSpinBox*>(watched)))
	{
		for (QWidget* p = static_cast<QWidget*>(watched)->parentWidget(); p; p = p->parentWidget())
			if (QAbstractScrollArea* area = qobject_cast<QAbstractScrollArea*>(p))
			{
				QCoreApplication::sendEvent(area->viewport(), event);
				return true;
			}
	}
	// A click outside the search field and its results closes the results.
	if (event->type() == QEvent::MouseButtonPress && m_results && m_results->isVisible())
	{
		QWidget* w = qobject_cast<QWidget*>(watched);
		if (w && w != m_results && !m_results->isAncestorOf(w) && w != m_search && !m_search->isAncestorOf(w))
			m_results->hide();
	}
	if (watched == m_search && event->type() == QEvent::KeyPress)
	{
		const int key = static_cast<QKeyEvent*>(event)->key();
		if (key == Qt::Key_Down && m_results->isVisible() && m_results->count() > 0)
		{
			m_results->setFocus();
			m_results->setCurrentRow(0);
			return true;
		}
		if (key == Qt::Key_Escape)
		{
			m_search->clear();
			return true;
		}
	}
	return QMainWindow::eventFilter(watched, event);
}

void ToolWindow::runSearch()
{
	m_results->clear();
	const QString q = m_search->text();
	if (!m_session.isOpen() || q.trimmed().isEmpty())
	{
		m_results->hide();
		return;
	}
	const ProjectDocument& doc = m_session.document();
	const LicenseTool::SearchResult r = LicenseTool::searchProject(doc, q);
	auto customerName = [&doc](const QString& id) {
		for (const LicenseTool::Customer& c : doc.customers)
			if (c.id == id)
				return c.name.isEmpty() ? c.company : c.name;
		return QString("(unassigned)");
	};
	for (const QString& id : r.customerIds)
	{
		QListWidgetItem* it = new QListWidgetItem("Customer: " + customerName(id));
		it->setData(Qt::UserRole, "c:" + id);
		m_results->addItem(it);
	}
	int licenses = 0;
	for (const QString& hash : r.licenseHashes)
		for (const LicenseTool::LicenseRecord& l : doc.licenses)
			if (l.hash == hash && licenses++ < 40)
			{
				QListWidgetItem* it = new QListWidgetItem("License: " + customerName(l.customerId) + ", " + l.kind +
														  (l.templateName.isEmpty() ? QString() : ", " + l.templateName) + ", " + LicenseTool::stateText(LicenseTool::licenseState(l)));
				it->setData(Qt::UserRole, "l:" + hash);
				m_results->addItem(it);
			}
	if (doc.onlineMode)
	{
		// Support lookup on the server view as well (hash prefix, hardware id of a machine, request code, product key).
		const bool snap = m_online->hasSnapshot();
		for (const LicenseTool::SupportHit& hit : LicenseTool::supportLookup(doc, snap ? &m_online->snapshot() : nullptr, q))
		{
			if (r.licenseHashes.contains(hit.hash) || licenses >= 40)
				continue;
			bool local = false;
			for (const LicenseTool::LicenseRecord& l : doc.licenses)
				local = local || l.hash == hit.hash;
			QListWidgetItem* it = new QListWidgetItem(QString("License (%1): %2%3").arg(local ? "online" : "server only", hit.hash.left(8) + "...",
				hit.hardwareId.isEmpty() ? QString() : ", machine " + hit.hardwareId.left(12) + "...") + ", " + hit.reason);
			it->setData(Qt::UserRole, "l:" + hit.hash);
			m_results->addItem(it);
			++licenses;
		}
	}
	if (m_results->count() == 0)
	{
		QListWidgetItem* it = new QListWidgetItem("No match.");
		it->setFlags(Qt::NoItemFlags);
		m_results->addItem(it);
	}
	const QPoint at = m_search->mapTo(m_projectView, QPoint(0, m_search->height() + 2));
	m_results->setGeometry(at.x(), at.y(), qMax(m_search->width(), 420), qMin(280, 12 + 28 * m_results->count()));
	m_results->raise();
	m_results->show();
}

void ToolWindow::jumpToResult(const QString& code)
{
	if (code.startsWith("c:") && !m_customers->confirmDiscard())   // the jump would replace the customer form
		return;
	m_search->blockSignals(true);
	m_search->clear();
	m_search->blockSignals(false);
	m_results->hide();
	if (code.startsWith("c:"))
	{
		showPage(Customers);
		m_customers->selectCustomer(code.mid(2));
	}
	else if (code.startsWith("l:"))
	{
		showPage(Licenses);
		m_licenses->selectLicense(code.mid(2));
	}
}

void ToolWindow::rememberOpened()
{
	m_prefs.recent = LicenseTool::recentAdd(m_prefs.recent, m_session.path());
	m_prefs.lastFolder = QFileInfo(m_session.path()).absolutePath();
	m_prefs.save();
}

void ToolWindow::showError(const QString& title, const QString& text)
{
	QMessageBox::warning(this, title, text);
}

bool ToolWindow::serverCallRunning()
{
	if (!m_online || !m_online->busy())
		return false;
	QMessageBox::information(this, "Server call running", "A server call is running; wait for it to finish.");
	return true;
}

bool ToolWindow::confirmLeave()
{
	if (serverCallRunning())
		return false;
	if (!m_session.isOpen())
		return true;
	// Edits typed into a form but not applied are not part of the project: saving does not keep them.
	if (m_customers->hasUnsavedForm() || m_properties->hasUnsavedForm())
	{
		if (QMessageBox::question(this, "Unsaved form", "A form has edits that were not saved. Discard them?",
								  QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Discard)
			return false;
		m_customers->discardForm();
		m_properties->discardForm();
	}
	if (!m_session.isDirty())
		return true;
	QMessageBox box(QMessageBox::Question, "Unsaved changes", "The project has unsaved changes.",
					QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, this);
	box.setDefaultButton(QMessageBox::Save);
	const int answer = box.exec();
	if (answer == QMessageBox::Cancel)
		return false;
	if (answer == QMessageBox::Save)
	{
		auto e = m_session.save();
		if (e != Session::Error::none)
		{
			showError("Save failed", m_session.message(e));
			return false;
		}
	}
	return true;
}

void ToolWindow::closeEvent(QCloseEvent* event)
{
	if (!confirmLeave())   // also refuses while a server call runs
	{
		event->ignore();
		return;
	}
	m_session.close();   // wipes key and document
	event->accept();
}

// ---------------------------------------------------------------- project actions

bool ToolWindow::createWith(const ProjectDocument* imported)
{
	NewProjectDialog dlg(m_prefs.lastFolder, this);
	if (imported)
		dlg.setImported(imported->name, imported->offlineMode, imported->onlineMode);
	bool created = false;
	while (!created && dlg.exec() == QDialog::Accepted)
	{
		QString pw = dlg.password();
		QApplication::setOverrideCursor(Qt::WaitCursor);   // key generation and scrypt take a moment
		ProjectDocument doc;
		if (imported)
		{
			doc = *imported;
			doc.name = dlg.name();
		}
		else
			doc = ProjectStore::newDocument(dlg.name(), dlg.offlineMode(), dlg.onlineMode());
		Session::Error e = m_session.create(dlg.path(), doc, pw);
		doc.wipe();
		dlg.clearPasswords();   // before the wipe, so the last owner wipes in place
		LicenseTool::wipeString(pw);
		QApplication::restoreOverrideCursor();
		if (e == Session::Error::none)
		{
			created = true;
			rememberOpened();
		}
		else
			showError("Project not created", m_session.message(e));   // the dialog stays for another try
	}
	dlg.clearPasswords();
	return created;
}

void ToolWindow::newProject()
{
	if (confirmLeave())
		createWith(nullptr);
}

void ToolWindow::openProject()
{
	if (!confirmLeave())
		return;
	const QString path = QFileDialog::getOpenFileName(this, "Open project", m_prefs.lastFolder, "License project (*.lmproj);;All files (*)");
	if (!path.isEmpty())
		unlock(path);
}

void ToolWindow::openPath(const QString& path)
{
	if (confirmLeave())
		unlock(path);
}

void ToolWindow::openStartupPath(const QString& path)
{
	if (!QFileInfo(path).isFile())
		QMessageBox::warning(this, "Open project", "The project file was not found or cannot be read:\n" + path);
	else
		openPath(path);
}

bool ToolWindow::unlock(const QString& path)
{
	UnlockDialog dlg(path, this);
	while (dlg.exec() == QDialog::Accepted)
	{
		QString pw = dlg.password();
		QApplication::setOverrideCursor(Qt::WaitCursor);
		Session::Error e = m_session.open(path, pw);
		dlg.clearPassword();   // before the wipe, so the last owner wipes in place
		LicenseTool::wipeString(pw);
		QApplication::restoreOverrideCursor();
		if (e == Session::Error::none)
		{
			rememberOpened();
			return true;
		}
		dlg.showError(m_session.message(e));
	}
	dlg.clearPassword();
	return false;
}

void ToolWindow::lockProject()
{
	if (!m_session.isOpen() || !confirmLeave())
		return;
	m_session.lock();   // returns to the start page, then asks for the password of the same file
	unlock(m_session.lastPath());
}

void ToolWindow::closeProject()
{
	if (m_session.isOpen() && confirmLeave())
		m_session.close();
}

void ToolWindow::saveProject()
{
	if (!m_session.isOpen())
		return;
	auto e = m_session.save();
	if (e != Session::Error::none)
		showError("Save failed", m_session.message(e));
}

void ToolWindow::changePassword()
{
	if (!m_session.isOpen())
		return;
	ChangePasswordDialog dlg(this);
	while (dlg.exec() == QDialog::Accepted)
	{
		QString oldPw = dlg.oldPassword(), newPw = dlg.newPassword();
		QApplication::setOverrideCursor(Qt::WaitCursor);
		Session::Error e = m_session.changePassword(oldPw, newPw);
		dlg.clearPasswords();   // before the wipe, so the last owner wipes in place
		LicenseTool::wipeString(oldPw);
		LicenseTool::wipeString(newPw);
		QApplication::restoreOverrideCursor();
		if (e == Session::Error::none)
		{
			QMessageBox::information(this, "Password changed", "The project file is encrypted with the new password. Backups exported earlier still open with the old one.");
			break;
		}
		showError("Password not changed", m_session.message(e));
	}
	dlg.clearPasswords();
}

void ToolWindow::exportBackup()
{
	if (!m_session.isOpen())
		return;
	const QFileInfo project(m_session.path());
	const QString suggestion = project.absolutePath() + "/" + project.completeBaseName() + "-backup.lmproj";
	const QString dest = QFileDialog::getSaveFileName(this, "Export backup", suggestion, "License project (*.lmproj)");
	if (dest.isEmpty())
		return;
	if (LicenseTool::isInsideGitWorkingTree(dest) &&
		QMessageBox::warning(this, "Git working tree", "The backup would be written inside a git working tree. Do not commit project files to a repository.\n\nWrite it here anyway?",
							 QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
		return;
	auto e = m_session.exportBackup(dest);
	if (e == Session::Error::none)
		m_backupBar->hide();
	if (e == Session::Error::none)
		QMessageBox::information(this, "Backup exported", "Backup written to:\n" + dest);
	else
		showError("Backup failed", m_session.message(e));
}

void ToolWindow::importProject(bool oldProject)
{
	if (!confirmLeave())
		return;
	const QString folder = QFileDialog::getExistingDirectory(this, oldProject ? "Old project folder" : "Keys folder", m_prefs.lastFolder);
	if (folder.isEmpty())
		return;
	LicenseTool::ImportResult r = oldProject ? LicenseTool::importOldProject(folder) : LicenseTool::importKeysFolder(folder);
	if (!r.ok)
	{
		showError("Import failed", r.error);
		return;
	}
	ImportReportDialog report(r.notes, r.plainFiles, this);
	if (report.exec() == QDialog::Accepted)
		createWith(&r.document);
	r.document.wipe();
}

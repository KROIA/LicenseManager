#include "ToolWindow.h"

#include "Dialogs.h"
#include "Pages.h"
#include "ProjectImport.h"
#include "WelcomePage.h"
#include "Theme.h"
#include "ToolRules.h"

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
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
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStatusBar>
#include <QVBoxLayout>

using LicenseTool::ProjectDocument;
using LicenseTool::ProjectStore;

static const char* kPageNames[ToolWindow::PageCount] = {"Overview", "Customers", "Licenses", "Properties and templates", "Server", "Code", "Diagnostics"};

ToolWindow::ToolWindow(Preferences& prefs, QWidget* parent)
	: QMainWindow(parent), m_prefs(prefs)
{
	setWindowTitle("License Manager Tool");
	resize(1280, 800);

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

	connect(&m_session, &Session::opened, this, &ToolWindow::refreshState);
	connect(&m_session, &Session::closed, this, &ToolWindow::refreshState);
	connect(&m_session, &Session::changed, this, &ToolWindow::refreshState);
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
	search->setPlaceholderText("Search (available in a later stage)");
	search->setEnabled(false);
	search->setMaximumWidth(420);
	search->setAccessibleName("Search");
	QLabel* login = new QLabel("Cloudflare: not checked");
	login->setObjectName("chip");
	m_themeButton = new QPushButton;
	QPushButton* lock = new QPushButton("Lock");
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
		"Property definitions and templates follow in stage 3.", "Server status, setup and settings follow in stage 6.",
		"Code generation follows in stage 4.", "Diagnostics follow in a later stage."};
	for (int i = 0; i < PageCount; ++i)
	{
		m_nav->addItem(kPageNames[i]);
		m_pages->addWidget(i == Overview ? static_cast<QWidget*>(new OverviewPage(&m_session)) : new PlaceholderPage(kPageNames[i], stage[i]));
	}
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
	v->addLayout(body, 1);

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
	m_nav->setCurrentRow(page);
}

void ToolWindow::refreshRecent()
{
	m_start->setRecent(m_prefs.recent);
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

bool ToolWindow::confirmLeave()
{
	if (!m_session.isOpen() || !m_session.isDirty())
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
	if (!confirmLeave())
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

#pragma once
// Main window of the License Manager Tool: start page while no project is open,
// otherwise top bar, navigation and the page stack.

#include "AppSettingsImpl.h"
#include "Session.h"

#include <QMainWindow>

class QAction;
class QLabel;
class QListWidget;
class QPushButton;
class QStackedWidget;
class WelcomePage;

class ToolWindow : public QMainWindow
{
	Q_OBJECT
public:
	enum Page { Overview, Customers, Licenses, Properties, Server, Code, Diagnostics, PageCount };

	ToolWindow(Preferences& prefs, QWidget* parent = nullptr);
	Session& session() { return m_session; }
	void setDark(bool dark);
	// Shows a page of the open project (also used by --screenshots).
	void showPage(int page);

protected:
	void closeEvent(QCloseEvent* event) override;

private:
	void buildMenus();
	void buildProjectView(QWidget* parent);
	void refreshState();
	void refreshRecent();
	void rememberOpened();

	// Each returns without a message box when the user cancels.
	void newProject();
	void openProject();
	void openPath(const QString& path);
	bool unlock(const QString& path);
	void lockProject();
	void closeProject();
	void saveProject();
	void changePassword();
	void exportBackup();
	void importProject(bool oldProject);
	bool createWith(const LicenseTool::ProjectDocument* imported);

	bool confirmLeave();   // Save / Discard / Cancel when there are unsaved changes; false = stay
	void showError(const QString& title, const QString& text);

	Preferences& m_prefs;
	Session m_session;
	QStackedWidget* m_root;
	WelcomePage* m_start;
	QWidget* m_projectView;
	QListWidget* m_nav;
	QStackedWidget* m_pages;
	QLabel *m_projectName, *m_dirtyMarker, *m_status;
	QPushButton* m_themeButton;
	QAction *m_actNew, *m_actOpen, *m_actSave, *m_actLock, *m_actClose, *m_actPassword, *m_actBackup, *m_actDark;
};

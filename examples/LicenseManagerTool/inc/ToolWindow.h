#pragma once
// Main window of the License Manager Tool: start page while no project is open,
// otherwise top bar, navigation and the page stack.

#include "AppSettingsImpl.h"
#include "Session.h"

#include <QMainWindow>

class QAction;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QStackedWidget;
class OnlineAdmin;
class WelcomePage;
class CustomersPage;
class DiagnosticsPage;
class LogAnalysisPage;
class OverviewPage;
class LicensesPage;
class PropertiesPage;
class ServerPage;

class ToolWindow : public QMainWindow
{
	Q_OBJECT
public:
	enum Page { Overview, Customers, Licenses, Properties, Checks, Server, Code, Diagnostics, RequestLog, LogAnalysis, PageCount };

	ToolWindow(Preferences& prefs, QWidget* parent = nullptr);
	~ToolWindow() override;
	Session& session() { return m_session; }
	void setDark(bool dark);
	// Shows a page of the open project (also used by --screenshots).
	void showPage(int page);
	void openStartupPath(const QString& path);   // command line / file association: a missing file is reported, the window stays on the start page
	CustomersPage* customersPage() { return m_customers; }
	LicensesPage* licensesPage() { return m_licenses; }
	PropertiesPage* propertiesPage() { return m_properties; }
	OnlineAdmin* online() { return m_online; }
	ServerPage* serverPage() { return m_server; }
	OverviewPage* overviewPage() { return m_overview; }
	DiagnosticsPage* diagnosticsPage() { return m_diag; }
	LogAnalysisPage* logAnalysisPage() { return m_logAnalysis; }

protected:
	void closeEvent(QCloseEvent* event) override;
	bool eventFilter(QObject* watched, QEvent* event) override;

private:
	void buildMenus();
	void buildProjectView(QWidget* parent);
	void refreshState();
	void updateLogNav();
	void refreshRecent();
	void rememberOpened();
	void runSearch();
	void updateCloudChip();
	void jumpToResult(const QString& code);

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

	// True (with a message) while a server call runs: the project must not change or close under it.
	bool serverCallRunning();
	bool confirmLeave();   // Save / Discard / Cancel when there are unsaved changes; false = stay
	void showError(const QString& title, const QString& text);

	Preferences& m_prefs;
	Session m_session;
	QStackedWidget* m_root;
	WelcomePage* m_start;
	QWidget* m_projectView;
	QListWidget* m_nav;
	QStackedWidget* m_pages;
	CustomersPage* m_customers = nullptr;
	LicensesPage* m_licenses = nullptr;
	PropertiesPage* m_properties = nullptr;
	QLineEdit* m_search = nullptr;
	QListWidget* m_results = nullptr;
	OnlineAdmin* m_online = nullptr;
	ServerPage* m_server = nullptr;
	OverviewPage* m_overview = nullptr;
	DiagnosticsPage* m_diag = nullptr;
	LogAnalysisPage* m_logAnalysis = nullptr;
	QWidget* m_backupBar = nullptr;
	QLabel* m_backupText = nullptr;
	void checkBackupBar();
	QPushButton* m_cloud = nullptr;
	QLabel *m_projectName, *m_dirtyMarker, *m_status;
	QPushButton* m_themeButton;
	QAction *m_actNew, *m_actOpen, *m_actSave, *m_actLock, *m_actClose, *m_actPassword, *m_actBackup, *m_actDark;
};

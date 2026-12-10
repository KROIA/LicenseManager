#pragma once
// Diagnostics page (spec 12): support lookup with verdicts, license file check, connection test, consistency states.

#include <QFrame>

class OnlineAdmin;
class QLabel;
class QLineEdit;
class QPushButton;
class QVBoxLayout;
class Session;
struct Preferences;

class DiagnosticsPage : public QFrame
{
	Q_OBJECT
public:
	DiagnosticsPage(Session* session, OnlineAdmin* online, QWidget* parent = nullptr);
	void setPreferences(Preferences* prefs) { m_prefs = prefs; }
	// Fills the lookup field and shows the verdicts.
	void lookup(const QString& text);

signals:
	void openLicenseRequested(const QString& hash);
	void showLinkRequested(int link);   // LicenseTool::LinkState

private:
	void refresh();
	void showResults(const QString& text);
	void chooseFile();

	Session* m_session;
	OnlineAdmin* m_online;
	Preferences* m_prefs = nullptr;
	QLineEdit *m_query, *m_machine;
	QString m_lastQuery;   // shown again when the project or the server view changes
	QPushButton *m_lookup, *m_file, *m_test;
	QWidget* m_results;
	QVBoxLayout* m_resultsLayout;
	QLabel *m_fileResult, *m_testResult, *m_consistency;
	QPushButton *m_linked, *m_serverOnly, *m_localOnly;
};

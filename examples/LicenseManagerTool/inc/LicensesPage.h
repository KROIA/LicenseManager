#pragma once
// Licenses page (spec 7): list with filters, detail with history and the offline actions.

#include <QFrame>

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QScrollArea;
class QTableWidget;
class Session;
struct Preferences;

class LicensesPage : public QFrame
{
	Q_OBJECT
public:
	explicit LicensesPage(Session* session, QWidget* parent = nullptr);
	void selectLicense(const QString& hash);
	// Opens the "New offline license" dialog (customer and template may be empty).
	void newLicense(const QString& customerId, const QString& templateName);
	void focusFilter();
	// Remembered folder for the file dialogs (may stay unset).
	void setPreferences(Preferences* prefs) { m_prefs = prefs; }

signals:
	void openCustomerRequested(const QString& customerId);

private:
	void refresh();
	void fillList();
	void showDetail();
	void checkFile();
	void saveFile(const QString& hash);
	void reissue(const QString& hash);
	void assign(const QString& hash);
	void deleteRecord(const QString& hash);
	QString startFolder() const;
	void rememberFolder(const QString& path);

	Session* m_session;
	Preferences* m_prefs = nullptr;
	QLineEdit* m_filter;
	QComboBox *m_kind, *m_state;
	QPushButton *m_new, *m_check;
	QTableWidget* m_table;
	QLabel* m_count;
	QScrollArea* m_detail;
	QString m_selected;
	bool m_reveal = false;
};

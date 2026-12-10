#pragma once
// Customers page (spec 8): list with filter, detail form, the customer's licenses.

#include <QFrame>

class QLineEdit;
class QPushButton;
class QScrollArea;
class QTableWidget;
class QLabel;
class Session;

class CustomersPage : public QFrame
{
	Q_OBJECT
public:
	explicit CustomersPage(Session* session, QWidget* parent = nullptr);
	void selectCustomer(const QString& id);
	void focusFilter();
	// A form with edits that were not applied (they are not part of the project).
	bool hasUnsavedForm() const { return m_formDirty; }
	// True when the form is clean or the user agreed to discard it.
	bool confirmDiscard();
	void discardForm() { m_formDirty = false; }

signals:
	void openLicenseRequested(const QString& hash);
	void newLicenseRequested(const QString& customerId);

private:
	void refresh();
	void fillList();
	void showDetail();
	void startNew();

	Session* m_session;
	QLineEdit* m_filter;
	QTableWidget* m_table;
	QLabel* m_count;
	QScrollArea* m_detail;
	QString m_selected;
	bool m_adding = false;
	bool m_formDirty = false;   // the detail form has edits that were not saved: it is not rebuilt
};

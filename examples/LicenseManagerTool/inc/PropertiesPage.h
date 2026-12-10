#pragma once
// Properties and templates page (spec 6, 7.5): definitions with editor, templates with editor.

#include <QFrame>

class QLabel;
class QScrollArea;
class QTabWidget;
class QTableWidget;
class Session;

class PropertiesPage : public QFrame
{
	Q_OBJECT
public:
	explicit PropertiesPage(Session* session, QWidget* parent = nullptr);
	void showTemplates(bool templates);
	// A form with edits that were not applied (they are not part of the project).
	bool hasUnsavedForm() const { return m_propDirty || m_tplDirty; }
	void discardForm() { m_propDirty = m_tplDirty = false; }

signals:
	void newLicenseRequested(const QString& templateName);

private:
	void refresh();
	bool confirmDiscard(bool& dirty, const QString& what);
	void fillProperties();
	void showProperty();
	void fillTemplates();
	void showTemplate();

	Session* m_session;
	QTabWidget* m_tabs;
	QTableWidget *m_propTable, *m_tplTable;
	QLabel *m_propCount, *m_tplCount;
	QScrollArea *m_propDetail, *m_tplDetail;
	QString m_selProp, m_selTpl;
	bool m_addingProp = false, m_addingTpl = false;
	bool m_propDirty = false, m_tplDirty = false;   // forms with unsaved edits are not rebuilt
};

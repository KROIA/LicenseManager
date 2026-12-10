#pragma once
// Pages of the main window. Each gets the Session and knows no other page.

#include <QFrame>

class QLabel;
class Session;

class OverviewPage : public QFrame
{
	Q_OBJECT
public:
	explicit OverviewPage(Session* session, QWidget* parent = nullptr);

private:
	void refresh();

	Session* m_session;
	QLabel *m_app, *m_modes, *m_customers, *m_licenses, *m_file, *m_backup;
};

// Page of a later stage: says which one.
class PlaceholderPage : public QFrame
{
	Q_OBJECT
public:
	PlaceholderPage(const QString& title, const QString& stageText, QWidget* parent = nullptr);
};

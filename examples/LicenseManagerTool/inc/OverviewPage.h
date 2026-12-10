#pragma once
// Overview page (spec 13): counts, needs attention, server box, expiry list.

#include <QFrame>

class OnlineAdmin;
class QScrollArea;
class Session;

class OverviewPage : public QFrame
{
	Q_OBJECT
public:
	OverviewPage(Session* session, OnlineAdmin* online, QWidget* parent = nullptr);
	// Expiry window in days (30, 60 or 90).
	void setExpiryWindow(int days);

signals:
	void openLicenseRequested(const QString& hash);
	void extendRequested(const QString& hash);
	void exportBackupRequested();
	void openServerRequested();

private:
	void refresh();

	Session* m_session;
	OnlineAdmin* m_online;
	QScrollArea* m_area;
	int m_window = 30;
};

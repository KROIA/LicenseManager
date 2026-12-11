#pragma once
// Request log page (LM-62): the downloaded request log of the server with filters and a summary per license, for abuse checks.

#include <QFrame>

class OnlineAdmin;
class QComboBox;
class QLabel;
class QLineEdit;
class QTableWidget;
class Session;

class RequestLogPage : public QFrame
{
	Q_OBJECT
public:
	RequestLogPage(Session* session, OnlineAdmin* online, QWidget* parent = nullptr);

private:
	void refresh();

	Session* m_session;
	OnlineAdmin* m_online;
	QLabel *m_status, *m_count;
	QLineEdit *m_license, *m_hardware, *m_from, *m_to;
	QComboBox* m_result;
	QTableWidget *m_summary, *m_rows;
};

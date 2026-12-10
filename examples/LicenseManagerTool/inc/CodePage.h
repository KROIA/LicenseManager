#pragma once
// Code page (spec 11): preview of the generated application header, usage example, save to the source tree.

#include <QFrame>

class QLabel;
class QPushButton;
class QLineEdit;
class QPlainTextEdit;
class Session;

class CodePage : public QFrame
{
	Q_OBJECT
public:
	explicit CodePage(Session* session, QWidget* parent = nullptr);

private:
	void refresh();
	void applySettings();
	void saveHeader();

	Session* m_session;
	QLineEdit *m_fileName, *m_namespace;
	QLabel *m_error, *m_problems, *m_saved, *m_outOfDate;
	QPushButton *m_copyHeader, *m_save;
	QPlainTextEdit *m_header, *m_usage;
};

#pragma once
// Checks page (LM-33): which opt-in checks the licenses of this project use. Edits project.checks and the
// hardware components and salt; the Code page generates the application header from them.

#include <QFrame>

class QCheckBox;
class QComboBox;
class QGroupBox;
class QLabel;
class QLineEdit;
class QPushButton;
class Session;

class ChecksPage : public QFrame
{
	Q_OBJECT
public:
	explicit ChecksPage(Session* session, QWidget* parent = nullptr);

private:
	void refresh();
	void apply();
	void markChanges();   // orange markers for what differs from the snapshot of the code last taken

	Session* m_session;
	bool m_updating = false;
	QComboBox *m_time, *m_binding, *m_tpmKey;
	QCheckBox *m_comp[9], *m_onlineComp[9], *m_sameOnline;
	QCheckBox *m_clock, *m_clockRegistry, *m_tpmClock;
	QPushButton* m_default;
	QLineEdit* m_salt;
	QGroupBox *m_hardwareGroup, *m_clockGroup, *m_tpmGroup, *m_onlineGroup;
	QLabel *m_codeBanner, *m_lockNote, *m_onlineLockNote, *m_warnings, *m_notMeeting;
};

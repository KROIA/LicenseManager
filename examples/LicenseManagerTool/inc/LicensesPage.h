#pragma once
// Licenses page (spec 7, 9.2): list with filters, detail with history and the offline and online actions.

#include "OnlineOps.h"
#include "ProjectOps.h"
#include "ServerAdmin.h"

#include <QFrame>
#include <QList>
#include <QPointer>
#include <functional>

class OnlineAdmin;
class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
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
	// Opens the "New license" dialog (customer and template may be empty).
	void newLicense(const QString& customerId, const QString& templateName);
	void focusFilter();
	// "Extend" of the expiry list: online = the validity dialog of the server, offline = re-issue with a new end.
	void extendLicense(const QString& hash);
	// Shows the licenses of one link state (LicenseTool::LinkState as int), all kinds.
	void showLink(int link);
	// "Developer license for this PC": an offline license bound to this machine (customer "Developer").
	void developerLicense();
	// Remembered folder for the file dialogs (may stay unset).
	void setPreferences(Preferences* prefs) { m_prefs = prefs; }
	// The link to the server scripts; without it the page shows no online function.
	void setOnline(OnlineAdmin* online);

signals:
	void openCustomerRequested(const QString& customerId);

protected:
	void showEvent(QShowEvent* event) override;

private:
	// One row of the list: a record of the project (offline or online) or a license only on the server.
	struct Row
	{
		QString hash;
		int rec = -1;    // index into doc.licenses
		int srv = -1;    // index into the snapshot's licenses
		int link = -1;   // LicenseTool::LinkState, -1 = not an online row or the server was not read
	};

	void refresh();
	void fillList();
	void showDetail();
	void checkFile();
	void saveFile(const QString& hash);
	void renamePcOf(const QString& hash);
	void reissue(const QString& hash, const QString& suggested = QString());
	void assign(const QString& hash);
	bool pickCustomer(const QString& current, QString& out);
	void deleteRecord(const QString& hash);
	QString startFolder() const;
	void rememberFolder(const QString& path);

	// ---- online (LicensesPageOnline.cpp)
	bool onlineActive() const;
	QList<Row> rows() const;
	LicenseTool::StateInfo stateOf(const Row& row) const;
	const LicenseTool::LicenseRecord* record(const QString& hash) const;
	const LicenseTool::ServerLicense* serverRow(const QString& hash) const;
	void showOnlineDetail(const Row& row);
	void newOnlineLicense(const LicenseTool::OnlineIssue& issue);
	void updateBusy();
	bool busyRefused();
	bool unchangedAfterDialog(const LicenseTool::ServerLicense& before);
	void updateReadAt();
	void showNotice(const QString& text, bool error);
	bool failed(const LicenseTool::ScriptResult& result);
	void runCall(const LicenseTool::OnlineCall& call, const std::function<void(const LicenseTool::ScriptResult&)>& done);
	void afterChange(bool changed);   // marks the project changed and reads the snapshot again
	bool confirm(const QString& title, const QString& text, const QString& okText);
	bool typedConfirm(const QString& title, const QString& text, const QString& word);
	void blockLicense(const QString& hash, bool block);
	void changeSeats(const QString& hash);
	void editPcs(const QString& hash);
	void sendPcList(const QString& hash);
	void changeValidity(const QString& hash, const QString& suggestedUntil = QString());
	void changePropertiesDialog(const QString& hash);
	void applyPropertyToAll();
	void freeSeat(const QString& hash, const QString& hardwareId);
	void restoreLicense(const QString& hash);
	void deleteOnline(const QString& hash);

	Session* m_session;
	Preferences* m_prefs = nullptr;
	OnlineAdmin* m_online = nullptr;
	QLineEdit* m_filter;
	QComboBox *m_kind, *m_state, *m_link;
	QPushButton *m_new, *m_dev, *m_check, *m_refresh, *m_logToggle;
	QTableWidget* m_table;
	QLabel *m_count, *m_readAt, *m_notice;
	QPlainTextEdit* m_log;
	QScrollArea* m_detail;
	QList<QPointer<QPushButton>> m_actions;   // buttons of the current detail that need the server
	QString m_selected;
	bool m_reveal = false;
	bool m_autoTried = false;
	bool m_showMissing = false;   // selectLicense was asked for a license that does not exist
};

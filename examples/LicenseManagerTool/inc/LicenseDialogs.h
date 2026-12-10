#pragma once
// Dialogs of the offline license workflow (spec 7.1, 7.4): value editors, new license, re-issue.
// They collect input; the page calls the ProjectOps functions.

#include "OnlineOps.h"
#include "ProjectOps.h"

#include <QDialog>
#include <QMap>

class QCheckBox;
class QDialogButtonBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QComboBox;
class QPlainTextEdit;
class QPushButton;
class QRadioButton;
class QSpinBox;
class QTableWidget;

// One editor per non-retired property, typed (bool checkbox, int and text line edit).
class ValuesEditor : public QWidget
{
	Q_OBJECT
public:
	explicit ValuesEditor(QWidget* parent = nullptr);
	// A missing key is off / 0 / "": the property default prefills only when prefillDefaults is set
	// (new license or template without a source).
	void setup(const LicenseTool::ProjectDocument& doc, const QMap<QString, QString>& values, bool prefillDefaults = false);
	// Only enabled values are returned (bool on, text not empty, int != 0; LM-51), also of retired
	// properties carried through from the initial values.
	QMap<QString, QString> values() const;

signals:
	void edited();   // the user changed a value

private:
	struct Row
	{
		LicenseTool::Property prop;
		QCheckBox* box = nullptr;
		QLineEdit* edit = nullptr;
	};
	QFormLayout* m_form;
	QList<Row> m_rows;
	QMap<QString, QString> m_carry;
	QMap<QString, LicenseTool::Property> m_carryProps;
};

// The PC list of a license for seats bound to PCs (LM-53): a table, one entry added at a time (name and
// request code) or many from lines "name<TAB or ;>code". The rules are LicenseTool::validatePcRequests.
class PcListEditor : public QWidget
{
	Q_OBJECT
public:
	// existing: the PCs the license has already (re-issue); they are kept by hardware id, without request code.
	// online: the PCs are identified by the online hardware id of the request (online license); changing it empties the list.
	PcListEditor(const LicenseTool::ProjectDocument& doc, const QList<LicenseTool::SeatPc>& existing = QList<LicenseTool::SeatPc>(), bool online = false, QWidget* parent = nullptr);
	void setOnline(bool online);
	~PcListEditor() override;
	// Kept PCs (hardware id, no request text) and new ones, in table order.
	QList<LicenseTool::PcRequest> requests() const;
	// Name and hardware id (online id for an online editor) of every PC, in table order.
	QList<LicenseTool::SeatPc> pcs() const;
	int count() const { return m_entries.size(); }
	// At least one PC and no problem.
	bool isValid() const;
	// Names of the existing PCs that are no longer in the list.
	QStringList removedNames() const;
	// The list differs from the existing PCs (added, removed or renamed).
	bool changed() const;
	// "" on success. Each line: name, a TAB or ';', then the request code or hardware id. All or nothing; an error names the line.
	QString importLines(const QString& text);
	QString addPc(const QString& name, const QString& requestText);
	QString renameRow(int row, const QString& name);
	void removeRow(int row);

signals:
	void edited();

private:
	struct Entry
	{
		QString name, hardwareId, requestText;   // requestText empty for a kept PC
	};
	QString check(const QList<Entry>& list) const;
	QString idOf(const QString& text) const;
	void refreshTable();
	void refreshInput();

	const LicenseTool::ProjectDocument& m_doc;
	QList<LicenseTool::SeatPc> m_existing;
	bool m_online;
	QList<Entry> m_entries;
	QTableWidget* m_table;
	QLineEdit* m_name;
	QPlainTextEdit* m_code;
	QLabel* m_info;
	QPushButton *m_add, *m_import, *m_rename, *m_remove;
};

class NewLicenseDialog : public QDialog
{
	Q_OBJECT
public:
	NewLicenseDialog(const LicenseTool::ProjectDocument& doc, const QString& customerId, const QString& templateName,
					 QWidget* parent = nullptr);
	~NewLicenseDialog() override;
	// The kind is chosen first (spec 7.5); only the modes the project enables are offered.
	bool isOnline() const;
	// Developer license: offline, bound to the given request code, customer and values preset.
	void prefillDeveloper(const QString& requestText, const QMap<QString, QString>& values);
	LicenseTool::OfflineIssue issue() const;
	LicenseTool::OnlineIssue onlineIssue() const;

private:
	void applyKind();
	void applyProfile();   // dates of the check profile (offline licenses only)
	void applyTemplate();
	void refreshRequest();
	bool usePcs() const;   // offline, binding not off, "Bind seats to PCs" checked

	const LicenseTool::ProjectDocument& m_doc;
	QComboBox *m_kind, *m_customer, *m_template;
	QLabel *m_title, *m_nameLabel, *m_seatsLabel, *m_fromLabel, *m_untilLabel;
	QSpinBox* m_seats;
	QWidget* m_offlineOnly;
	QLineEdit *m_name, *m_from, *m_until;
	ValuesEditor* m_values;
	QRadioButton *m_bind, *m_unbound;
	QCheckBox* m_bindPcs;
	int m_shownPcs = -1;   // last PC-list state; the dialog shrinks back when the editor goes away
	PcListEditor* m_pcs;
	QPlainTextEdit* m_request;
	QLabel *m_requestInfo, *m_unboundWarning;
	QDialogButtonBox* m_buttons;
};

class ReissueDialog : public QDialog
{
	Q_OBJECT
public:
	// suggestedUntil ("" = none) only fills the end field: changes() still compares with the record.
	ReissueDialog(const LicenseTool::ProjectDocument& doc, const LicenseTool::LicenseRecord& record, const QString& suggestedUntil = QString(), QWidget* parent = nullptr);
	LicenseTool::ReissueChanges changes() const;

private:
	const LicenseTool::LicenseRecord m_record;
	ValuesEditor* m_values;
	QLineEdit *m_from, *m_until;
	PcListEditor* m_pcs = nullptr;   // only for a license with a PC list
	QLabel* m_removedWarning = nullptr;
};

// Edits the project's delivery text with a live preview for one license.
class DeliveryTextDialog : public QDialog
{
	Q_OBJECT
public:
	DeliveryTextDialog(const LicenseTool::ProjectDocument& doc, const LicenseTool::LicenseRecord& record, QWidget* parent = nullptr);
	// What to store in the project: empty when the text equals the default.
	QString storedText() const;

private:
	QPlainTextEdit* m_edit;
	QPlainTextEdit* m_preview;
};

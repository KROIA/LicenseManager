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
class QRadioButton;
class QSpinBox;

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

	const LicenseTool::ProjectDocument& m_doc;
	QComboBox *m_kind, *m_customer, *m_template;
	QLabel *m_title, *m_nameLabel, *m_seatsLabel, *m_fromLabel, *m_untilLabel;
	QSpinBox* m_seats;
	QWidget* m_offlineOnly;
	QLineEdit *m_name, *m_from, *m_until;
	ValuesEditor* m_values;
	QRadioButton *m_bind, *m_unbound;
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

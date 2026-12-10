#include "LicenseDialogs.h"

#include "PageUtil.h"
#include "ProjectOps.h"
#include "RequestInfo.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpressionValidator>
#include <QScrollArea>
#include <QSpinBox>
#include <QStyle>
#include <QVBoxLayout>

using namespace LicenseTool;
using PageUtil::label;

// ---------------------------------------------------------------- ValuesEditor

ValuesEditor::ValuesEditor(QWidget* parent)
	: QWidget(parent)
{
	m_form = new QFormLayout(this);
	m_form->setContentsMargins(0, 0, 0, 0);
}

void ValuesEditor::setup(const ProjectDocument& doc, const QMap<QString, QString>& values, bool prefillDefaults)
{
	while (m_form->rowCount() > 0)
		m_form->removeRow(0);
	m_rows.clear();
	m_carry.clear();
	m_carryProps.clear();
	for (const Property& p : doc.properties)
	{
		if (p.retired)
		{
			if (values.contains(p.key))
			{
				m_carry[p.key] = values.value(p.key);
				m_carryProps[p.key] = p;
			}
			continue;
		}
		Row r;
		r.prop = p;
		// A missing key is off / 0 / "": the default only prefills a new license or template.
		const QString v = values.value(p.key, prefillDefaults ? p.defaultValue : QString());
		const QString caption = (p.label.isEmpty() ? p.key : p.label) + "  [" + p.key + "]";
		if (p.type == "bool")
		{
			r.box = new QCheckBox("On");
			r.box->setChecked(v == "1");
			connect(r.box, &QCheckBox::toggled, this, &ValuesEditor::edited);
			m_form->addRow(caption, r.box);
		}
		else
		{
			r.edit = new QLineEdit(v);
			connect(r.edit, &QLineEdit::textChanged, this, &ValuesEditor::edited);
			if (p.type == "int")
				r.edit->setValidator(new QRegularExpressionValidator(QRegularExpression("-?[0-9]{0,19}"), r.edit));
			else
				r.edit->setMaxLength(kMaxTextValue);
			m_form->addRow(caption, r.edit);
		}
		if (!p.description.isEmpty())
			m_form->itemAt(m_form->rowCount() - 1, QFormLayout::LabelRole)->widget()->setToolTip(p.description);
		m_rows.append(r);
	}
	if (m_rows.isEmpty())
		m_form->addRow(label("This project defines no properties.", "muted"));
}

QMap<QString, QString> ValuesEditor::values() const
{
	QMap<QString, QString> out;
	for (auto it = m_carry.begin(); it != m_carry.end(); ++it)
		if (isEnabledValue(m_carryProps.value(it.key()), it.value()))
			out[it.key()] = it.value();
	for (const Row& r : m_rows)
	{
		const QString v = r.box ? (r.box->isChecked() ? "1" : "0") : r.edit->text();
		if (isEnabledValue(r.prop, v))
			out[r.prop.key] = v;
	}
	return out;
}

// ---------------------------------------------------------------- NewLicenseDialog

NewLicenseDialog::NewLicenseDialog(const ProjectDocument& doc, const QString& customerId, const QString& templateName, QWidget* parent)
	: QDialog(parent), m_doc(doc)
{
	setMinimumWidth(640);

	m_kind = new QComboBox;
	m_kind->setAccessibleName("Kind");
	if (doc.offlineMode)
		m_kind->addItem("Offline (license file)", "offline");
	if (doc.onlineMode)
		m_kind->addItem("Online (server)", "online");
	// A named template decides the kind; else offline when the project has it.
	for (const Template& t : doc.templates)
		if (t.name == templateName)
			m_kind->setCurrentIndex(qMax(0, m_kind->findData(t.kind)));

	m_customer = new QComboBox;
	m_customer->addItem("(unassigned)", QString());
	for (const Customer& c : doc.customers)
		m_customer->addItem(c.name.isEmpty() ? c.company : (c.company.isEmpty() ? c.name : c.name + ", " + c.company), c.id);
	m_customer->setCurrentIndex(qMax(0, m_customer->findData(customerId)));

	m_template = new QComboBox;
	m_template->setProperty("initial", templateName);

	m_name = new QLineEdit;
	m_name->setPlaceholderText("Default: the customer's name or company");
	m_seats = new QSpinBox;
	m_seats->setRange(1, 1000000);
	m_seats->setAccessibleName("Seats");
	m_from = new QLineEdit;
	m_from->setPlaceholderText("YYYY-MM-DD, empty = from now on");
	m_until = new QLineEdit;
	m_until->setPlaceholderText("YYYY-MM-DD, empty = no end");
	m_values = new ValuesEditor;
	QScrollArea* valuesArea = new QScrollArea;
	valuesArea->setWidgetResizable(true);
	valuesArea->setMinimumHeight(120);
	valuesArea->setMaximumHeight(220);
	QWidget* holder = new QWidget;
	QVBoxLayout* hl = new QVBoxLayout(holder);
	hl->addWidget(m_values);
	hl->addStretch(1);
	valuesArea->setWidget(holder);

	m_request = new QPlainTextEdit;
	m_request->setFixedHeight(56);
	m_request->setPlaceholderText("Paste the request code (LMREQ1:...) or a hardware id of the customer's PC.");
	m_requestInfo = label(QString(), "muted");
	m_bind = new QRadioButton("Bind to a machine (request code or hardware id)");
	m_unbound = new QRadioButton("Not bound (runs on any machine)");
	m_bind->setChecked(true);
	m_unboundWarning = label("Warning: an offline license cannot be revoked. A license that is not bound to a machine can be copied to any PC "
							 "and keeps working until its end date.", "warn");

	QFormLayout* form = new QFormLayout;
	form->addRow("Kind", m_kind);
	form->addRow("Customer", m_customer);
	form->addRow("Template", m_template);
	form->addRow("License name", m_name);
	form->addRow("Seats", m_seats);
	form->addRow("Valid from", m_from);
	form->addRow("Valid until (through the end of that day, UTC)", m_until);
	m_nameLabel = qobject_cast<QLabel*>(form->labelForField(m_name));
	m_seatsLabel = qobject_cast<QLabel*>(form->labelForField(m_seats));
	m_kind->setVisible(m_kind->count() > 1);
	form->labelForField(m_kind)->setVisible(m_kind->count() > 1);

	m_buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	m_buttons->button(QDialogButtonBox::Ok)->setText("Create license");
	m_buttons->button(QDialogButtonBox::Ok)->setObjectName("primary");

	m_offlineOnly = new QWidget;
	QVBoxLayout* ol = new QVBoxLayout(m_offlineOnly);
	ol->setContentsMargins(0, 0, 0, 0);
	ol->setSpacing(8);
	ol->addWidget(label("Machine binding", "h2"));
	ol->addWidget(m_bind);
	ol->addWidget(m_request);
	ol->addWidget(m_requestInfo);
	ol->addWidget(m_unbound);
	ol->addWidget(m_unboundWarning);

	m_title = label(QString(), "h1");
	QVBoxLayout* top = new QVBoxLayout(this);
	top->setContentsMargins(18, 16, 18, 14);
	top->setSpacing(8);
	top->addWidget(m_title);
	top->addLayout(form);
	top->addWidget(label("Property values", "h2"));
	top->addWidget(valuesArea);
	top->addWidget(m_offlineOnly);
	top->addWidget(m_buttons);

	// The check profile decides what the offline license may contain (off: hidden, required: forced).
	const CheckProfile& checks = m_doc.checks;
	if (checks.binding == "off")
	{
		m_unbound->setChecked(true);
		m_bind->setEnabled(false);
		m_bind->setVisible(false);
		m_unbound->setEnabled(false);
	}
	else if (checks.binding == "required" || checks.tpmKey == "required")   // a TPM key only exists for a bound license
	{
		m_bind->setChecked(true);
		m_unbound->setEnabled(false);
		m_unbound->setVisible(false);
	}
	m_fromLabel = qobject_cast<QLabel*>(form->labelForField(m_from));
	m_untilLabel = qobject_cast<QLabel*>(form->labelForField(m_until));

	// Stable names for the GUI tests (labels keep their style name in objectName, so they get a testId property).
	m_kind->setObjectName("newKind");
	m_customer->setObjectName("newCustomer");
	m_template->setObjectName("newTemplate");
	m_name->setObjectName("newName");
	m_seats->setObjectName("newSeats");
	m_from->setObjectName("newFrom");
	m_until->setObjectName("newUntil");
	m_bind->setObjectName("newBind");
	m_unbound->setObjectName("newUnbound");
	m_request->setObjectName("newRequest");
	m_buttons->setObjectName("newButtons");
	m_offlineOnly->setObjectName("newOfflineOnly");
	m_requestInfo->setProperty("testId", "newRequestInfo");
	m_unboundWarning->setProperty("testId", "newUnboundWarning");
	m_fromLabel->setProperty("testId", "newFromLabel");
	m_untilLabel->setProperty("testId", "newUntilLabel");

	connect(m_kind, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &NewLicenseDialog::applyKind);
	connect(m_template, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &NewLicenseDialog::applyTemplate);
	connect(m_request, &QPlainTextEdit::textChanged, this, &NewLicenseDialog::refreshRequest);
	connect(m_bind, &QRadioButton::toggled, this, &NewLicenseDialog::refreshRequest);
	connect(m_buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
	connect(m_buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	applyKind();
}

NewLicenseDialog::~NewLicenseDialog()
{
	m_request->setPlainText(QString());   // best effort: the pasted code holds a machine key
}

bool NewLicenseDialog::isOnline() const { return m_kind->currentData().toString() == "online"; }

void NewLicenseDialog::prefillDeveloper(const QString& requestText, const QMap<QString, QString>& values)
{
	m_kind->setCurrentIndex(qMax(0, m_kind->findData("offline")));
	m_title->setText("Developer license for this PC");
	setWindowTitle("Developer license for this PC");
	m_template->setCurrentIndex(0);
	m_values->setup(m_doc, values);
	if (m_doc.checks.binding != "off")
	{
		m_bind->setChecked(true);
		m_request->setPlainText(requestText);
	}
}

void NewLicenseDialog::applyProfile()
{
	// time off: offline licenses have no dates. Online licenses always do (a lease is time-limited), so they keep the fields.
	const bool noDates = m_doc.checks.time == "off" && !isOnline();
	for (QWidget* w : {static_cast<QWidget*>(m_from), static_cast<QWidget*>(m_until), static_cast<QWidget*>(m_fromLabel), static_cast<QWidget*>(m_untilLabel)})
		w->setVisible(!noDates);
	m_from->setEnabled(!noDates);
	m_until->setEnabled(!noDates);
	m_until->setPlaceholderText(m_doc.checks.time == "required" && !isOnline() ? "YYYY-MM-DD (required)" : "YYYY-MM-DD, empty = no end");
}

void NewLicenseDialog::applyKind()
{
	const bool online = isOnline();
	setWindowTitle(online ? "New online license" : "New offline license");
	m_title->setText(windowTitle());
	m_name->setVisible(!online);
	m_nameLabel->setVisible(!online);
	m_seats->setVisible(online);
	m_seatsLabel->setVisible(online);
	m_offlineOnly->setVisible(!online);
	// Only templates of this kind are offered; the named one is chosen when it fits.
	const QString wanted = m_template->count() == 0 ? m_template->property("initial").toString() : m_template->currentData().toString();
	m_template->blockSignals(true);
	m_template->clear();
	m_template->addItem("(no template)", QString());
	for (const Template& t : m_doc.templates)
		if (t.kind == (online ? "online" : "offline"))
			m_template->addItem(t.name, t.name);
	m_template->setCurrentIndex(qMax(0, m_template->findData(wanted)));
	m_template->blockSignals(false);
	applyProfile();
	applyTemplate();
	refreshRequest();
}

void NewLicenseDialog::applyTemplate()
{
	LicenseDraft draft;
	const QString name = m_template->currentData().toString();
	if (!name.isEmpty() && draftFromTemplate(m_doc, name, draft))
	{
		m_values->setup(m_doc, draft.values);
		const bool noDates = m_doc.checks.time == "off" && !isOnline();
		m_from->setText(noDates ? QString() : draft.validFrom);
		m_until->setText(noDates ? QString() : draft.validUntil);
		m_seats->setValue(qMax(1, draft.seats));
	}
	else
	{
		m_values->setup(m_doc, {}, true);
		m_from->clear();
		m_until->clear();
		m_seats->setValue(1);
	}
}

void NewLicenseDialog::refreshRequest()
{
	if (isOnline())
	{
		m_buttons->button(QDialogButtonBox::Ok)->setEnabled(true);
		return;
	}
	const bool bind = m_bind->isChecked();
	m_request->setVisible(bind);
	m_unboundWarning->setVisible(!bind && m_doc.checks.binding != "off");
	QString text;
	bool ok = true;
	if (!bind)
	{
		text = "Not bound: this license runs on any machine.";
		ok = analyzeRequest(QString()).canIssue(false);
	}
	else
	{
		const RequestInfo info = analyzeRequest(m_request->toPlainText());
		ok = info.canIssue(true);
		if (info.kind == RequestInfo::notBound)
			text = "Paste the request code or hardware id of the customer's PC, or choose \"Not bound\".";
		else if (info.kind == RequestInfo::whitespaceOnly)
			text = "Only spaces or line breaks entered: there is nothing to bind to. Paste a request code or choose \"Not bound\".";
		else
			text = info.text();
	}
	m_requestInfo->setText(text);
	m_requestInfo->setObjectName(ok ? "muted" : "crit");
	m_requestInfo->style()->unpolish(m_requestInfo);
	m_requestInfo->style()->polish(m_requestInfo);
	m_buttons->button(QDialogButtonBox::Ok)->setEnabled(ok);
}

OfflineIssue NewLicenseDialog::issue() const
{
	OfflineIssue i;
	i.customerId = m_customer->currentData().toString();
	i.name = m_name->text().trimmed();
	i.bind = m_bind->isChecked();
	i.requestText = i.bind ? m_request->toPlainText() : QString();
	i.validFrom = m_from->text().trimmed();
	i.validUntil = m_until->text().trimmed();
	i.templateName = m_template->currentData().toString();
	i.values = m_values->values();
	return i;
}

OnlineIssue NewLicenseDialog::onlineIssue() const
{
	OnlineIssue i;
	i.customerId = m_customer->currentData().toString();
	i.templateName = m_template->currentData().toString();
	i.values = m_values->values();
	i.seats = m_seats->value();
	i.validFrom = m_from->text().trimmed();
	i.validUntil = m_until->text().trimmed();
	return i;
}

// ---------------------------------------------------------------- ReissueDialog

ReissueDialog::ReissueDialog(const ProjectDocument& doc, const LicenseRecord& record, const QString& suggestedUntil, QWidget* parent)
	: QDialog(parent), m_record(record)
{
	setWindowTitle("Re-issue license file");
	setMinimumWidth(560);
	m_values = new ValuesEditor;
	m_values->setup(doc, record.values);
	m_from = new QLineEdit(record.validFrom);
	m_until = new QLineEdit(suggestedUntil.isEmpty() ? record.validUntil : suggestedUntil);
	m_from->setPlaceholderText("YYYY-MM-DD, empty = from now on");
	m_until->setPlaceholderText("YYYY-MM-DD, empty = no end");
	QFormLayout* form = new QFormLayout;
	form->addRow("Valid from", m_from);
	form->addRow("Valid until (through the end of that day, UTC)", m_until);
	QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	buttons->button(QDialogButtonBox::Ok)->setText("Re-issue file");
	buttons->button(QDialogButtonBox::Ok)->setObjectName("primary");
	QVBoxLayout* top = new QVBoxLayout(this);
	top->setContentsMargins(18, 16, 18, 14);
	top->setSpacing(8);
	top->addWidget(label("Re-issue license file", "h1"));
	top->addWidget(label("Creates a new file with a new issue time and nonce and the values below. The license id, the hardware binding "
						 "and the wrapped key stay the same. The old file remains valid until its own end date.", "muted"));
	top->addWidget(label("Property values", "h2"));
	top->addWidget(m_values);
	top->addLayout(form);
	top->addWidget(buttons);
	m_from->setObjectName("reissueFrom");
	m_until->setObjectName("reissueUntil");
	buttons->setObjectName("reissueButtons");
	connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
}

ReissueChanges ReissueDialog::changes() const
{
	ReissueChanges c;
	c.values = m_values->values();
	c.setValues = c.values != m_record.values;
	c.validFrom = m_from->text().trimmed();
	c.validUntil = m_until->text().trimmed();
	c.setValidity = c.validFrom != m_record.validFrom || c.validUntil != m_record.validUntil;
	return c;
}

// ---------------------------------------------------------------- DeliveryTextDialog

DeliveryTextDialog::DeliveryTextDialog(const ProjectDocument& doc, const LicenseRecord& record, QWidget* parent)
	: QDialog(parent)
{
	setWindowTitle("Delivery text");
	setMinimumWidth(560);
	m_edit = new QPlainTextEdit(doc.deliveryText.trimmed().isEmpty() ? defaultDeliveryText() : doc.deliveryText);
	m_edit->setAccessibleName("Delivery text");
	m_edit->setMinimumHeight(140);
	m_preview = new QPlainTextEdit;
	m_preview->setReadOnly(true);
	m_preview->setAccessibleName("Preview");
	m_preview->setMinimumHeight(110);
	QPushButton* reset = new QPushButton("Reset to default");
	QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	buttons->addButton(reset, QDialogButtonBox::ResetRole);
	buttons->button(QDialogButtonBox::Ok)->setObjectName("primary");
	QVBoxLayout* v = new QVBoxLayout(this);
	v->setContentsMargins(18, 16, 18, 14);
	v->setSpacing(8);
	v->addWidget(label("Delivery text", "h1"));
	v->addWidget(label("Copied by \"Copy delivery text\". Placeholders: {customer} {company} {licenseId} {validUntil} {seats}. "
					   "Offline licenses: attach the license file yourself.", "muted"));
	v->addWidget(m_edit);
	v->addWidget(label("PREVIEW", "h2"));
	v->addWidget(m_preview);
	v->addWidget(buttons);
	m_edit->setObjectName("deliveryEdit");
	m_preview->setObjectName("deliveryPreview");
	reset->setObjectName("deliveryReset");
	buttons->setObjectName("deliveryButtons");
	connect(m_edit, &QPlainTextEdit::textChanged, this, [this, doc, record]() {
		m_preview->setPlainText(expandDeliveryText(doc, record, m_edit->toPlainText()));
	});
	connect(reset, &QPushButton::clicked, this, [this]() { m_edit->setPlainText(defaultDeliveryText()); });
	connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	m_preview->setPlainText(expandDeliveryText(doc, record, m_edit->toPlainText()));
}

QString DeliveryTextDialog::storedText() const
{
	const QString t = m_edit->toPlainText();
	return t == defaultDeliveryText() ? QString() : t;
}

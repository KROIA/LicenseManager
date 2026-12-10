#include "LicenseDialogs.h"

#include "FileCheckReport.h"
#include "PageUtil.h"
#include "ProjectOps.h"
#include "RequestInfo.h"

#include <QCalendarWidget>
#include <QCheckBox>
#include <QComboBox>
#include <QDate>
#include <QMenu>
#include <QToolButton>
#include <QWidgetAction>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QMessageBox>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpressionValidator>
#include <QScrollArea>
#include <QSpinBox>
#include <QStyle>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

using namespace LicenseTool;
using PageUtil::label;

// A YYYY-MM-DD line edit with a calendar button; with `from`, also "+30 days" / "+365 days" counted from that
// field's date (today when it is empty). The edit stays free text: empty keeps meaning "no date".
static QWidget* dateRow(QLineEdit* edit, QLineEdit* from = nullptr)
{
	QWidget* row = new QWidget;
	QHBoxLayout* h = new QHBoxLayout(row);
	h->setContentsMargins(0, 0, 0, 0);
	h->addWidget(edit, 1);
	QToolButton* pick = new QToolButton;
	pick->setText("...");
	pick->setToolTip("Pick a date");
	pick->setObjectName(edit->objectName() + "Pick");
	QMenu* menu = new QMenu(pick);
	QCalendarWidget* cal = new QCalendarWidget;
	QWidgetAction* act = new QWidgetAction(menu);
	act->setDefaultWidget(cal);
	menu->addAction(act);
	QObject::connect(menu, &QMenu::aboutToShow, cal, [edit, cal] {
		const QDate d = QDate::fromString(edit->text().trimmed().left(10), Qt::ISODate);
		cal->setSelectedDate(d.isValid() ? d : QDate::currentDate());
	});
	QObject::connect(cal, &QCalendarWidget::clicked, menu, [edit, menu](const QDate& d) {
		edit->setText(d.toString(Qt::ISODate));
		menu->close();
	});
	pick->setMenu(menu);
	pick->setPopupMode(QToolButton::InstantPopup);
	h->addWidget(pick);
	if (from)
		for (int days : {30, 365})
		{
			QPushButton* b = new QPushButton(QString("+%1 days").arg(days));
			b->setObjectName(edit->objectName() + "Plus" + QString::number(days));
			b->setToolTip("Valid from date (today when empty) plus " + QString::number(days) + " days");
			QObject::connect(b, &QPushButton::clicked, edit, [edit, from, days] {
				const QDate f = QDate::fromString(from->text().trimmed().left(10), Qt::ISODate);
				edit->setText((f.isValid() ? f : QDate::currentDate()).addDays(days).toString(Qt::ISODate));
			});
			h->addWidget(b);
		}
	return row;
}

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

// ---------------------------------------------------------------- PcListEditor

namespace
{
	QString shortId(const QString& id) { return id.left(12) + QChar(0x2026); }

	void setLabelStyle(QLabel* l, const char* name)
	{
		l->setObjectName(name);
		l->style()->unpolish(l);
		l->style()->polish(l);
	}
}

PcListEditor::PcListEditor(const ProjectDocument& doc, const QList<SeatPc>& existing, bool online, QWidget* parent)
	: QWidget(parent), m_doc(doc), m_existing(existing), m_online(online)
{
	for (const SeatPc& p : existing)
		m_entries.append({ p.name, p.hardwareId, QString() });

	m_table = PageUtil::makeTable({ "PC name", "Hardware id", "Status" });
	m_table->setMinimumHeight(110);
	m_table->setMaximumHeight(200);
	m_table->setToolTip("The PCs the license is bound to. Each PC runs the license on its own hardware id.");
	m_name = new QLineEdit;
	m_name->setMaxLength(64);
	m_name->setPlaceholderText("PC name (for example: Office 3)");
	m_name->setToolTip("A name of your own for this PC, 1 to 64 characters, unique in this license. It stays in this project and is not written into the license file.");
	m_code = new QPlainTextEdit;
	m_code->setFixedHeight(56);
	m_code->setPlaceholderText("Paste the request code (LMREQ1:...) or the hardware id of this PC.");
	m_code->setToolTip("The request code the customer's app created on this PC, or a bare hardware id (then the application key is not wrapped for that PC).");
	m_info = PageUtil::label(QString(), "muted");
	m_add = new QPushButton("Add PC");
	m_import = new QPushButton("Import lines...");
	m_import->setToolTip("Add many PCs at once: one line per PC, \"name\", a TAB or ';', then the request code.");
	m_rename = new QPushButton("Rename...");
	m_remove = new QPushButton("Remove");
	m_remove->setToolTip("Takes the PC out of the list. A file that was sent earlier keeps working on it until its end date.");

	QHBoxLayout* tableButtons = new QHBoxLayout;
	tableButtons->addWidget(m_rename);
	tableButtons->addWidget(m_remove);
	tableButtons->addStretch(1);
	QHBoxLayout* addButtons = new QHBoxLayout;
	addButtons->addWidget(m_add);
	addButtons->addWidget(m_import);
	addButtons->addStretch(1);
	QVBoxLayout* v = new QVBoxLayout(this);
	v->setContentsMargins(0, 0, 0, 0);
	v->setSpacing(6);
	v->addWidget(m_table);
	v->addLayout(tableButtons);
	v->addWidget(m_name);
	v->addWidget(m_code);
	v->addWidget(m_info);
	v->addLayout(addButtons);

	m_table->setObjectName("pcTable");
	m_name->setObjectName("pcName");
	m_code->setObjectName("pcCode");
	m_info->setProperty("testId", "pcInfo");
	m_add->setObjectName("pcAdd");
	m_import->setObjectName("pcImport");
	m_rename->setObjectName("pcRename");
	m_remove->setObjectName("pcRemove");

	connect(m_name, &QLineEdit::textChanged, this, &PcListEditor::refreshInput);
	connect(m_code, &QPlainTextEdit::textChanged, this, &PcListEditor::refreshInput);
	connect(m_table, &QTableWidget::itemSelectionChanged, this, [this]() {
		const bool sel = !m_table->selectedItems().isEmpty();
		m_rename->setEnabled(sel);
		m_remove->setEnabled(sel);
	});
	connect(m_add, &QPushButton::clicked, this, [this]() {
		const QString err = addPc(m_name->text(), m_code->toPlainText());
		if (!err.isEmpty())
			return;
		m_name->clear();
		m_code->clear();
	});
	connect(m_remove, &QPushButton::clicked, this, [this]() {
		if (m_table->currentRow() >= 0)
			removeRow(m_table->currentRow());
	});
	connect(m_rename, &QPushButton::clicked, this, [this]() {
		const int row = m_table->currentRow();
		if (row < 0)
			return;
		bool ok = false;
		const QString name = QInputDialog::getText(this, "Rename PC", "New name:", QLineEdit::Normal, m_entries[row].name, &ok);
		if (!ok)
			return;
		const QString err = renameRow(row, name);
		if (!err.isEmpty())
			QMessageBox::warning(this, "Rename PC", err);
	});
	connect(m_import, &QPushButton::clicked, this, [this]() {
		QDialog dlg(this);
		dlg.setWindowTitle("Import PCs");
		dlg.setMinimumWidth(560);
		QPlainTextEdit* text = new QPlainTextEdit;
		text->setPlaceholderText("Office 1;LMREQ1:...\nOffice 2<TAB>LMREQ1:...");
		QLabel* error = PageUtil::label(QString(), "crit");
		QDialogButtonBox* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
		QVBoxLayout* dv = new QVBoxLayout(&dlg);
		dv->addWidget(PageUtil::label("One PC per line: name, a TAB or ';', then the request code or hardware id.", "muted"));
		dv->addWidget(text);
		dv->addWidget(error);
		dv->addWidget(box);
		connect(box, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
		connect(box, &QDialogButtonBox::accepted, &dlg, [&]() {
			const QString err = importLines(text->toPlainText());
			if (err.isEmpty())
				dlg.accept();
			else
				error->setText(err);
		});
		dlg.exec();
		text->setPlainText(QString());   // request codes hold machine keys
	});
	refreshTable();
	refreshInput();
}

PcListEditor::~PcListEditor()
{
	m_code->setPlainText(QString());
	for (Entry& e : m_entries)
		wipeString(e.requestText);
}

void PcListEditor::setOnline(bool online)
{
	if (online == m_online)
		return;
	m_online = online;
	for (Entry& e : m_entries)
		wipeString(e.requestText);
	m_entries.clear();   // the ids of the other kind do not apply
	refreshTable();
}

QList<SeatPc> PcListEditor::pcs() const
{
	QList<SeatPc> out;
	for (const Entry& e : m_entries)
		out.append({ e.name, e.hardwareId });
	return out;
}

QString PcListEditor::idOf(const QString& text) const
{
	if (!m_online)
		return hardwareIdFromInput(text);
	LicenseManager::HardwareId::LicenseRequest req;
	if (LicenseManager::HardwareId::parseLicenseRequest(text.trimmed().toStdString(), req))
	{
		wipeStd(req.machineKey);
		return QString::fromStdString(req.onlineHardwareId);
	}
	return hardwareIdFromInput(text);   // a bare hardware id
}

QList<PcRequest> PcListEditor::requests() const
{
	QList<PcRequest> out;
	for (const Entry& e : m_entries)
		out.append({ e.name, e.requestText, e.requestText.isEmpty() ? e.hardwareId : QString() });
	return out;
}

QString PcListEditor::check(const QList<Entry>& list) const
{
	QList<PcRequest> reqs;
	for (const Entry& e : list)
		reqs.append({ e.name, e.requestText, e.requestText.isEmpty() ? e.hardwareId : QString() });
	return validatePcRequests(m_doc, reqs, m_existing, m_online);
}

bool PcListEditor::isValid() const { return !m_entries.isEmpty() && check(m_entries).isEmpty(); }

QStringList PcListEditor::removedNames() const
{
	QStringList out;
	for (const SeatPc& p : m_existing)
	{
		bool found = false;
		for (const Entry& e : m_entries)
			found = found || (e.requestText.isEmpty() && e.hardwareId == p.hardwareId);
		if (!found)
			out << p.name;
	}
	return out;
}

bool PcListEditor::changed() const
{
	if (m_entries.size() != m_existing.size())
		return true;
	for (int i = 0; i < m_entries.size(); ++i)
		if (!m_entries[i].requestText.isEmpty() || m_entries[i].hardwareId != m_existing[i].hardwareId || m_entries[i].name != m_existing[i].name)
			return true;
	return false;
}

QString PcListEditor::addPc(const QString& name, const QString& requestText)
{
	QList<Entry> list = m_entries;
	list.append({ name.trimmed(), idOf(requestText), requestText.trimmed() });
	if (list.size() > kMaxSeatPcs)
		return QString("A license holds at most %1 PCs").arg(kMaxSeatPcs);
	const QString err = check(list);
	if (!err.isEmpty())
		return err;
	m_entries = list;
	refreshTable();
	emit edited();
	return QString();
}

QString PcListEditor::importLines(const QString& text)
{
	QList<Entry> list = m_entries;
	const QStringList lines = text.split('\n');
	for (int i = 0; i < lines.size(); ++i)
	{
		const QString line = QString(lines[i]).remove('\r');
		if (line.trimmed().isEmpty())
			continue;
		int sep = line.indexOf('\t');
		if (sep < 0)
			sep = line.indexOf(';');
		if (sep < 0)
			return QString("Line %1: expected the name, a TAB or ';', then the request code").arg(i + 1);
		const QString code = line.mid(sep + 1).trimmed();
		list.append({ line.left(sep).trimmed(), idOf(code), code });
		const QString err = list.size() > kMaxSeatPcs ? QString("A license holds at most %1 PCs").arg(kMaxSeatPcs) : check(list);
		if (!err.isEmpty())
			return QString("Line %1: %2").arg(i + 1).arg(err);
	}
	m_entries = list;
	refreshTable();
	emit edited();
	return QString();
}

QString PcListEditor::renameRow(int row, const QString& nameIn)
{
	const QString name = nameIn.trimmed();
	if (row < 0 || row >= m_entries.size())
		return "No such PC";
	if (name.isEmpty() || name.size() > 64)
		return "The name needs 1 to 64 characters";
	for (int i = 0; i < m_entries.size(); ++i)
		if (i != row && m_entries[i].name.compare(name, Qt::CaseInsensitive) == 0)
			return "Another PC has this name";
	m_entries[row].name = name;
	refreshTable();
	emit edited();
	return QString();
}

void PcListEditor::removeRow(int row)
{
	if (row < 0 || row >= m_entries.size())
		return;
	wipeString(m_entries[row].requestText);
	m_entries.removeAt(row);
	refreshTable();
	emit edited();
}

void PcListEditor::refreshTable()
{
	m_table->setRowCount(m_entries.size());
	static const QRegularExpression bare(QRegularExpression::anchoredPattern("[0-9a-f]{64}"));
	for (int i = 0; i < m_entries.size(); ++i)
	{
		const Entry& e = m_entries[i];
		const QString status = e.requestText.isEmpty() ? "in the file" : bare.match(e.requestText).hasMatch() ? "new, bare id (no wrapped key)" : "new";
		m_table->setItem(i, 0, new QTableWidgetItem(e.name));
		QTableWidgetItem* id = new QTableWidgetItem(shortId(e.hardwareId));
		id->setToolTip(e.hardwareId);
		m_table->setItem(i, 1, id);
		m_table->setItem(i, 2, new QTableWidgetItem(status));
	}
	const bool sel = !m_table->selectedItems().isEmpty();
	m_rename->setEnabled(sel);
	m_remove->setEnabled(sel);
	refreshInput();
}

void PcListEditor::refreshInput()
{
	const bool full = m_entries.size() >= kMaxSeatPcs;
	const QString name = m_name->text(), code = m_code->toPlainText();
	QString text;
	bool bad = false;
	if (full)
		text = QString("A license holds at most %1 PCs.").arg(kMaxSeatPcs);
	else if (name.trimmed().isEmpty() && code.trimmed().isEmpty())
		text = m_entries.isEmpty() ? "Add at least one PC: its name and request code, or import lines." : QString("%1 PC(s) in the list.").arg(m_entries.size());
	else
	{
		QList<Entry> list = m_entries;
		list.append({ name.trimmed(), idOf(code), code.trimmed() });
		text = check(list);
		bad = !text.isEmpty();
		if (!bad)
			text = "Ready to add.";
	}
	m_add->setEnabled(!full && !bad && !(name.trimmed().isEmpty() && code.trimmed().isEmpty()));
	m_add->setToolTip(full ? QString("A license holds at most %1 PCs").arg(kMaxSeatPcs) : "Adds the PC to the list.");
	m_import->setEnabled(!full);
	m_info->setText(text);
	setLabelStyle(m_info, bad || full ? "crit" : "muted");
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
	m_bindPcs = new QCheckBox("Bind seats to PCs (a list of PCs instead of one machine)");
	m_bindPcs->setToolTip("The license works on every PC of a list you build here: one request code per PC. Removing a PC later needs a new file; the old file keeps working until its end date.");
	m_pcs = new PcListEditor(doc);
	m_unboundWarning = label("Warning: an offline license cannot be revoked. A license that is not bound to a machine can be copied to any PC "
							 "and keeps working until its end date.", "warn");

	QFormLayout* form = new QFormLayout;
	form->addRow("Kind", m_kind);
	form->addRow("Customer", m_customer);
	form->addRow("Template", m_template);
	form->addRow("License name", m_name);
	form->addRow("Seats", m_seats);
	m_from->setObjectName("newFrom");
	m_until->setObjectName("newUntil");
	form->addRow("Valid from", dateRow(m_from));
	form->addRow("Valid until (through the end of that day, UTC)", dateRow(m_until, m_from));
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
	top->addWidget(m_bindPcs);   // offline and online
	top->addWidget(m_pcs);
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
	m_fromLabel = qobject_cast<QLabel*>(form->labelForField(m_from->parentWidget()));
	m_untilLabel = qobject_cast<QLabel*>(form->labelForField(m_until->parentWidget()));

	// Stable names for the GUI tests (labels keep their style name in objectName, so they get a testId property).
	m_kind->setObjectName("newKind");
	m_customer->setObjectName("newCustomer");
	m_template->setObjectName("newTemplate");
	m_name->setObjectName("newName");
	m_seats->setObjectName("newSeats");
	m_bind->setObjectName("newBind");
	m_unbound->setObjectName("newUnbound");
	m_request->setObjectName("newRequest");
	m_bindPcs->setObjectName("newBindPcs");
	m_pcs->setObjectName("newPcs");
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
	connect(m_bindPcs, &QCheckBox::toggled, this, &NewLicenseDialog::refreshRequest);
	connect(m_pcs, &PcListEditor::edited, this, &NewLicenseDialog::refreshRequest);
	connect(m_buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
	connect(m_buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	applyKind();
}

NewLicenseDialog::~NewLicenseDialog()
{
	m_request->setPlainText(QString());   // best effort: the pasted code holds a machine key
}

bool NewLicenseDialog::isOnline() const { return m_kind->currentData().toString() == "online"; }

// The PC list needs binding, and no TPM key can be required (a seat list has none). Online licenses: not yet.
bool NewLicenseDialog::usePcs() const
{
	if (isOnline())
		return m_doc.serverProtocol >= 2 && m_bindPcs->isChecked();
	return m_doc.checks.binding != "off" && m_doc.checks.tpmKey != "required" && m_bindPcs->isChecked();
}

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
	for (QWidget* w : {m_from->parentWidget(), m_until->parentWidget(), static_cast<QWidget*>(m_fromLabel), static_cast<QWidget*>(m_untilLabel)})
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
	const bool pcs = usePcs();
	const CheckProfile& checks = m_doc.checks;
	m_pcs->setOnline(isOnline());
	m_pcs->setVisible(pcs);
	if (m_shownPcs != int(pcs))
	{
		m_shownPcs = int(pcs);
		QTimer::singleShot(0, this, [this] { adjustSize(); });   // after the layout saw the visibility change
	}
	if (isOnline())
	{
		// An older server ignores PC lists: the choice is shown but off until the project's server is redeployed.
		const bool known = m_doc.serverProtocol >= 2;
		m_bindPcs->setVisible(true);
		m_bindPcs->setEnabled(known);
		m_bindPcs->setToolTip(known ? "The license works on a list of PCs, one request code per PC. The server lets only these PCs take a seat; seats = number of PCs."
									: "Redeploy the server first: an older server ignores PC lists.");
		m_seats->setVisible(!pcs);
		m_seatsLabel->setVisible(!pcs);
		m_buttons->button(QDialogButtonBox::Ok)->setEnabled(!pcs || m_pcs->isValid());
		return;
	}
	m_bindPcs->setEnabled(true);
	m_bindPcs->setVisible(checks.binding != "off" && checks.tpmKey != "required");
	// Radio buttons only when there is a choice; a single forced option is no button to click.
	const bool choice = checks.binding != "off" && checks.binding != "required" && checks.tpmKey != "required";
	m_bind->setVisible(!pcs && choice);
	m_unbound->setVisible(!pcs && choice);
	m_requestInfo->setVisible(!pcs);
	if (checks.binding == "off")
	{
		m_request->setVisible(false);
		m_unboundWarning->setVisible(false);
		m_requestInfo->setText("Hardware binding is off on the Checks page: this license runs on any machine. "
							   "To bind licenses to one PC or a list of PCs, set Hardware binding to optional or required there.");
		m_requestInfo->setObjectName("muted");
		m_requestInfo->style()->unpolish(m_requestInfo);
		m_requestInfo->style()->polish(m_requestInfo);
		m_buttons->button(QDialogButtonBox::Ok)->setEnabled(analyzeRequest(QString()).canIssue(false));
		return;
	}
	if (pcs)
	{
		m_request->setVisible(false);
		m_unboundWarning->setVisible(false);
		m_buttons->button(QDialogButtonBox::Ok)->setEnabled(m_pcs->isValid());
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
	if (usePcs())
		i.pcs = m_pcs->requests();
	else
	{
		i.bind = m_bind->isChecked();
		i.requestText = i.bind ? m_request->toPlainText() : QString();
	}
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
	if (usePcs())
	{
		i.pcs = m_pcs->pcs();
		i.seats = static_cast<int>(i.pcs.size());
	}
	else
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
	m_from->setObjectName("reissueFrom");
	m_until->setObjectName("reissueUntil");
	QFormLayout* form = new QFormLayout;
	form->addRow("Valid from", dateRow(m_from));
	form->addRow("Valid until (through the end of that day, UTC)", dateRow(m_until, m_from));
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
	if (!record.pcs.isEmpty())
	{
		// Kept PCs keep their wrapped key; only new PCs need a request code.
		m_pcs = new PcListEditor(doc, record.pcs);
		m_removedWarning = label(QString(), "warn");
		m_removedWarning->setVisible(false);
		top->addWidget(label("PCs", "h2"));
		top->addWidget(m_pcs);
		top->addWidget(m_removedWarning);
		m_pcs->setObjectName("reissuePcs");
		m_removedWarning->setProperty("testId", "reissueRemovedWarning");
		const QString until = record.validUntil.isEmpty() ? QString("forever (the license has no end date)") : PageUtil::dateOnly(record.validUntil);
		auto refresh = [this, buttons, until]() {
			const QStringList removed = m_pcs->removedNames();
			m_removedWarning->setText(removed.isEmpty() ? QString()
				: "The old file keeps working on removed PCs (" + removed.join(", ") + ") until " + until + ". A license file cannot be revoked offline.");
			m_removedWarning->setVisible(!removed.isEmpty());
			buttons->button(QDialogButtonBox::Ok)->setEnabled(m_pcs->isValid());
		};
		connect(m_pcs, &PcListEditor::edited, this, refresh);
	}
	top->addWidget(buttons);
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
	if (m_pcs && m_pcs->changed())
	{
		c.setPcs = true;
		c.pcs = m_pcs->requests();
	}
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

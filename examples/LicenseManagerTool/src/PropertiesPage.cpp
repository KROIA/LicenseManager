#include "PropertiesPage.h"

#include "LicenseDialogs.h"
#include "PageUtil.h"
#include "ProjectOps.h"
#include "Session.h"

#include <functional>

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpressionValidator>
#include <QSpinBox>
#include <QSplitter>
#include <QTabWidget>
#include <QVBoxLayout>

using namespace LicenseTool;
using PageUtil::label;

static const int kKeyRole = Qt::UserRole;

static QWidget* splitPane(QWidget* left, QWidget* right)
{
	QSplitter* s = new QSplitter;
	s->addWidget(left);
	s->addWidget(right);
	s->setStretchFactor(0, 1);
	s->setStretchFactor(1, 1);
	s->setChildrenCollapsible(false);
	s->setSizes({440, 560});
	return s;
}

PropertiesPage::PropertiesPage(Session* session, QWidget* parent)
	: QFrame(parent), m_session(session)
{
	setObjectName("page");
	m_tabs = new QTabWidget;

	// Definitions
	QPushButton* newProp = new QPushButton("New property...");
	newProp->setObjectName("primary");
	m_propTable = PageUtil::makeTable({"Key", "Type", "Default", "Label", "Status"}, 3);
	m_propTable->setAccessibleName("Property definitions");
	m_propCount = label(QString(), "muted", false);
	m_propDetail = PageUtil::makeDetailArea();
	QWidget* pl = new QWidget;
	QVBoxLayout* pll = new QVBoxLayout(pl);
	pll->setContentsMargins(12, 12, 6, 8);
	QHBoxLayout* pbar = new QHBoxLayout;
	pbar->addWidget(m_propCount, 1);
	pbar->addWidget(newProp);
	pll->addLayout(pbar);
	pll->addWidget(m_propTable, 1);
	m_tabs->addTab(splitPane(pl, m_propDetail), "Property definitions");

	// Templates
	QPushButton* newTpl = new QPushButton("New template...");
	newTpl->setObjectName("primary");
	m_tplTable = PageUtil::makeTable({"Name", "Kind", "Seats", "Valid days"}, 0);
	m_tplTable->setAccessibleName("Templates");
	m_tplCount = label(QString(), "muted", false);
	m_tplDetail = PageUtil::makeDetailArea();
	QWidget* tl = new QWidget;
	QVBoxLayout* tll = new QVBoxLayout(tl);
	tll->setContentsMargins(12, 12, 6, 8);
	QHBoxLayout* tbar = new QHBoxLayout;
	tbar->addWidget(m_tplCount, 1);
	tbar->addWidget(newTpl);
	tll->addLayout(tbar);
	tll->addWidget(m_tplTable, 1);
	m_tabs->addTab(splitPane(tl, m_tplDetail), "Templates");

	QVBoxLayout* top = new QVBoxLayout(this);
	top->setContentsMargins(20, 14, 20, 0);
	top->addWidget(label("Properties and templates", "h1"));
	top->addWidget(m_tabs, 1);

	connect(newProp, &QPushButton::clicked, this, [this]() {
		if (!confirmDiscard(m_propDirty, "property"))
			return;
		m_addingProp = true;
		m_propTable->clearSelection();
		showProperty();
	});
	connect(newTpl, &QPushButton::clicked, this, [this]() {
		if (!confirmDiscard(m_tplDirty, "template"))
			return;
		m_addingTpl = true;
		m_tplTable->clearSelection();
		showTemplate();
	});
	// Row change: ask first when the form has edits; on Cancel the selection goes back to the form's row.
	auto rowChange = [this](QTableWidget* table, QString& selected, bool& adding, bool& dirty, const QString& what, std::function<void()> show) {
		const auto items = table->selectedItems();
		if (items.isEmpty())
			return;
		const QString key = items.first()->data(kKeyRole).toString();
		if (key == selected && !adding)
			return;
		if (!confirmDiscard(dirty, what))
		{
			table->blockSignals(true);
			table->clearSelection();
			for (int r = 0; r < table->rowCount() && !adding; ++r)
				if (table->item(r, 0)->data(kKeyRole).toString() == selected)
					table->selectRow(r);
			table->blockSignals(false);
			return;
		}
		selected = key;
		adding = false;
		show();
	};
	connect(m_propTable, &QTableWidget::itemSelectionChanged, this, [=]() { rowChange(m_propTable, m_selProp, m_addingProp, m_propDirty, "property", [this]() { showProperty(); }); });
	connect(m_tplTable, &QTableWidget::itemSelectionChanged, this, [=]() { rowChange(m_tplTable, m_selTpl, m_addingTpl, m_tplDirty, "template", [this]() { showTemplate(); }); });
	auto reset = [this]() {
		// A new project: nothing of the previous one (selection, forms) carries over.
		m_selProp.clear();
		m_selTpl.clear();
		m_addingProp = m_addingTpl = false;
		m_propDirty = m_tplDirty = false;
		m_tabs->setCurrentIndex(0);
		refresh();
	};
	connect(session, &Session::opened, this, reset);
	connect(session, &Session::closed, this, reset);
	connect(session, &Session::changed, this, &PropertiesPage::refresh);
	refresh();
}

bool PropertiesPage::confirmDiscard(bool& dirty, const QString& what)
{
	if (!dirty)
		return true;
	if (QMessageBox::question(this, "Unsaved " + what + " form", "The " + what + " form has edits that were not saved. Discard them?",
							  QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Discard)
		return false;
	dirty = false;
	return true;
}

void PropertiesPage::showTemplates(bool templates) { m_tabs->setCurrentIndex(templates ? 1 : 0); }

void PropertiesPage::refresh()
{
	fillProperties();
	if (!m_propDirty)
		showProperty();
	fillTemplates();
	if (!m_tplDirty)
		showTemplate();
}

// ---------------------------------------------------------------- properties

void PropertiesPage::fillProperties()
{
	m_propTable->blockSignals(true);
	m_propTable->setRowCount(0);
	if (!m_session->isOpen())
	{
		m_propTable->blockSignals(false);
		m_propCount->clear();
		return;
	}
	const ProjectDocument& doc = m_session->document();
	int selectRow = -1;
	for (const Property& p : doc.properties)
	{
		const int row = m_propTable->rowCount();
		m_propTable->insertRow(row);
		const QStringList cells = {p.key, p.type, PageUtil::displayValue(p, p.defaultValue), p.label, p.retired ? "Retired" : "Active"};
		for (int c = 0; c < cells.size(); ++c)
		{
			QTableWidgetItem* it = new QTableWidgetItem(cells.at(c));
			it->setData(kKeyRole, p.key);
			if (p.retired)
			{
				QFont f = it->font();
				f.setStrikeOut(true);
				it->setFont(f);
			}
			m_propTable->setItem(row, c, it);
		}
		if (p.key == m_selProp)
			selectRow = row;
	}
	if (selectRow < 0 && !m_addingProp && m_propTable->rowCount() > 0)
	{
		selectRow = 0;
		m_selProp = m_propTable->item(0, 0)->data(kKeyRole).toString();
	}
	if (selectRow >= 0 && !m_addingProp)
		m_propTable->selectRow(selectRow);
	m_propCount->setText(QString("%1 of %2 properties").arg(doc.properties.size()).arg(kMaxProperties));
	m_propTable->blockSignals(false);
}

void PropertiesPage::showProperty()
{
	m_propDirty = false;
	if (!m_session->isOpen())
	{
		PageUtil::setDetail(m_propDetail, new QWidget);
		return;
	}
	const ProjectDocument& doc = m_session->document();
	const Property* found = nullptr;
	if (!m_addingProp)
		for (const Property& p : doc.properties)
			if (p.key == m_selProp)
				found = &p;
	if (!found && !m_addingProp)
	{
		QWidget* empty = new QWidget;
		QVBoxLayout* ev = new QVBoxLayout(empty);
		ev->setContentsMargins(16, 14, 16, 14);
		ev->addWidget(label("No property defined. Properties are the values a license can carry, for example a feature switch or a limit.", "muted"));
		ev->addStretch(1);
		PageUtil::setDetail(m_propDetail, empty);
		return;
	}
	const Property before = found ? *found : Property();
	const bool adding = m_addingProp;
	const bool locked = !adding && !doc.licenses.isEmpty();
	const bool used = !adding && propertyUsedByLicense(doc, before.key);

	QWidget* w = new QWidget;
	QVBoxLayout* v = new QVBoxLayout(w);
	v->setContentsMargins(16, 14, 16, 14);
	v->setSpacing(8);
	v->addWidget(label(adding ? "New property" : before.key, "h1"));

	QLineEdit* key = new QLineEdit(before.key);
	key->setPlaceholderText("a-z, 0-9, _ and .");
	key->setEnabled(!locked);
	QComboBox* type = new QComboBox;
	type->addItems({"bool", "int", "text"});
	type->setCurrentText(adding ? "bool" : before.type);
	type->setEnabled(!locked);
	QCheckBox* defBool = new QCheckBox("On by default");
	defBool->setChecked(before.defaultValue == "1");
	QLineEdit* defText = new QLineEdit(adding ? QString() : before.defaultValue);
	QLineEdit* label_ = new QLineEdit(before.label);
	QPlainTextEdit* desc = new QPlainTextEdit(before.description);
	desc->setFixedHeight(56);
	QCheckBox* retired = new QCheckBox("Hide in the license editors");
	retired->setChecked(before.retired);
	retired->setEnabled(!adding);
	QFormLayout* form = new QFormLayout;
	form->addRow("Key", key);
	form->addRow("Type", type);
	form->addRow("Default", defBool);
	form->addRow(QString(), defText);
	form->addRow("Label", label_);
	form->addRow("Description", desc);
	form->addRow("Retired", retired);
	// typing can only produce the key rule of ProjectModel (^[a-z][a-z0-9_.]{0,39}$); "lm." is still checked on save
	key->setValidator(new QRegularExpressionValidator(QRegularExpression("[a-z][a-z0-9_.]{0,39}"), key));
	auto tip = [form](QWidget* field, const QString& text) {
		field->setToolTip(text);
		if (QWidget* l = form->labelForField(field))
			l->setToolTip(text);
	};
	tip(key, "Name of the value in the license file and in the generated code (accessor name). "
			 "Lowercase letters, digits, _ and ., starts with a letter, at most 40 characters. Locked once the project has licenses.");
	tip(type, "Kind of value: bool (on/off switch), int (whole number, e.g. a limit) or text. Locked once the project has licenses.");
	tip(defBool, "Prefills the license editor for new licenses and templates. A license stores only enabled values; a missing value means off, 0 or empty, also in the generated code.");
	tip(defText, "Prefills the license editor for new licenses and templates. A license stores only enabled values; a missing value means off, 0 or empty, also in the generated code.");
	tip(label_, "Readable name shown in the license editors and as comment in the generated code. "
				"Not stored in licenses; can be changed at any time. Empty = the key is shown.");
	tip(desc, "Your own note about the property. Only kept in the project file.");
	tip(retired, "Hides the property in the license editors, and new licenses made from a template no longer get it. "
				  "Existing licenses keep their value; templates keep theirs for when the property is un-retired.");
	v->addLayout(form);
	if (locked)
		v->addWidget(label("Key and type are locked: the project has licenses." +
						   QString(used ? " A license uses this property, so it can only be retired, not deleted." : QString()), "muted"));
	auto touched = [this]() { m_propDirty = true; };
	connect(key, &QLineEdit::textChanged, this, touched);
	connect(type, QOverload<int>::of(&QComboBox::currentIndexChanged), this, touched);
	connect(defBool, &QCheckBox::toggled, this, touched);
	connect(defText, &QLineEdit::textChanged, this, touched);
	connect(label_, &QLineEdit::textChanged, this, touched);
	connect(desc, &QPlainTextEdit::textChanged, this, touched);
	connect(retired, &QCheckBox::toggled, this, touched);
	QLabel* warn = label(QString(), "warn");
	v->addWidget(warn);

	auto collect = [=]() {
		Property p = before;
		p.key = key->text().trimmed();
		p.type = type->currentText();
		p.defaultValue = p.type == "bool" ? (defBool->isChecked() ? "1" : "0") : defText->text();
		p.label = label_->text().trimmed();
		p.description = desc->toPlainText();
		return p;
	};
	auto update = [=]() {
		const bool isBool = type->currentText() == "bool";
		defBool->setVisible(isBool);
		defText->setVisible(!isBool);
		const QStringList warnings = propertyWarnings(adding ? nullptr : &before, collect());
		warn->setText(warnings.join("\n"));
		warn->setVisible(!warnings.isEmpty());
	};
	connect(type, QOverload<int>::of(&QComboBox::currentIndexChanged), this, update);
	connect(defBool, &QCheckBox::toggled, this, update);
	connect(defText, &QLineEdit::textChanged, this, update);
	update();

	QPushButton* save = new QPushButton("Save property");
	save->setObjectName("primary");
	QPushButton* del = new QPushButton("Delete property");
	del->setEnabled(!adding && !used);
	PageUtil::hideUnless(del, !adding);
	QHBoxLayout* buttons = new QHBoxLayout;
	buttons->addWidget(save);
	buttons->addWidget(del);
	buttons->addStretch(1);
	v->addLayout(buttons);
	v->addWidget(label("Key: lowercase letters, digits, _ and ., starts with a letter, at most 40 characters, unique; the prefix lm. is reserved. "
					   "Values: bool 1 or 0, int a signed 64-bit number, text up to 256 characters. The default only prefills the license editor; a license without the value means off, 0 or empty.", "muted"));
	v->addStretch(1);

	connect(save, &QPushButton::clicked, this, [=]() {
		const Property after = collect();
		const QStringList warnings = propertyWarnings(adding ? nullptr : &before, after);
		if (!warnings.isEmpty() &&
			QMessageBox::warning(this, "Save property", warnings.join("\n\n") + "\n\nSave anyway?", QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
			return;
		QString error;
		ProjectDocument& d = m_session->document();
		if (adding)
		{
			if (!addProperty(d, after, &error))
			{
				QMessageBox::warning(this, "Property not added", error);
				return;
			}
			m_addingProp = false;
		}
		else
		{
			Property changed = after;
			changed.retired = before.retired;
			if (!changeProperty(d, before.key, changed, &error) ||
				(retired->isChecked() != before.retired && !setPropertyRetired(d, after.key, retired->isChecked(), &error)))
			{
				QMessageBox::warning(this, "Property not saved", error);
				m_session->markChanged();   // part of it may have been applied
				return;
			}
		}
		m_selProp = after.key;
		m_propDirty = false;
		m_session->markChanged();
	});
	connect(del, &QPushButton::clicked, this, [=]() {
		if (QMessageBox::question(this, "Delete property", "Delete property " + before.key + "? It is also removed from the templates.",
								  QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
			return;
		QString error;
		if (!deleteProperty(m_session->document(), before.key, &error))
		{
			QMessageBox::warning(this, "Property not deleted", error);
			return;
		}
		m_selProp.clear();
		m_propDirty = false;
		m_session->markChanged();
	});
	PageUtil::setDetail(m_propDetail, w);
}

// ---------------------------------------------------------------- templates

void PropertiesPage::fillTemplates()
{
	m_tplTable->blockSignals(true);
	m_tplTable->setRowCount(0);
	if (!m_session->isOpen())
	{
		m_tplTable->blockSignals(false);
		m_tplCount->clear();
		return;
	}
	const ProjectDocument& doc = m_session->document();
	int selectRow = -1;
	for (const Template& t : doc.templates)
	{
		const int row = m_tplTable->rowCount();
		m_tplTable->insertRow(row);
		const QStringList cells = {t.name, t.kind, QString::number(t.seats), t.validDays == 0 ? QString("no end") : QString::number(t.validDays)};
		for (int c = 0; c < cells.size(); ++c)
		{
			QTableWidgetItem* it = new QTableWidgetItem(cells.at(c));
			it->setData(kKeyRole, t.name);
			m_tplTable->setItem(row, c, it);
		}
		if (t.name == m_selTpl)
			selectRow = row;
	}
	if (selectRow < 0 && !m_addingTpl && m_tplTable->rowCount() > 0)
	{
		selectRow = 0;
		m_selTpl = m_tplTable->item(0, 0)->data(kKeyRole).toString();
	}
	if (selectRow >= 0 && !m_addingTpl)
		m_tplTable->selectRow(selectRow);
	m_tplCount->setText(QString("%1 templates").arg(doc.templates.size()));
	m_tplTable->blockSignals(false);
}

void PropertiesPage::showTemplate()
{
	m_tplDirty = false;
	if (!m_session->isOpen())
	{
		PageUtil::setDetail(m_tplDetail, new QWidget);
		return;
	}
	const ProjectDocument& doc = m_session->document();
	const Template* found = nullptr;
	if (!m_addingTpl)
		for (const Template& t : doc.templates)
			if (t.name == m_selTpl)
				found = &t;
	if (!found && !m_addingTpl)
	{
		QWidget* empty = new QWidget;
		QVBoxLayout* ev = new QVBoxLayout(empty);
		ev->setContentsMargins(16, 14, 16, 14);
		ev->addWidget(label("No template yet. A template is a starting point for new licenses: kind, seats, validity and values.", "muted"));
		ev->addStretch(1);
		PageUtil::setDetail(m_tplDetail, empty);
		return;
	}
	const Template before = found ? *found : Template();
	const bool adding = m_addingTpl;

	QWidget* w = new QWidget;
	QVBoxLayout* v = new QVBoxLayout(w);
	v->setContentsMargins(16, 14, 16, 14);
	v->setSpacing(8);
	v->addWidget(label(adding ? "New template" : before.name, "h1"));
	QLineEdit* name = new QLineEdit(before.name);
	QComboBox* kind = new QComboBox;
	// A new template offers the enabled modes only; an existing one also keeps its own kind.
	if (doc.offlineMode || (!adding && before.kind == "offline"))
		kind->addItem("offline");
	if (doc.onlineMode || (!adding && before.kind == "online"))
		kind->addItem("online");
	kind->setCurrentText(before.kind);
	QSpinBox* seats = new QSpinBox;
	seats->setRange(1, 100000);
	seats->setValue(before.seats);
	QSpinBox* days = new QSpinBox;
	days->setRange(0, 36500);
	days->setValue(before.validDays);
	ValuesEditor* values = new ValuesEditor;
	values->setup(doc, before.values, adding);
	auto touched = [this]() { m_tplDirty = true; };
	connect(name, &QLineEdit::textChanged, this, touched);
	connect(kind, QOverload<int>::of(&QComboBox::currentIndexChanged), this, touched);
	connect(seats, QOverload<int>::of(&QSpinBox::valueChanged), this, touched);
	connect(days, QOverload<int>::of(&QSpinBox::valueChanged), this, touched);
	connect(values, &ValuesEditor::edited, this, touched);
	QFormLayout* form = new QFormLayout;
	form->addRow("Name", name);
	form->addRow("Kind", kind);
	form->addRow("Seats", seats);
	form->addRow("Valid days", days);
	v->addLayout(form);
	v->addWidget(label("0 valid days means no end. A license made from a template copies the values; later changes of the template do not touch existing licenses.", "muted"));
	v->addWidget(label("VALUES", "h2"));
	v->addWidget(values);

	QPushButton* save = new QPushButton("Save template");
	save->setObjectName("primary");
	QPushButton* del = new QPushButton("Delete template");
	PageUtil::hideUnless(del, !adding);
	QPushButton* make = new QPushButton("Create license from this template...");
	PageUtil::hideUnless(make, !adding && doc.offlineMode && before.kind == "offline");
	QHBoxLayout* buttons = new QHBoxLayout;
	buttons->addWidget(save);
	buttons->addWidget(del);
	buttons->addWidget(make);
	buttons->addStretch(1);
	v->addLayout(buttons);
	v->addStretch(1);

	connect(save, &QPushButton::clicked, this, [=]() {
		Template t = before;
		t.name = name->text().trimmed();
		t.kind = kind->currentText();
		t.seats = seats->value();
		t.validDays = days->value();
		t.values = values->values();
		QString error;
		const bool ok = adding ? addTemplate(m_session->document(), t, &error) : changeTemplate(m_session->document(), before.name, t, &error);
		if (!ok)
		{
			QMessageBox::warning(this, "Template not saved", error);
			return;
		}
		m_addingTpl = false;
		m_selTpl = t.name;
		m_tplDirty = false;
		m_session->markChanged();
	});
	connect(del, &QPushButton::clicked, this, [=]() {
		if (QMessageBox::question(this, "Delete template", "Delete template " + before.name + "? Existing licenses keep their values.",
								  QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
			return;
		QString error;
		if (!deleteTemplate(m_session->document(), before.name, &error))
		{
			QMessageBox::warning(this, "Template not deleted", error);
			return;
		}
		m_selTpl.clear();
		m_tplDirty = false;
		m_session->markChanged();
	});
	connect(make, &QPushButton::clicked, this, [this, before]() { emit newLicenseRequested(before.name); });
	PageUtil::setDetail(m_tplDetail, w);
}

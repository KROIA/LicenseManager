#include "CustomersPage.h"

#include "PageUtil.h"
#include "ProjectOps.h"
#include "Session.h"

#include <QFormLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSplitter>
#include <QVBoxLayout>

using namespace LicenseTool;
using PageUtil::label;

static const int kIdRole = Qt::UserRole;

CustomersPage::CustomersPage(Session* session, QWidget* parent)
	: QFrame(parent), m_session(session)
{
	setObjectName("page");
	m_filter = new QLineEdit;
	m_filter->setPlaceholderText("Filter name, company, e-mail, order");
	m_filter->setAccessibleName("Filter customers");
	QPushButton* add = new QPushButton("New customer...");
	add->setObjectName("primary");
	m_table = PageUtil::makeTable({"Name", "Company", "Licenses"}, 1);
	m_table->setAccessibleName("Customer list");
	m_count = label(QString(), "muted", false);
	m_detail = PageUtil::makeDetailArea();

	QHBoxLayout* bar = new QHBoxLayout;
	bar->addWidget(m_filter, 1);
	bar->addWidget(add);
	QWidget* left = new QWidget;
	QVBoxLayout* ll = new QVBoxLayout(left);
	ll->setContentsMargins(12, 12, 6, 8);
	ll->addLayout(bar);
	ll->addWidget(m_table, 1);
	ll->addWidget(m_count);

	QSplitter* split = new QSplitter;
	split->addWidget(left);
	split->addWidget(m_detail);
	split->setStretchFactor(0, 1);
	split->setStretchFactor(1, 1);
	split->setChildrenCollapsible(false);
	split->setSizes({440, 640});
	QVBoxLayout* top = new QVBoxLayout(this);
	top->setContentsMargins(0, 0, 0, 0);
	top->addWidget(split);

	connect(add, &QPushButton::clicked, this, &CustomersPage::startNew);
	connect(m_filter, &QLineEdit::textChanged, this, [this]() {
		const QString before = m_selected;
		fillList();
		if (m_selected != before && !m_formDirty)   // a dirty form stays pinned to its customer
			showDetail();
	});
	connect(m_table, &QTableWidget::itemSelectionChanged, this, [this]() {
		const auto items = m_table->selectedItems();
		if (items.isEmpty())
			return;
		const QString id = items.first()->data(kIdRole).toString();
		if (id == m_selected && !m_adding)
			return;
		if (!confirmDiscard())
		{
			// Put the selection back on the customer the form belongs to.
			m_table->blockSignals(true);
			m_table->clearSelection();
			for (int r = 0; r < m_table->rowCount() && !m_adding; ++r)
				if (m_table->item(r, 0)->data(kIdRole).toString() == m_selected)
					m_table->selectRow(r);
			m_table->blockSignals(false);
			return;
		}
		m_selected = id;
		m_adding = false;
		showDetail();
	});
	auto reset = [this]() {
		// A new project: nothing of the previous one (filter, selection, form) carries over.
		m_filter->blockSignals(true);
		m_filter->clear();
		m_filter->blockSignals(false);
		m_selected.clear();
		m_adding = false;
		m_formDirty = false;
		refresh();
	};
	connect(session, &Session::opened, this, reset);
	connect(session, &Session::closed, this, reset);
	connect(session, &Session::changed, this, &CustomersPage::refresh);
	refresh();
}

void CustomersPage::focusFilter() { m_filter->setFocus(); }

bool CustomersPage::confirmDiscard()
{
	if (!m_formDirty)
		return true;
	if (QMessageBox::question(this, "Unsaved customer form", "The customer form has edits that were not saved. Discard them?",
							  QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Discard)
		return false;
	m_formDirty = false;
	return true;
}

void CustomersPage::selectCustomer(const QString& id)
{
	if (!confirmDiscard())
		return;
	m_filter->blockSignals(true);
	m_filter->clear();
	m_filter->blockSignals(false);
	m_selected = id;
	m_adding = false;
	m_formDirty = false;
	refresh();
}

void CustomersPage::startNew()
{
	if (!confirmDiscard())
		return;
	m_adding = true;
	m_formDirty = false;
	m_table->clearSelection();
	showDetail();
}

void CustomersPage::refresh()
{
	fillList();
	if (!m_formDirty)   // e.g. Ctrl+S must not throw away what is typed in the form
		showDetail();
}

void CustomersPage::fillList()
{
	m_table->blockSignals(true);
	m_table->setRowCount(0);
	if (!m_session->isOpen())
	{
		m_table->blockSignals(false);
		m_count->clear();
		return;
	}
	const ProjectDocument& doc = m_session->document();
	const QString q = m_filter->text().trimmed();
	int shown = 0, selectRow = -1;
	for (const Customer& c : doc.customers)
	{
		if (!q.isEmpty() && !(c.name + "\n" + c.company + "\n" + c.email + "\n" + c.orderRef + "\n" + c.notes).contains(q, Qt::CaseInsensitive))
			continue;
		int licenses = 0;
		for (const LicenseRecord& l : doc.licenses)
			if (l.customerId == c.id)
				++licenses;
		const int row = m_table->rowCount();
		m_table->insertRow(row);
		QTableWidgetItem* n = new QTableWidgetItem(c.name);
		n->setData(kIdRole, c.id);
		m_table->setItem(row, 0, n);
		m_table->setItem(row, 1, new QTableWidgetItem(c.company));
		QTableWidgetItem* num = new QTableWidgetItem(QString::number(licenses));
		num->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
		m_table->setItem(row, 2, num);
		for (int col = 1; col < 3; ++col)
			m_table->item(row, col)->setData(kIdRole, c.id);
		if (c.id == m_selected)
			selectRow = row;
		++shown;
	}
	if (selectRow < 0 && !m_adding && !m_formDirty)
	{
		if (m_table->rowCount() > 0)
		{
			selectRow = 0;
			m_selected = m_table->item(0, 0)->data(kIdRole).toString();
		}
		else
			m_selected.clear();
	}
	if (selectRow >= 0 && !m_adding)
		m_table->selectRow(selectRow);
	m_count->setText(QString("%1 of %2 customers").arg(shown).arg(doc.customers.size()));
	m_table->blockSignals(false);
}

void CustomersPage::showDetail()
{
	m_formDirty = false;
	if (!m_session->isOpen())
	{
		PageUtil::setDetail(m_detail, new QWidget);
		return;
	}
	const ProjectDocument& doc = m_session->document();
	const Customer* current = nullptr;
	if (!m_adding)
		for (const Customer& c : doc.customers)
			if (c.id == m_selected)
				current = &c;
	if (!current && !m_adding)
	{
		PageUtil::setDetail(m_detail, new QWidget);
		return;
	}
	const Customer c = current ? *current : Customer();

	QWidget* w = new QWidget;
	QVBoxLayout* v = new QVBoxLayout(w);
	v->setContentsMargins(16, 14, 16, 14);
	v->setSpacing(8);
	v->addWidget(label(m_adding ? "New customer" : (c.company.isEmpty() ? c.name : c.company), "h1"));

	QLineEdit* name = new QLineEdit(c.name);
	QLineEdit* company = new QLineEdit(c.company);
	QLineEdit* email = new QLineEdit(c.email);
	QLineEdit* order = new QLineEdit(c.orderRef);
	QPlainTextEdit* notes = new QPlainTextEdit(c.notes);
	notes->setFixedHeight(70);
	auto touched = [this]() { m_formDirty = true; };
	for (QLineEdit* e : {name, company, email, order})
		connect(e, &QLineEdit::textChanged, this, touched);
	connect(notes, &QPlainTextEdit::textChanged, this, touched);
	QFormLayout* form = new QFormLayout;
	form->addRow("Name", name);
	form->addRow("Company", company);
	form->addRow("E-mail", email);
	form->addRow("Order reference", order);
	form->addRow("Notes", notes);
	v->addLayout(form);
	v->addWidget(label("A customer needs a name or a company. Customer data stays in the encrypted project file.", "muted"));

	QList<const LicenseRecord*> own;
	for (const LicenseRecord& l : doc.licenses)
		if (!current ? false : l.customerId == c.id)
			own.append(&l);

	QPushButton* save = new QPushButton(m_adding ? "Add customer" : "Save changes");
	save->setObjectName("primary");
	QHBoxLayout* buttons = new QHBoxLayout;
	buttons->addWidget(save);
	QPushButton* del = nullptr;
	if (!m_adding)
	{
		del = new QPushButton("Delete customer");
		del->setEnabled(own.isEmpty());
		buttons->addWidget(del);
	}
	buttons->addStretch(1);
	v->addLayout(buttons);
	if (!m_adding && !own.isEmpty())
		v->addWidget(label("A customer with licenses cannot be deleted.", "muted"));

	const QString formId = c.id;       // the customer this form was built for
	const bool adding = m_adding;
	const QString displayName = c.name.isEmpty() ? c.company : c.name;
	auto collect = [=]() {
		Customer out = c;
		out.name = name->text().trimmed();
		out.company = company->text().trimmed();
		out.email = email->text().trimmed();
		out.orderRef = order->text().trimmed();
		out.notes = notes->toPlainText();
		return out;
	};
	connect(save, &QPushButton::clicked, this, [=]() {
		QString error;
		if (adding)
		{
			const QString id = addCustomer(m_session->document(), collect(), &error);
			if (id.isEmpty())
			{
				QMessageBox::warning(this, "Customer not added", error);
				return;
			}
			m_selected = id;
			m_adding = false;
		}
		else if (!changeCustomer(m_session->document(), formId, collect(), &error))
		{
			QMessageBox::warning(this, "Customer not saved", error);
			return;
		}
		m_formDirty = false;
		m_session->markChanged();
	});
	if (del)
		connect(del, &QPushButton::clicked, this, [=]() {
			if (QMessageBox::question(this, "Delete customer", "Delete customer " + displayName + "?", QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
				return;
			QString error;
			if (!deleteCustomer(m_session->document(), formId, &error))
			{
				QMessageBox::warning(this, "Customer not deleted", error);
				return;
			}
			if (m_selected == formId)
				m_selected.clear();
			m_formDirty = false;
			m_session->markChanged();
		});

	if (!m_adding)
	{
		v->addWidget(label(QString("LICENSES OF THIS CUSTOMER (%1)").arg(own.size()), "h2"));
		if (own.isEmpty())
			v->addWidget(label("No license yet.", "muted"));
		else
		{
			QTableWidget* t = PageUtil::makeTable({"Kind", "Template", "Valid until", "State"}, 1);
			t->setAccessibleName("Licenses of this customer");
			t->setRowCount(own.size());
			t->setMinimumHeight(40 + 26 * qMin(own.size(), 6));
			t->setMaximumHeight(40 + 26 * qMin(own.size(), 6));
			for (int i = 0; i < own.size(); ++i)
			{
				const LicenseRecord& l = *own.at(i);
				const QString until = l.validUntil.isEmpty() ? "no end" : PageUtil::dateOnly(l.validUntil);
				const QStringList cells = {l.kind, l.templateName, until, stateText(licenseState(l))};
				for (int col = 0; col < 4; ++col)
				{
					QTableWidgetItem* it = new QTableWidgetItem(cells.at(col));
					it->setData(kIdRole, l.hash);
					t->setItem(i, col, it);
				}
			}
			connect(t, &QTableWidget::itemActivated, this, [this](QTableWidgetItem* it) { emit openLicenseRequested(it->data(kIdRole).toString()); });
			v->addWidget(t);
			v->addWidget(label("Press Enter on a row to open the license.", "muted"));
		}
		if (doc.offlineMode)
		{
			QPushButton* nl = new QPushButton("New license for this customer...");
			connect(nl, &QPushButton::clicked, this, [this, formId]() { emit newLicenseRequested(formId); });
			QHBoxLayout* r = new QHBoxLayout;
			r->addWidget(nl);
			r->addStretch(1);
			v->addLayout(r);
		}
	}
	v->addStretch(1);
	PageUtil::setDetail(m_detail, w);
}

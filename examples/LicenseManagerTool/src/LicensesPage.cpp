#include "LicensesPage.h"

#include "AppSettingsImpl.h"
#include "LicenseDialogs.h"
#include "PageUtil.h"
#include "ProjectOps.h"
#include "Session.h"

#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSplitter>
#include <QStandardPaths>
#include <QVBoxLayout>

using namespace LicenseTool;
using LicenseManager::License;
using PageUtil::label;

static const int kHashRole = Qt::UserRole;

static QString customerLabel(const ProjectDocument& doc, const QString& id)
{
	for (const Customer& c : doc.customers)
		if (c.id == id)
			return c.name.isEmpty() ? c.company : c.name;
	return "(unassigned)";
}

static const Customer* findCustomer(const ProjectDocument& doc, const QString& id)
{
	for (const Customer& c : doc.customers)
		if (c.id == id)
			return &c;
	return nullptr;
}

LicensesPage::LicensesPage(Session* session, QWidget* parent)
	: QFrame(parent), m_session(session)
{
	setObjectName("page");
	m_filter = new QLineEdit;
	m_filter->setPlaceholderText("Filter customer, template, hash");
	m_filter->setAccessibleName("Filter licenses");
	m_new = new QPushButton("New offline license...");
	m_new->setObjectName("primary");
	m_check = new QPushButton("Check a license file...");
	m_kind = new QComboBox;
	m_kind->addItem("All kinds", QString());
	m_kind->addItem("Offline", "offline");
	m_kind->addItem("Online", "online");
	m_kind->setAccessibleName("Kind");
	m_state = new QComboBox;
	m_state->addItem("All states", -1);
	const struct { LicenseState s; const char* t; } states[] = {
		{LicenseState::active, "Active"}, {LicenseState::expiring, "Expiring"}, {LicenseState::notYetValid, "Not yet valid"},
		{LicenseState::expired, "Expired"}, {LicenseState::blocked, "Blocked"}, {LicenseState::seatsFull, "Seats full"}};
	for (const auto& s : states)
		m_state->addItem(s.t, static_cast<int>(s.s));
	m_state->setAccessibleName("State");
	m_table = PageUtil::makeTable({"Customer", "Kind", "Template", "Seats", "Valid until", "State"}, 0);
	m_table->setAccessibleName("License list");
	m_count = label(QString(), "muted", false);
	m_detail = PageUtil::makeDetailArea();

	QHBoxLayout* bar1 = new QHBoxLayout;
	bar1->addWidget(m_filter, 1);
	bar1->addWidget(m_new);
	QHBoxLayout* bar2 = new QHBoxLayout;
	bar2->addWidget(m_kind);
	bar2->addWidget(m_state);
	bar2->addStretch(1);
	bar2->addWidget(m_check);
	QWidget* left = new QWidget;
	QVBoxLayout* ll = new QVBoxLayout(left);
	ll->setContentsMargins(12, 12, 6, 8);
	ll->addLayout(bar1);
	ll->addLayout(bar2);
	ll->addWidget(m_table, 1);
	ll->addWidget(m_count);

	QSplitter* split = new QSplitter;
	split->addWidget(left);
	split->addWidget(m_detail);
	split->setStretchFactor(0, 1);
	split->setStretchFactor(1, 1);
	split->setChildrenCollapsible(false);
	split->setSizes({580, 510});
	QVBoxLayout* top = new QVBoxLayout(this);
	top->setContentsMargins(0, 0, 0, 0);
	top->addWidget(split);

	connect(m_new, &QPushButton::clicked, this, [this]() { newLicense(QString(), QString()); });
	connect(m_check, &QPushButton::clicked, this, &LicensesPage::checkFile);
	auto filterChanged = [this]() {
		const QString before = m_selected;
		fillList();
		if (m_selected != before)   // also when nothing matches: the detail pane empties
		{
			m_reveal = false;
			showDetail();
		}
	};
	connect(m_filter, &QLineEdit::textChanged, this, filterChanged);
	connect(m_kind, QOverload<int>::of(&QComboBox::currentIndexChanged), this, filterChanged);
	connect(m_state, QOverload<int>::of(&QComboBox::currentIndexChanged), this, filterChanged);
	connect(m_table, &QTableWidget::itemSelectionChanged, this, [this]() {
		const auto items = m_table->selectedItems();
		if (items.isEmpty())
			return;
		m_selected = items.first()->data(kHashRole).toString();
		m_reveal = false;
		showDetail();
	});
	auto reset = [this]() {
		// A new project: nothing of the previous one (filters, selection, revealed key) carries over.
		for (QObject* o : {static_cast<QObject*>(m_filter), static_cast<QObject*>(m_kind), static_cast<QObject*>(m_state)})
			o->blockSignals(true);
		m_filter->clear();
		m_kind->setCurrentIndex(0);
		m_state->setCurrentIndex(0);
		for (QObject* o : {static_cast<QObject*>(m_filter), static_cast<QObject*>(m_kind), static_cast<QObject*>(m_state)})
			o->blockSignals(false);
		m_selected.clear();
		m_reveal = false;
		refresh();
	};
	connect(session, &Session::opened, this, reset);
	connect(session, &Session::closed, this, reset);
	connect(session, &Session::changed, this, &LicensesPage::refresh);
	refresh();
}

void LicensesPage::focusFilter() { m_filter->setFocus(); }

void LicensesPage::selectLicense(const QString& hash)
{
	m_filter->clear();
	m_kind->setCurrentIndex(0);
	m_state->setCurrentIndex(0);
	m_selected = hash;
	m_reveal = false;
	refresh();
}

void LicensesPage::refresh()
{
	const bool offline = m_session->isOpen() && m_session->document().offlineMode;
	m_new->setVisible(offline);   // offline license controls only when the offline mode is on
	m_check->setVisible(offline);
	fillList();
	showDetail();
}

void LicensesPage::fillList()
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
	const QString kind = m_kind->currentData().toString();
	const int state = m_state->currentData().toInt();
	int shown = 0, selectRow = -1;
	for (const LicenseRecord& l : doc.licenses)
	{
		const StateInfo info = licenseState(l);
		const QString who = customerLabel(doc, l.customerId);
		if (!kind.isEmpty() && l.kind != kind)
			continue;
		if (state >= 0 && static_cast<int>(info.state) != state)
			continue;
		if (!q.isEmpty() && !(who + "\n" + l.templateName + "\n" + l.hash).contains(q, Qt::CaseInsensitive))
			continue;
		const int row = m_table->rowCount();
		m_table->insertRow(row);
		const QStringList cells = {who, l.kind, l.templateName, l.kind == "online" ? QString::number(l.seats) : QString("-"),
								   l.validUntil.isEmpty() ? "no end" : PageUtil::dateOnly(l.validUntil), stateText(info)};
		for (int col = 0; col < cells.size(); ++col)
		{
			QTableWidgetItem* it = new QTableWidgetItem(cells.at(col));
			it->setData(kHashRole, l.hash);
			if (col == 3)
				it->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
			m_table->setItem(row, col, it);
		}
		if (l.hash == m_selected)
			selectRow = row;
		++shown;
	}
	if (selectRow < 0 && m_table->rowCount() > 0)
	{
		selectRow = 0;
		m_selected = m_table->item(0, 0)->data(kHashRole).toString();
	}
	if (selectRow >= 0)
		m_table->selectRow(selectRow);
	else
		m_selected.clear();
	m_count->setText(QString("%1 of %2 licenses").arg(shown).arg(doc.licenses.size()));
	m_table->blockSignals(false);
}

void LicensesPage::showDetail()
{
	if (!m_session->isOpen())
	{
		PageUtil::setDetail(m_detail, new QWidget);
		return;
	}
	const ProjectDocument& doc = m_session->document();
	const LicenseRecord* rec = nullptr;
	for (const LicenseRecord& l : doc.licenses)
		if (l.hash == m_selected)
			rec = &l;
	if (!rec)
	{
		QWidget* empty = new QWidget;
		QVBoxLayout* ev = new QVBoxLayout(empty);
		ev->setContentsMargins(16, 14, 16, 14);
		ev->addWidget(label(doc.licenses.isEmpty() ? "No licenses yet." : "No license selected.", "muted"));
		ev->addStretch(1);
		PageUtil::setDetail(m_detail, empty);
		return;
	}
	const LicenseRecord l = *rec;
	const StateInfo info = licenseState(l);
	const Customer* customer = findCustomer(doc, l.customerId);
	const bool offline = l.kind == "offline";
	const QString productKey = l.licenseId.isEmpty() ? QString() : QString::fromStdString(License::formatProductKey(l.licenseId.toStdString()));
	const QString hash = l.hash;

	QWidget* w = new QWidget;
	QVBoxLayout* v = new QVBoxLayout(w);
	v->setContentsMargins(16, 14, 16, 14);
	v->setSpacing(8);
	v->addWidget(label(customerLabel(doc, l.customerId), "h1"));
	v->addWidget(label(QString(offline ? "Offline" : "Online") + "  |  " + stateText(info) +
					   (customer ? "  |  " + customer->name + (customer->email.isEmpty() ? QString() : ", " + customer->email) : "  |  No customer assigned")));
	if (l.legacy)
		v->addWidget(label("Legacy record imported from the old generator: it has no product key and cannot be re-issued. The stored file stays as it is.", "warn"));
	if (!offline)
		v->addWidget(label("Online licenses are managed in a later stage. This record is shown read-only.", "muted"));

	v->addWidget(label("LICENSE", "h2"));
	QFormLayout* form = new QFormLayout;
	QLabel* keyText = label(productKey.isEmpty() ? "(none)" : (m_reveal ? productKey : QString(productKey).replace(QRegularExpression("[A-Z0-9]"), "*")), "mono", false);
	keyText->setTextInteractionFlags(Qt::NoTextInteraction);
	QPushButton* reveal = new QPushButton(m_reveal ? "Hide" : "Show");
	reveal->setEnabled(!productKey.isEmpty());
	reveal->setAccessibleName("Show or hide the product key");
	QPushButton* copyKey = new QPushButton("Copy product key");
	copyKey->setEnabled(!productKey.isEmpty());
	QHBoxLayout* keyRow = new QHBoxLayout;
	keyRow->addWidget(keyText);
	keyRow->addWidget(reveal);
	keyRow->addStretch(1);
	form->addRow("Product key", keyRow);
	form->addRow("Hash", label(l.hash.left(16) + "...", "mono", false));
	form->addRow("Template", label(l.templateName.isEmpty() ? "(none)" : l.templateName));
	form->addRow("Valid", label((l.validFrom.isEmpty() ? "from the start" : "from " + PageUtil::dateOnly(l.validFrom)) + " to " +
								(l.validUntil.isEmpty() ? "no end" : PageUtil::dateOnly(l.validUntil))));
	if (offline)
		form->addRow("Hardware binding", label(l.hardwareId.isEmpty()
												   ? "Not bound: works on any PC."
												   : "Bound to " + l.hardwareId.left(12) + "..., " + (l.wrappedKey ? "application key wrapped for that PC." : "no wrapped key.")));
	else
		form->addRow("Seats", label(QString::number(l.seats)));
	v->addLayout(form);

	v->addWidget(label("PROPERTY VALUES", "h2"));
	QTableWidget* props = PageUtil::makeTable({"Key", "Label", "Value"}, 1);
	props->setSelectionMode(QAbstractItemView::NoSelection);
	props->setAccessibleName("Property values");
	for (const Property& p : doc.properties)
	{
		if (p.retired)
			continue;
		const int row = props->rowCount();
		props->insertRow(row);
		const bool set = l.values.contains(p.key);
		props->setItem(row, 0, new QTableWidgetItem(p.key));
		props->setItem(row, 1, new QTableWidgetItem(p.label));
		props->setItem(row, 2, new QTableWidgetItem(PageUtil::displayValue(p, set ? l.values.value(p.key) : p.defaultValue) + (set ? QString() : "  (default)")));
	}
	const int propRows = qMax(1, props->rowCount());
	props->setFixedHeight(36 + 30 * qMin(propRows, 8));
	v->addWidget(props);

	v->addWidget(label("ACTIONS", "h2"));
	QLabel* note = label(QString(), "muted");
	QHBoxLayout* actions = new QHBoxLayout;
	QPushButton* reissueBtn = new QPushButton("Re-issue file...");
	QPushButton* saveBtn = new QPushButton("Save license file...");
	QPushButton* deliveryBtn = new QPushButton("Copy delivery text");
	QPushButton* customerBtn = new QPushButton("Open customer");
	QPushButton* assignBtn = new QPushButton("Assign to customer...");
	QPushButton* deleteBtn = new QPushButton("Delete license...");
	deleteBtn->setVisible(offline && !l.onServer);   // online records are removed with the server workflow (later stage)
	reissueBtn->setVisible(offline && doc.offlineMode);
	reissueBtn->setEnabled(!l.legacy && !l.licenseId.isEmpty());
	saveBtn->setVisible(offline);
	saveBtn->setEnabled(!l.file.isEmpty());
	deliveryBtn->setEnabled(!productKey.isEmpty());
	customerBtn->setVisible(customer != nullptr);
	QHBoxLayout* actions2 = new QHBoxLayout;
	for (QPushButton* b : {copyKey, deliveryBtn, customerBtn})
		actions->addWidget(b);
	QHBoxLayout* actions3 = new QHBoxLayout;
	for (QPushButton* b : {reissueBtn, saveBtn})
		actions2->addWidget(b);
	for (QPushButton* b : {assignBtn, deleteBtn})
		actions3->addWidget(b);
	actions3->addStretch(1);
	actions->addStretch(1);
	actions2->addStretch(1);
	v->addLayout(actions);
	v->addLayout(actions2);
	v->addLayout(actions3);
	v->addWidget(note);
	v->addWidget(label("Only the product key and the delivery text are copied to the clipboard. The tool sends nothing itself.", "muted"));

	v->addWidget(label("HISTORY", "h2"));
	QTableWidget* hist = PageUtil::makeTable({"When", "Action", "Detail"}, 2);
	hist->setSelectionMode(QAbstractItemView::NoSelection);
	hist->setAccessibleName("History");
	for (int i = l.history.size() - 1; i >= 0; --i)
	{
		const int row = hist->rowCount();
		hist->insertRow(row);
		hist->setItem(row, 0, new QTableWidgetItem(QString(l.history.at(i).at).replace('T', ' ')));
		hist->setItem(row, 1, new QTableWidgetItem(l.history.at(i).action));
		hist->setItem(row, 2, new QTableWidgetItem(l.history.at(i).detail));
	}
	hist->setFixedHeight(36 + 30 * qMin(qMax(1, hist->rowCount()), 6));
	v->addWidget(hist);
	v->addStretch(1);

	connect(reveal, &QPushButton::clicked, this, [this]() { m_reveal = !m_reveal; showDetail(); });
	connect(copyKey, &QPushButton::clicked, this, [=]() {
		QGuiApplication::clipboard()->setText(productKey);
		note->setText("Product key copied to the clipboard.");
	});
	connect(deliveryBtn, &QPushButton::clicked, this, [=]() {
		const LicenseRecord* r = nullptr;
		for (const LicenseRecord& x : m_session->document().licenses)
			if (x.hash == hash)
				r = &x;
		if (!r)
			return;
		QGuiApplication::clipboard()->setText(deliveryText(m_session->document(), *r));
		note->setText("Delivery text copied to the clipboard.");
	});
	connect(saveBtn, &QPushButton::clicked, this, [this, hash]() { saveFile(hash); });
	connect(reissueBtn, &QPushButton::clicked, this, [this, hash]() { reissue(hash); });
	connect(assignBtn, &QPushButton::clicked, this, [this, hash]() { assign(hash); });
	connect(deleteBtn, &QPushButton::clicked, this, [this, hash]() { deleteRecord(hash); });
	connect(customerBtn, &QPushButton::clicked, this, [this, l]() { emit openCustomerRequested(l.customerId); });
	PageUtil::setDetail(m_detail, w);
}

void LicensesPage::newLicense(const QString& customerId, const QString& templateName)
{
	if (!m_session->isOpen() || !m_session->document().offlineMode)
		return;
	NewLicenseDialog dlg(m_session->document(), customerId, templateName, this);
	while (dlg.exec() == QDialog::Accepted)
	{
		const IssueResult r = issueOfflineLicense(m_session->document(), dlg.issue());
		if (r.ok)
		{
			selectLicense(r.hash);
			m_session->markChanged();
			return;
		}
		QMessageBox::warning(this, "License not created", r.error);
	}
}

QString LicensesPage::startFolder() const
{
	return m_prefs && !m_prefs->lastFolder.isEmpty() ? m_prefs->lastFolder : QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
}

void LicensesPage::rememberFolder(const QString& path)
{
	if (!m_prefs)
		return;
	m_prefs->lastFolder = QFileInfo(path).absolutePath();
	m_prefs->save();
}

void LicensesPage::assign(const QString& hash)
{
	const ProjectDocument& doc = m_session->document();
	QString current;
	for (const LicenseRecord& l : doc.licenses)
		if (l.hash == hash)
			current = l.customerId;
	// The combo carries the customer id as item data, so equal display names cannot be confused.
	QDialog dlg(this);
	dlg.setWindowTitle("Assign to customer");
	dlg.setMinimumWidth(420);
	QComboBox* combo = new QComboBox;
	combo->addItem("(unassigned)", QString());
	for (const Customer& c : doc.customers)
		combo->addItem(c.name.isEmpty() ? c.company : (c.company.isEmpty() ? c.name : c.name + ", " + c.company), c.id);
	combo->setCurrentIndex(qMax(0, combo->findData(current)));
	QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	buttons->button(QDialogButtonBox::Ok)->setText("Assign");
	buttons->button(QDialogButtonBox::Ok)->setObjectName("primary");
	QVBoxLayout* v = new QVBoxLayout(&dlg);
	v->setContentsMargins(18, 16, 18, 14);
	v->addWidget(label("Assign to customer", "h1"));
	v->addWidget(label("Customer", "h2"));
	v->addWidget(combo);
	v->addWidget(buttons);
	connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
	if (dlg.exec() != QDialog::Accepted)
		return;
	QString error;
	if (!assignLicense(m_session->document(), hash, combo->currentData().toString(), &error))
	{
		QMessageBox::warning(this, "Not assigned", error);
		return;
	}
	m_session->markChanged();
}

void LicensesPage::deleteRecord(const QString& hash)
{
	const QString word = hash.left(8);
	bool ok = false;
	const QString typed = QInputDialog::getText(this, "Delete license",
		"This removes the license record from the project. Files already sent to the customer keep working; an offline license cannot be revoked.\n\n"
		"Type the first 8 characters of its hash to confirm: " + word, QLineEdit::Normal, QString(), &ok);
	if (!ok)
		return;
	if (typed.trimmed().toLower() != word)
	{
		QMessageBox::information(this, "Delete license", "The text does not match. Nothing was deleted.");
		return;
	}
	QString error;
	if (!deleteLicenseRecord(m_session->document(), hash, &error))
	{
		QMessageBox::warning(this, "Not deleted", error);
		return;
	}
	m_selected.clear();
	m_session->markChanged();
}

void LicensesPage::reissue(const QString& hash)
{
	const LicenseRecord* rec = nullptr;
	for (const LicenseRecord& l : m_session->document().licenses)
		if (l.hash == hash)
			rec = &l;
	if (!rec)
		return;
	ReissueDialog dlg(m_session->document(), *rec, this);
	while (dlg.exec() == QDialog::Accepted)
	{
		const IssueResult r = reissueOfflineLicense(m_session->document(), hash, dlg.changes());
		if (r.ok)
		{
			m_session->markChanged();
			QMessageBox::information(this, "License re-issued", "A new file was created. Save it with \"Save license file...\" and send it to the customer. "
									 "The old file remains valid until its own end date.");
			return;
		}
		QMessageBox::warning(this, "Re-issue failed", r.error);
	}
}

void LicensesPage::saveFile(const QString& hash)
{
	QString text;
	for (const LicenseRecord& l : m_session->document().licenses)
		if (l.hash == hash)
			text = l.file;
	if (text.isEmpty())
		return;
	const QString suggestion = startFolder() + "/license-" + hash.left(8) + ".lic";
	const QString dest = QFileDialog::getSaveFileName(this, "Save license file", suggestion, "License file (*.lic);;All files (*)");
	if (dest.isEmpty())
		return;
	rememberFolder(dest);
	QSaveFile out(dest);
	const QByteArray bytes = text.toUtf8();
	if (!out.open(QIODevice::WriteOnly) || out.write(bytes) != bytes.size() || !out.commit())
	{
		QMessageBox::warning(this, "Save failed", "The license file could not be written.");
		return;
	}
	QMessageBox::information(this, "License file saved", "Written to:\n" + dest);
}

void LicensesPage::checkFile()
{
	if (!m_session->isOpen())
		return;
	const QString path = QFileDialog::getOpenFileName(this, "Check a license file", startFolder(), "License file (*.lic);;All files (*)");
	if (path.isEmpty())
		return;
	rememberFolder(path);
	QFile f(path);
	if (!f.open(QIODevice::ReadOnly) || f.size() > 1024 * 1024)
	{
		QMessageBox::warning(this, "Check a license file", "The file cannot be read or is too large for a license.");
		return;
	}
	const FileCheck c = checkLicenseFile(m_session->document(), QString::fromUtf8(f.readAll()));
	QString text = c.text;
	if (c.loaded)
	{
		const bool ok = c.result == License::VerificationResult::valid;
		text = QString(ok ? "Valid: " : "Not valid: ") + c.text;
		if (!c.matchedHash.isEmpty())
		{
			for (const LicenseRecord& l : m_session->document().licenses)
				if (l.hash == c.matchedHash)
					text += "\n\nThis file belongs to a license of this project: " + customerLabel(m_session->document(), l.customerId) +
							(l.templateName.isEmpty() ? QString() : ", template " + l.templateName) + ".";
		}
		else
			text += "\n\nNo license of this project has this license id.";
	}
	QMessageBox::information(this, "Check a license file", text);
}

#include "LicensesPage.h"

#include "AppSettingsImpl.h"
#include "FileCheckReport.h"
#include "LicenseDialogs.h"
#include "OnlineAdmin.h"
#include "OverviewOps.h"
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
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStyledItemDelegate>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSplitter>
#include <QStandardPaths>
#include <QVBoxLayout>

using namespace LicenseTool;
using LicenseManager::License;
using PageUtil::label;

static const int kHashRole = Qt::UserRole;
static const int kSortRole = Qt::UserRole + 1;    // sort key when the text does not sort right (seats, dates)
static const int kSeatsRole = Qt::UserRole + 2;   // QPoint(in use, seats) of a server reading: drawn as a bar

namespace
{
	struct SortItem : QTableWidgetItem
	{
		using QTableWidgetItem::QTableWidgetItem;
		bool operator<(const QTableWidgetItem& o) const override
		{
			const QVariant a = data(kSortRole), b = o.data(kSortRole);
			if (a.isValid() && b.isValid())
				return a.toString() < b.toString();
			return text().compare(o.text(), Qt::CaseInsensitive) < 0;
		}
	};

	// Seats in use as a bar: empty when all seats are free, full when none is; the "in use / seats" text on top.
	struct SeatsDelegate : QStyledItemDelegate
	{
		using QStyledItemDelegate::QStyledItemDelegate;
		QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override
		{
			const QSize s = QStyledItemDelegate::sizeHint(option, index);
			return index.data(kSeatsRole).isValid() ? QSize(qMax(s.width() + 24, 90), s.height()) : s;
		}
		void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override
		{
			const QVariant v = index.data(kSeatsRole);
			if (!v.isValid())
				return QStyledItemDelegate::paint(p, option, index);
			const QPoint s = v.toPoint();
			QStyleOptionViewItem opt(option);
			initStyleOption(&opt, index);
			opt.text.clear();
			opt.widget->style()->drawControl(QStyle::CE_ItemViewItem, &opt, p, opt.widget);   // background, selection
			const QRect bar = option.rect.adjusted(4, 4, -4, -4);
			// On a selected row the background already is the highlight colour: draw the bar in the selected text colour.
			const bool selected = option.state & QStyle::State_Selected;
			QColor accent = selected ? option.palette.highlightedText().color() : option.palette.highlight().color();
			p->save();
			p->setRenderHint(QPainter::Antialiasing);
			p->setPen(accent);
			p->setBrush(Qt::NoBrush);
			p->drawRoundedRect(QRectF(bar).adjusted(0.5, 0.5, -0.5, -0.5), 3, 3);
			if (s.y() > 0 && s.x() > 0)
			{
				accent.setAlpha(selected ? 80 : 110);
				QRectF fill(bar);
				fill.setWidth(bar.width() * qMin(1.0, double(s.x()) / s.y()));
				p->setPen(Qt::NoPen);
				p->setBrush(accent);
				p->drawRoundedRect(fill.adjusted(1, 1, -1, -1), 2, 2);
			}
			p->setPen(option.palette.color(option.state & QStyle::State_Selected ? QPalette::HighlightedText : QPalette::Text));
			p->drawText(bar, Qt::AlignCenter, index.data().toString());
			p->restore();
		}
	};
}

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
	m_new = new QPushButton("New license...");
	m_new->setObjectName("primary");
	m_refresh = new QPushButton("Refresh from server");
	m_refresh->setToolTip("Reads the licenses, machines and releases from the server");
	m_check = new QPushButton("Check a license file...");
	m_dev = new QPushButton("Developer license for this PC...");
	m_dev->setToolTip("An offline license bound to this machine, for the customer \"Developer\"");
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
	m_link = new QComboBox;
	m_link->addItem("All links", -1);
	m_link->addItem("Linked", static_cast<int>(LinkState::linked));
	m_link->addItem("Server only", static_cast<int>(LinkState::serverOnly));
	m_link->addItem("Local only", static_cast<int>(LinkState::localOnly));
	m_link->setAccessibleName("Link to the server");
	m_table = PageUtil::makeTable({"Customer", "Template", "Seats", "Valid until", "State", "Kind / link"}, 0);
	m_table->setAccessibleName("License list");
	// Customer and Template share the free width; neither shrinks to a stub.
	m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Interactive);
	m_table->horizontalHeader()->resizeSection(0, 112);
	m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
	m_table->horizontalHeader()->setMinimumSectionSize(70);
	m_table->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	m_table->setItemDelegateForColumn(2, new SeatsDelegate(m_table));
	// Click a header to sort (again: reverse). No indicator at first: the list keeps its own order.
	m_table->horizontalHeader()->setSectionsClickable(true);
	m_table->horizontalHeader()->setSortIndicatorShown(true);
	m_table->horizontalHeader()->setSortIndicator(-1, Qt::AscendingOrder);
	connect(m_table->horizontalHeader(), &QHeaderView::sortIndicatorChanged, this, [this]() { fillList(); });
	m_count = label(QString(), "muted", false);
	m_readAt = label(QString(), "muted", false);
	m_notice = label(QString(), "muted");
	m_logToggle = new QPushButton("Show script log");
	m_logToggle->setCheckable(true);
	m_log = new QPlainTextEdit;
	m_log->setReadOnly(true);
	m_log->setMaximumHeight(110);
	m_log->setAccessibleName("Script log");
	m_log->hide();
	m_detail = PageUtil::makeDetailArea();

	QHBoxLayout* bar1 = new QHBoxLayout;
	bar1->addWidget(m_filter, 1);
	bar1->addWidget(m_new);
	bar1->addWidget(m_refresh);
	QHBoxLayout* bar2 = new QHBoxLayout;
	bar2->addWidget(m_kind);
	bar2->addWidget(m_state);
	bar2->addWidget(m_link);
	bar2->addStretch(1);
	bar2->addWidget(m_dev);
	bar2->addWidget(m_check);
	QWidget* left = new QWidget;
	QVBoxLayout* ll = new QVBoxLayout(left);
	ll->setContentsMargins(12, 12, 6, 8);
	ll->addLayout(bar1);
	ll->addLayout(bar2);
	ll->addWidget(m_table, 1);
	ll->addWidget(m_count);
	ll->addWidget(m_readAt);
	ll->addWidget(m_notice);
	ll->addWidget(m_logToggle, 0, Qt::AlignLeft);
	ll->addWidget(m_log);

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

	// Stable names for the GUI tests.
	m_filter->setObjectName("licensesFilter");
	m_new->setProperty("testId", "licensesNew");   // its objectName is the style name "primary"
	m_table->setObjectName("licensesTable");
	m_check->setObjectName("licensesCheck");
	m_dev->setObjectName("licensesDev");
	m_kind->setObjectName("licensesKind");
	m_state->setObjectName("licensesState");
	m_count->setProperty("testId", "licensesCount");

	connect(m_new, &QPushButton::clicked, this, [this]() { newLicense(QString(), QString()); });
	connect(m_check, &QPushButton::clicked, this, &LicensesPage::checkFile);
	connect(m_dev, &QPushButton::clicked, this, &LicensesPage::developerLicense);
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
	connect(m_link, QOverload<int>::of(&QComboBox::currentIndexChanged), this, filterChanged);
	connect(m_refresh, &QPushButton::clicked, this, [this]() {
		if (m_online)
			m_online->refresh(this);
	});
	connect(m_logToggle, &QPushButton::toggled, this, [this](bool on) {
		m_log->setVisible(on);
		m_logToggle->setText(on ? "Hide script log" : "Show script log");
	});
	connect(m_table, &QTableWidget::itemSelectionChanged, this, [this]() {
		const auto items = m_table->selectedItems();
		if (items.isEmpty())
			return;
		m_selected = items.first()->data(kHashRole).toString();
		m_showMissing = false;
		m_reveal = false;
		showDetail();
	});
	auto reset = [this]() {
		// A new project: nothing of the previous one (filters, selection, revealed key) carries over.
		const QList<QObject*> controls = {m_filter, m_kind, m_state, m_link};
		for (QObject* o : controls)
			o->blockSignals(true);
		m_filter->clear();
		m_kind->setCurrentIndex(0);
		m_state->setCurrentIndex(0);
		m_link->setCurrentIndex(0);
		for (QObject* o : controls)
			o->blockSignals(false);
		m_selected.clear();
		m_reveal = false;
		m_autoTried = false;
		m_showMissing = false;
		showNotice(QString(), false);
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
	bool exists = false;
	for (const Row& r : rows())
		exists = exists || r.hash == hash;
	// A license that is gone (deleted, or never in this project) is never replaced silently by another row.
	m_showMissing = !exists;
	m_filter->clear();
	m_kind->setCurrentIndex(0);
	m_state->setCurrentIndex(0);
	m_link->setCurrentIndex(0);
	m_selected = exists ? hash : QString();
	m_reveal = false;
	refresh();
}

void LicensesPage::refresh()
{
	const bool open = m_session->isOpen();
	const bool offline = open && m_session->document().offlineMode;
	const bool online = onlineActive();
	m_new->setVisible(open && (offline || m_session->document().onlineMode));   // only the modes the project uses
	m_check->setVisible(offline);
	m_dev->setVisible(offline);
	for (QWidget* w : {static_cast<QWidget*>(m_refresh), static_cast<QWidget*>(m_link), static_cast<QWidget*>(m_readAt),
					   static_cast<QWidget*>(m_logToggle)})
		w->setVisible(online);
	m_log->setVisible(online && m_logToggle->isChecked());
	m_notice->setVisible(online && !m_notice->text().isEmpty());
	updateReadAt();
	fillList();
	showDetail();
	updateBusy();
}

void LicensesPage::setOnline(OnlineAdmin* online)
{
	m_online = online;
	connect(online, &OnlineAdmin::busyChanged, this, &LicensesPage::updateBusy);
	connect(online, &OnlineAdmin::snapshotChanged, this, &LicensesPage::refresh);
	connect(online, &OnlineAdmin::notice, this, &LicensesPage::showNotice);
	connect(online, &OnlineAdmin::logChanged, this, [this]() { m_log->setPlainText(m_online->lastLog()); });
	refresh();
}

void LicensesPage::showEvent(QShowEvent* event)
{
	QFrame::showEvent(event);
	// The first time the page opens for an online project the server is read (once: Refresh does it again).
	if (!m_autoTried && onlineActive() && !m_online->hasSnapshot() && !m_online->busy())
	{
		m_autoTried = true;
		m_online->refresh(this);
	}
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
	const int link = m_link->currentData().toInt();
	const QList<Row> all = rows();
	int shown = 0, selectRow = -1;
	for (const Row& r : all)
	{
		const LicenseRecord* l = r.rec >= 0 ? &doc.licenses.at(r.rec) : nullptr;
		const ServerLicense* sv = r.srv >= 0 ? &m_online->snapshot().licenses.at(r.srv) : nullptr;
		const StateInfo info = stateOf(r);
		const QString rowKind = l ? l->kind : QString("online");
		const QString who = l ? customerLabel(doc, l->customerId) : QString("(unassigned)");
		const QString tpl = l ? l->templateName : QString();
		if (!kind.isEmpty() && rowKind != kind)
			continue;
		if (state >= 0 && static_cast<int>(info.state) != state)
			continue;
		if (link >= 0 && r.link != link)
			continue;
		if (!q.isEmpty() && !(who + "\n" + tpl + "\n" + r.hash).contains(q, Qt::CaseInsensitive))
			continue;
		const QString until = sv ? sv->validUntil : (l ? l->validUntil : QString());
		QString seats = "-";
		double seatsKey = -1;
		if (sv)
		{
			seats = QString("%1 / %2").arg(sv->inUse).arg(sv->seats);
			seatsKey = sv->seats > 0 ? double(sv->inUse) / sv->seats : 0;
		}
		else if (l && rowKind == "online")
			seats = QString::number(l->seats);
		const QString linkText = r.link == static_cast<int>(LinkState::linked) ? "Linked"
							   : r.link == static_cast<int>(LinkState::serverOnly) ? "Server only"
							   : r.link == static_cast<int>(LinkState::localOnly) ? "Local only" : (rowKind == "offline" ? "Offline" : "Online");
		const int row = m_table->rowCount();
		m_table->insertRow(row);
		const QStringList cells = {who, tpl, seats, until.isEmpty() ? "no end" : PageUtil::dateOnly(until), stateText(info), linkText};
		for (int col = 0; col < cells.size(); ++col)
		{
			QTableWidgetItem* it = new SortItem(cells.at(col));
			it->setData(kHashRole, r.hash);
			if (col == 2)
			{
				it->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
				it->setData(kSortRole, QString::asprintf("%012.6f", seatsKey + 1));
				if (sv)
					it->setData(kSeatsRole, QPoint(sv->inUse, sv->seats));
			}
			if (col == 3)
				it->setData(kSortRole, until.isEmpty() ? QString("9999") : until);
			if (col == 4 && info.state == LicenseState::expired)
				it->setForeground(QColor(m_table->palette().base().color().lightness() < 128 ? "#ff7b72" : "#b3261e"));   // Theme "crit"
			m_table->setItem(row, col, it);
		}
		++shown;
	}
	const QHeaderView* header = m_table->horizontalHeader();
	if (header->sortIndicatorSection() >= 0 && header->sortIndicatorSection() < m_table->columnCount())
		m_table->sortItems(header->sortIndicatorSection(), header->sortIndicatorOrder());
	for (int row = 0; row < m_table->rowCount() && selectRow < 0; ++row)
		if (m_table->item(row, 0)->data(kHashRole).toString() == m_selected)
			selectRow = row;
	if (selectRow < 0 && m_table->rowCount() > 0 && !m_showMissing)
	{
		selectRow = 0;
		m_selected = m_table->item(0, 0)->data(kHashRole).toString();
	}
	if (selectRow >= 0)
		m_table->selectRow(selectRow);
	else
		m_selected.clear();
	m_count->setText(QString("%1 of %2 licenses").arg(shown).arg(all.size()));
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
	const QList<Row> all = rows();
	const Row* row = nullptr;
	for (const Row& r : all)
		if (r.hash == m_selected)
			row = &r;
	if (!row)
	{
		QWidget* empty = new QWidget;
		QVBoxLayout* ev = new QVBoxLayout(empty);
		ev->setContentsMargins(16, 14, 16, 14);
		if (m_showMissing)
			ev->addWidget(label("The license no longer exists.", "warn"));
		else
			ev->addWidget(label(all.isEmpty() ? "No licenses yet." : "No license selected.", "muted"));
		ev->addStretch(1);
		PageUtil::setDetail(m_detail, empty);
		return;
	}
	m_actions.clear();
	if (row->rec < 0 || doc.licenses.at(row->rec).kind == "online")
	{
		showOnlineDetail(*row);
		return;
	}
	const LicenseRecord* rec = &doc.licenses.at(row->rec);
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
	if (offline && !l.pcs.isEmpty())
	{
		form->addRow("Hardware binding", label(QString("Bound to %1 PCs.").arg(l.pcs.size())));
		QStringList lines;
		for (const SeatPc& p : l.pcs)
			lines << p.name + "  (" + p.hardwareId.left(12) + QChar(0x2026) + ")";
		QLabel* pcList = label(lines.join("\n"), "mono", false);
		pcList->setTextInteractionFlags(Qt::NoTextInteraction);
		pcList->setProperty("testId", "detailPcs");
		form->addRow("PCs", pcList);
	}
	else if (offline)
		form->addRow("Hardware binding", label(l.hardwareId.isEmpty()
												   ? "Not bound: works on any PC."
												   : "Bound to " + l.hardwareId.left(12) + "..., " + (l.wrappedKey ? "application key wrapped for that PC." : "no wrapped key.")));
	else
		form->addRow("Seats", label(QString::number(l.seats)));
	v->addLayout(form);

	v->addWidget(label("PROPERTY VALUES", "h2"));
	v->addWidget(PageUtil::valuesTable(doc, l.values));

	v->addWidget(label("ACTIONS", "h2"));
	QLabel* note = label(QString(), "muted");
	QHBoxLayout* actions = new QHBoxLayout;
	QPushButton* reissueBtn = new QPushButton("Re-issue file...");
	QPushButton* saveBtn = new QPushButton("Save license file...");
	QPushButton* deliveryBtn = new QPushButton("Copy delivery text");
	QPushButton* editDeliveryBtn = new QPushButton("Edit delivery text...");
	QPushButton* customerBtn = new QPushButton("Open customer");
	QPushButton* renamePcBtn = new QPushButton("Rename PC...");
	renamePcBtn->setToolTip("Renames a PC in this project only; no new file is created.");
	QPushButton* assignBtn = new QPushButton("Assign to customer...");
	QPushButton* deleteBtn = new QPushButton("Delete license...");
	PageUtil::hideUnless(deleteBtn, offline && !l.onServer);
	PageUtil::hideUnless(reissueBtn, offline && doc.offlineMode);
	reissueBtn->setEnabled(!l.legacy && !l.licenseId.isEmpty());
	PageUtil::hideUnless(saveBtn, offline);
	PageUtil::hideUnless(renamePcBtn, offline && !l.pcs.isEmpty());
	saveBtn->setEnabled(!l.file.isEmpty());
	deliveryBtn->setEnabled(!productKey.isEmpty());
	PageUtil::hideUnless(customerBtn, customer != nullptr);
	QHBoxLayout* actions2 = new QHBoxLayout;
	for (QPushButton* b : {copyKey, deliveryBtn, editDeliveryBtn, customerBtn})
		actions->addWidget(b);
	QHBoxLayout* actions3 = new QHBoxLayout;
	for (QPushButton* b : {reissueBtn, saveBtn, renamePcBtn})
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
	v->addWidget(PageUtil::historyTable(l));
	v->addStretch(1);

	reveal->setObjectName("detailReveal");
	copyKey->setObjectName("detailCopyKey");
	deliveryBtn->setObjectName("detailDelivery");
	editDeliveryBtn->setObjectName("detailEditDelivery");
	reissueBtn->setObjectName("detailReissue");
	saveBtn->setObjectName("detailSave");
	renamePcBtn->setObjectName("detailRenamePc");
	assignBtn->setObjectName("detailAssign");
	deleteBtn->setObjectName("detailDelete");
	keyText->setProperty("testId", "detailKey");
	note->setProperty("testId", "detailNote");
	connect(reveal, &QPushButton::clicked, this, [this]() { m_reveal = !m_reveal; showDetail(); });
	connect(renamePcBtn, &QPushButton::clicked, this, [this, hash]() { renamePcOf(hash); });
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
	connect(editDeliveryBtn, &QPushButton::clicked, this, [=]() {
		for (const LicenseRecord& x : m_session->document().licenses)
			if (x.hash == hash)
			{
				DeliveryTextDialog dlg(m_session->document(), x, this);
				if (dlg.exec() == QDialog::Accepted)
				{
					m_session->document().deliveryText = dlg.storedText();
					m_session->markChanged();
				}
				return;
			}
	});
	connect(saveBtn, &QPushButton::clicked, this, [this, hash]() { saveFile(hash); });
	connect(reissueBtn, &QPushButton::clicked, this, [this, hash]() { reissue(hash); });
	connect(assignBtn, &QPushButton::clicked, this, [this, hash]() { assign(hash); });
	connect(deleteBtn, &QPushButton::clicked, this, [this, hash]() { deleteRecord(hash); });
	connect(customerBtn, &QPushButton::clicked, this, [this, l]() { emit openCustomerRequested(l.customerId); });
	PageUtil::setDetail(m_detail, w);
}

void LicensesPage::extendLicense(const QString& hash)
{
	if (busyRefused())
		return;
	const LicenseRecord* rec = record(hash);
	selectLicense(hash);
	if (!rec && !serverRow(hash))
		return;   // the license is gone: selectLicense says so
	if (rec && rec->kind == "offline")
		reissue(hash, suggestedEnd(rec->validUntil));
	else
	{
		const ServerLicense* sv = serverRow(hash);
		changeValidity(hash, suggestedEnd(sv ? sv->validUntil : (rec ? rec->validUntil : QString())));
	}
}

void LicensesPage::showLink(int link)
{
	m_filter->clear();
	m_kind->setCurrentIndex(0);
	m_state->setCurrentIndex(0);
	m_link->setCurrentIndex(qMax(0, m_link->findData(link)));
	refresh();
}

void LicensesPage::developerLicense()
{
	if (!m_session->isOpen() || !m_session->document().offlineMode)
		return;
	ProjectDocument& doc = m_session->document();
	if (doc.hardwareSalt.isEmpty())
		QMessageBox::information(this, "Developer license", "This project has no hardware salt. The license is bound with an empty salt and only fits an application that uses none.");
	bool created = false;
	const QString customerId = ensureDeveloperCustomer(doc, &created);
	if (customerId.isEmpty())
	{
		QMessageBox::warning(this, "Developer license", "The customer \"Developer\" could not be created.");
		return;
	}
	if (created)
		m_session->markChanged();   // the customer list is part of the project from now on
	QString issuedHash;
	{
		NewLicenseDialog dlg(doc, customerId, QString(), this);
		dlg.prefillDeveloper(developerRequest(doc), developerValues(doc));
		while (dlg.exec() == QDialog::Accepted)
		{
			const IssueResult r = issueOfflineLicense(doc, dlg.issue());
			if (r.ok)
			{
				issuedHash = r.hash;
				if (!r.note.isEmpty())
					QMessageBox::information(this, "License created", r.note);
				break;
			}
			QMessageBox::warning(this, "License not created", r.error);
		}
	}
	if (issuedHash.isEmpty())
	{
		if (created)
		{
			deleteCustomer(doc, customerId);   // nothing refers to it yet
			m_session->markChanged();
		}
		return;
	}
	selectLicense(issuedHash);
	m_session->markChanged();
	saveFile(issuedHash);   // the user chooses where the file goes
}

void LicensesPage::newLicense(const QString& customerId, const QString& templateName)
{
	if (!m_session->isOpen() || !(m_session->document().offlineMode || m_session->document().onlineMode))
		return;
	if (m_online && m_online->busy() && m_session->document().onlineMode)   // an online license could not be sent now: do not collect input first
	{
		QMessageBox::information(this, "Server call running", "A server call is running; wait for it to finish.");
		return;
	}
	NewLicenseDialog dlg(m_session->document(), customerId, templateName, this);
	while (dlg.exec() == QDialog::Accepted)
	{
		if (dlg.isOnline())
		{
			const OnlineIssue issue = dlg.onlineIssue();
			const OnlineCall call = callAdd(m_session->document(), issue);
			if (!call.ok)
			{
				QMessageBox::warning(this, "License not created", call.error);
				continue;
			}
			newOnlineLicense(issue);
			return;
		}
		const IssueResult r = issueOfflineLicense(m_session->document(), dlg.issue());
		if (r.ok)
		{
			selectLicense(r.hash);
			m_session->markChanged();
			if (!r.note.isEmpty())
				QMessageBox::information(this, "License created", r.note);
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

bool LicensesPage::pickCustomer(const QString& current, QString& out)
{
	const ProjectDocument& doc = m_session->document();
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
		return false;
	out = combo->currentData().toString();
	return true;
}

void LicensesPage::assign(const QString& hash)
{
	const LicenseRecord* rec = record(hash);
	QString chosen, error;
	if (!pickCustomer(rec ? rec->customerId : QString(), chosen))
		return;
	rec = record(hash);   // looked up again: the dialog was open for a while
	const ServerLicense* sv = rec ? nullptr : serverRow(hash);
	const bool done = rec ? assignLicense(m_session->document(), hash, chosen, &error)
						  : (sv && assignServerOnly(m_session->document(), *sv, chosen, &error));   // server only: creates the local record
	if (!done)
	{
		QMessageBox::warning(this, "Not assigned", error.isEmpty() ? QString("The license is not on the server view any more.") : error);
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

void LicensesPage::reissue(const QString& hash, const QString& suggested)
{
	const LicenseRecord* rec = nullptr;
	for (const LicenseRecord& l : m_session->document().licenses)
		if (l.hash == hash)
			rec = &l;
	if (!rec)
		return;
	ReissueDialog dlg(m_session->document(), *rec, suggested, this);
	while (dlg.exec() == QDialog::Accepted)
	{
		const IssueResult r = reissueOfflineLicense(m_session->document(), hash, dlg.changes());
		if (r.ok)
		{
			m_session->markChanged();
			QMessageBox::information(this, "License re-issued", "A new file was created. Save it with \"Save license file...\" and send it to the customer. "
									 "The old file remains valid until its own end date." + (r.note.isEmpty() ? QString() : "\n\n" + r.note));
			return;
		}
		QMessageBox::warning(this, "Re-issue failed", r.error);
	}
}

void LicensesPage::renamePcOf(const QString& hash)
{
	const LicenseRecord* rec = nullptr;
	for (const LicenseRecord& l : m_session->document().licenses)
		if (l.hash == hash)
			rec = &l;
	if (!rec || rec->pcs.isEmpty())
		return;
	QStringList names;
	for (const SeatPc& p : rec->pcs)
		names << p.name;
	bool ok = false;
	const QString pick = names.size() == 1 ? names.first()
		: QInputDialog::getItem(this, "Rename PC", "PC:", names, 0, false, &ok);
	if (names.size() > 1 && !ok)
		return;
	const QString current = pick;
	QString hw;
	for (const SeatPc& p : rec->pcs)
		if (p.name == current)
			hw = p.hardwareId;
	const QString name = QInputDialog::getText(this, "Rename PC", "New name:", QLineEdit::Normal, current, &ok);
	if (!ok)
		return;
	QString error;
	if (!renamePc(m_session->document(), hash, hw, name, &error))
	{
		QMessageBox::warning(this, "Rename PC", error);
		return;
	}
	m_session->markChanged();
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
	PageUtil::messagePlain(this, QMessageBox::Information, "Check a license file", checkLicenseFileAt(m_session->document(), path).text);
}

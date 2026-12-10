// Online part of the Licenses page (spec 7.2, 7.3, 9.2): joined rows, detail with machines, the server actions.

#include "LicensesPage.h"

#include "LicenseDialogs.h"
#include "OnlineAdmin.h"
#include "OnlineDialogs.h"
#include "OverviewOps.h"
#include "PageUtil.h"
#include "ProjectOps.h"
#include "Session.h"

#include <QClipboard>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHash>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QStyle>
#include <QVBoxLayout>

using namespace LicenseTool;
using LicenseManager::License;
using PageUtil::label;

namespace
{
	QString customerName(const ProjectDocument& doc, const QString& id)
	{
		for (const Customer& c : doc.customers)
			if (c.id == id)
				return c.name.isEmpty() ? c.company : c.name;
		return "(unassigned)";
	}

	// "2026-12-10T09:41:00" -> "2026-12-10 09:41"
	QString shortTime(const QString& iso) { return QString(iso.left(16)).replace('T', ' '); }

	// A date the dialog can edit: the end of a day and the start of a day show as a plain date.
	QString editable(const QString& value, bool isEnd)
	{
		if ((isEnd && value.endsWith("T23:59:59")) || (!isEnd && value.endsWith("T00:00:00")))
			return value.left(10);
		return value;
	}
}

namespace
{
	// The fields an action depends on: an answer that no longer matches means the server view changed under an open dialog.
	bool sameServerView(const ServerLicense& a, const ServerLicense& b)
	{
		return a.hash == b.hash && a.seats == b.seats && a.inUse == b.inUse && a.validFrom == b.validFrom && a.validUntil == b.validUntil &&
			   a.revoked == b.revoked && a.data == b.data;
	}
}

bool LicensesPage::busyRefused()
{
	if (!m_online || !m_online->busy())
		return false;
	QMessageBox::information(this, "Server call running", "A server call is running; wait for it to finish.");
	return true;
}

// Looks the license up again after a dialog: false (with a message) when it vanished or changed while the dialog was open.
bool LicensesPage::unchangedAfterDialog(const ServerLicense& before)
{
	const ServerLicense* now = serverRow(before.hash);
	if (now && sameServerView(before, *now))
		return true;
	QMessageBox::information(this, "Server data changed", "The server data of this license changed while the dialog was open. Nothing was sent. Try again.");
	return false;
}

bool LicensesPage::onlineActive() const
{
	return m_online && m_session->isOpen() && m_session->document().onlineMode;
}

const LicenseRecord* LicensesPage::record(const QString& hash) const
{
	for (const LicenseRecord& l : m_session->document().licenses)
		if (l.hash == hash)
			return &l;
	return nullptr;
}

const ServerLicense* LicensesPage::serverRow(const QString& hash) const
{
	if (!onlineActive() || !m_online->hasSnapshot())
		return nullptr;
	const int i = m_online->snapshot().indexOf(hash);
	return i >= 0 ? &m_online->snapshot().licenses.at(i) : nullptr;
}

QList<LicensesPage::Row> LicensesPage::rows() const
{
	QList<Row> out;
	if (!m_session->isOpen())
		return out;
	const ProjectDocument& doc = m_session->document();
	QHash<QString, OnlineRow> joined;
	QList<OnlineRow> serverOnly;
	if (onlineActive() && m_online->hasSnapshot())
		for (const OnlineRow& r : joinSnapshot(doc, m_online->snapshot()))
		{
			if (r.local >= 0)
				joined.insert(r.hash, r);
			else
				serverOnly.append(r);
		}
	for (int i = 0; i < doc.licenses.size(); ++i)
	{
		Row r;
		r.hash = doc.licenses.at(i).hash;
		r.rec = i;
		const auto it = joined.constFind(r.hash);
		if (it != joined.constEnd())
		{
			r.srv = it->server;
			r.link = static_cast<int>(it->link);
		}
		out.append(r);
	}
	for (const OnlineRow& o : serverOnly)
	{
		Row r;
		r.hash = o.hash;
		r.srv = o.server;
		r.link = static_cast<int>(LinkState::serverOnly);
		out.append(r);
	}
	return out;
}

StateInfo LicensesPage::stateOf(const Row& row) const
{
	// The server is the truth: its validity, seats and blocked flag decide the state.
	return effectiveState(row.rec >= 0 ? &m_session->document().licenses.at(row.rec) : nullptr,
						  row.srv >= 0 ? &m_online->snapshot().licenses.at(row.srv) : nullptr);
}

void LicensesPage::updateBusy()
{
	const bool busy = m_online && m_online->busy();
	m_refresh->setEnabled(!busy);
	m_new->setEnabled(!busy);
	for (const QPointer<QPushButton>& b : m_actions)
		if (b)
			b->setEnabled(b->property("base").toBool() && !busy);
}

void LicensesPage::updateReadAt()
{
	if (!onlineActive())
		return;
	m_readAt->setText(m_online->hasSnapshot() ? "Server data read " + shortTime(m_online->snapshot().readAt) + " UTC, instance " + m_online->instance() : QString("Server data not read yet (instance " + m_online->instance() + ")."));
}

void LicensesPage::showNotice(const QString& text, bool error)
{
	m_notice->setText(text);
	m_notice->setObjectName(error ? "crit" : "muted");
	m_notice->style()->unpolish(m_notice);
	m_notice->style()->polish(m_notice);
	m_notice->setVisible(onlineActive() && !text.isEmpty());
}

bool LicensesPage::failed(const ScriptResult& r)
{
	if (r.ok())
		return false;
	const QString text = m_online->friendlyMessage(r);
	const bool setupIssue = r.error == ServerError::notLoggedIn || r.error == ServerError::unknownInstance;
	if (r.error == ServerError::notLoggedIn)
		m_online->checkStatus(this, false);
	showNotice(text, true);
	if (setupIssue)
	{
		QMessageBox box(QMessageBox::Warning, "Server call failed", text, QMessageBox::Ok, this);
		box.setTextFormat(Qt::PlainText);
		QPushButton* open = box.addButton("Open Server page", QMessageBox::ActionRole);
		box.exec();
		if (box.clickedButton() == open)
			emit m_online->openServerPageRequested();
	}
	else
		PageUtil::messagePlain(this, QMessageBox::Warning, "Server call failed", text);
	return true;
}

void LicensesPage::runCall(const OnlineCall& call, const std::function<void(const ScriptResult&)>& done)
{
	if (!m_online)
		return;
	if (m_online->busy())
	{
		QMessageBox::information(this, "Server call running", "A server call is running; wait for it to finish.");
		return;
	}
	QPointer<LicensesPage> self(this);
	m_online->run(this, call, [self, done](const ScriptResult& r) {
		if (self)
			done(r);
	});
}

void LicensesPage::afterChange(bool changed)
{
	if (changed)   // only when a record of the project was touched
		m_session->markChanged();
	m_online->refresh(this);   // the server is the truth: read it again
}

bool LicensesPage::confirm(const QString& title, const QString& text, const QString& okText)
{
	QMessageBox box(QMessageBox::Question, title, text + "\n\nServer instance: " + m_online->instance(), QMessageBox::NoButton, this);
	QPushButton* ok = box.addButton(okText, QMessageBox::AcceptRole);
	box.addButton(QMessageBox::Cancel);
	box.setDefaultButton(QMessageBox::Cancel);
	box.exec();
	return box.clickedButton() == ok;
}

bool LicensesPage::typedConfirm(const QString& title, const QString& text, const QString& word)
{
	bool ok = false;
	const QString typed = QInputDialog::getText(this, title, text + "\n\nServer instance: " + m_online->instance() + "\n\nType the first 8 characters of its hash to confirm: " + word,
												QLineEdit::Normal, QString(), &ok);
	if (!ok)
		return false;
	if (typed.trimmed().toLower() != word)
	{
		QMessageBox::information(this, title, "The text does not match. Nothing was deleted.");
		return false;
	}
	return true;
}

// ---------------------------------------------------------------- detail

void LicensesPage::showOnlineDetail(const Row& row)
{
	const ProjectDocument& doc = m_session->document();
	const LicenseRecord* rec = row.rec >= 0 ? &doc.licenses.at(row.rec) : nullptr;
	const ServerLicense* sv = row.srv >= 0 ? &m_online->snapshot().licenses.at(row.srv) : nullptr;
	const QString hash = row.hash;
	const bool busy = m_online->busy();
	const bool serverSide = sv != nullptr;                                   // seen on the server in the last snapshot
	const bool localOnly = row.link == static_cast<int>(LinkState::localOnly);
	const bool serverOnly = row.link == static_cast<int>(LinkState::serverOnly);
	const bool unread = row.link < 0;                                        // no snapshot yet
	const StateInfo info = stateOf(row);
	const QString productKey = rec && !rec->licenseId.isEmpty()
		? QString::fromStdString(License::formatProductKey(rec->licenseId.toStdString())) : QString();
	const Customer* customer = nullptr;
	if (rec)
		for (const Customer& c : doc.customers)
			if (c.id == rec->customerId)
				customer = &c;
	const QString linkText = serverOnly ? "Server only" : localOnly ? "Local only" : unread ? "Server not read" : "Linked";

	QWidget* w = new QWidget;
	QVBoxLayout* v = new QVBoxLayout(w);
	v->setContentsMargins(16, 14, 16, 14);
	v->setSpacing(8);
	v->addWidget(label(rec ? customerName(doc, rec->customerId) : "Server only license " + hash.left(8) + "...", "h1"));
	v->addWidget(label("Online  |  " + stateText(info) + "  |  " + linkText +
					   (customer ? "  |  " + customer->name + (customer->email.isEmpty() ? QString() : ", " + customer->email)
								 : (rec ? QString("  |  No customer assigned") : QString()))));
	if (serverOnly)
		v->addWidget(label("Server only: the license is on the server but has no record in this project (created on the command line, or the project lost it). "
						   "The product key is unknown and cannot be sent again. Assign it to a customer to create the record.", "warn"));
	if (localOnly)
		v->addWidget(label(rec && rec->pending
							   ? "Not confirmed: the creation did not get a clear answer from the server. Refresh decides whether the license exists."
							   : "Local only: the record is in this project but the server does not have it (instance re-created). Offered: Restore to server.", "warn"));
	if (unread)
		v->addWidget(label("The server was not read yet. Press \"Refresh from server\"; until then the values below are the project's notes.", "muted"));

	v->addWidget(label("LICENSE", "h2"));
	QFormLayout* form = new QFormLayout;
	QLabel* keyText = label(productKey.isEmpty() ? "(unknown)" : (m_reveal ? productKey : QString(productKey).replace(QRegularExpression("[A-Z0-9]"), "*")), "mono", false);
	keyText->setTextInteractionFlags(Qt::NoTextInteraction);
	QPushButton* reveal = new QPushButton(m_reveal ? "Hide" : "Show");
	reveal->setEnabled(!productKey.isEmpty());
	reveal->setAccessibleName("Show or hide the product key");
	QPushButton* copyKey = new QPushButton("Copy product key");
	copyKey->setEnabled(!productKey.isEmpty());
	QHBoxLayout* keyRow = new QHBoxLayout;
	keyRow->addWidget(keyText);
	keyRow->addWidget(reveal);
	keyRow->addWidget(copyKey);
	keyRow->addStretch(1);
	form->addRow("Product key", keyRow);
	form->addRow("Hash", label(hash.left(16) + "...", "mono", false));
	if (rec)
		form->addRow("Template", label(rec->templateName.isEmpty() ? "(none)" : rec->templateName));
	const QString from = sv ? sv->validFrom : (rec ? rec->validFrom : QString());
	const QString until = sv ? sv->validUntil : (rec ? rec->validUntil : QString());
	form->addRow("Valid", label((from.isEmpty() ? "from the start" : "from " + PageUtil::dateOnly(from)) + " to " +
								(until.isEmpty() ? "no end" : PageUtil::dateOnly(until))));
	if (sv)
	{
		form->addRow("Seats", label(QString("%1 of %2 in use").arg(sv->inUse).arg(sv->seats)));
		form->addRow("Blocked", label(sv->revoked ? "Yes" : "No"));
		form->addRow("Releases", label(QString("%1 in the last 30 days").arg(sv->releases30d) +
									   (doc.maxReleasesPer30Days > 0 ? QString(" (allowed: %1)").arg(doc.maxReleasesPer30Days) : QString())));
	}
	else if (rec)
		form->addRow("Seats", label(QString::number(rec->seats) + " (project record)"));
	if (rec && !rec->pcs.isEmpty())
		form->addRow("Bound to", label(QString("%1 PCs: only these PCs can take a seat.").arg(rec->pcs.size())));
	v->addLayout(form);

	// Drift between the project's PC list and the server's (an older server sends no list: nothing to compare).
	if (rec && sv)
	{
		const PcDrift drift = pcDrift(*rec, m_online->snapshot());
		if (drift.known && !drift.inSync())
		{
			QStringList parts;
			if (!drift.onlyLocal.isEmpty())
				parts << "not on the server: " + drift.onlyLocal.join(", ");
			if (!drift.onlyServer.isEmpty())
				parts << "only on the server: " + drift.onlyServer.join(", ");
			QLabel* driftNote = label("The PC list of the server differs from the project (" + parts.join("; ") + "). \"Send PC list\" makes the server's list equal to the project's.", "warn");
			driftNote->setProperty("testId", "detailPcDrift");
			QPushButton* send = new QPushButton("Send PC list");
			send->setObjectName("detailSendPcs");
			send->setProperty("base", true);
			send->setEnabled(!busy);
			m_actions.append(send);
			connect(send, &QPushButton::clicked, this, [this, hash]() { sendPcList(hash); });
			v->addWidget(driftNote);
			v->addWidget(send, 0, Qt::AlignLeft);
		}
	}

	v->addWidget(label("PROPERTY VALUES", "h2"));
	v->addWidget(PageUtil::valuesTable(doc, sv ? sv->data : (rec ? rec->values : QMap<QString, QString>())));

	v->addWidget(label("MACHINES", "h2"));
	if (!sv)
		v->addWidget(label(localOnly ? "Not on the server: machines unknown." : "Machines are known after the server was read.", "muted"));
	else
	{
		QGridLayout* g = new QGridLayout;
		g->setHorizontalSpacing(12);
		const QStringList heads = {"Hardware id", QString(), "First contact", "Last contact", QString()};
		for (int c = 0; c < heads.size(); ++c)
			if (!heads.at(c).isEmpty())
				g->addWidget(label(heads.at(c), "h2", false), 0, c);
		int n = 0;
		for (const ServerActivation& a : m_online->snapshot().activations)
		{
			if (a.hash != hash)
				continue;
			const int r = ++n;
			const QString hw = a.hardwareId;
			const QString pcName = rec ? pcNameOf(*rec, hw) : QString();
			g->addWidget(label((pcName.isEmpty() ? QString() : pcName + "  ") + hw.left(12) + "...", "mono", false), r, 0);
			QPushButton* copy = new QPushButton("Copy");
			copy->setAccessibleName("Copy hardware id " + hw.left(12));
			connect(copy, &QPushButton::clicked, this, [hw]() { QGuiApplication::clipboard()->setText(hw); });
			g->addWidget(copy, r, 1);
			g->addWidget(label(shortTime(a.firstSeen), nullptr, false), r, 2);
			g->addWidget(label(shortTime(a.lastSeen), nullptr, false), r, 3);
			QPushButton* freeBtn = new QPushButton("Free seat");
			freeBtn->setAccessibleName("Free seat of " + hw.left(12));
			freeBtn->setProperty("base", true);
			freeBtn->setEnabled(!busy);
			m_actions.append(freeBtn);
			connect(freeBtn, &QPushButton::clicked, this, [this, hash, hw]() { freeSeat(hash, hw); });
			g->addWidget(freeBtn, r, 4);
		}
		g->setColumnStretch(5, 1);
		if (n == 0)
			v->addWidget(label("No machine has taken a seat yet.", "muted"));
		else
			v->addLayout(g);
	}

	// ---- actions: a button and the effect next to it (7.3)
	v->addWidget(label("ACTIONS", "h2"));
	QGridLayout* acts = new QGridLayout;
	acts->setHorizontalSpacing(12);
	acts->setVerticalSpacing(6);
	acts->setColumnStretch(1, 1);
	auto act = [&](const QString& text, const QString& hint, bool enabled, std::function<void()> fn) {
		QPushButton* b = new QPushButton(text);
		b->setProperty("base", enabled);
		b->setEnabled(enabled && !busy);
		m_actions.append(b);
		const int r = acts->rowCount();
		acts->addWidget(b, r, 0, Qt::AlignTop);
		acts->addWidget(label(hint, "muted"), r, 1);
		connect(b, &QPushButton::clicked, this, fn);
		return b;
	};
	const bool onServer = serverSide;   // the operation needs the license on the server
	const int lease = doc.leaseDays;
	const QString effects = OnlineTexts::offlinePc(lease);
	act(sv && sv->revoked ? "Unblock" : "Block", "Takes effect at the next contact with the server. " + effects, onServer,
		[this, hash, blocked = sv && sv->revoked]() { blockLicense(hash, !blocked); });
	const bool hasPcs = rec && !rec->pcs.isEmpty();
	act("Seats...", hasPcs ? "Not available: the seats of this license are its PCs. Use Edit PCs." : "Takes effect at once for new machines. " + OnlineTexts::lowerSeats(),
		onServer && !hasPcs, [this, hash]() { changeSeats(hash); });
	if (hasPcs)
		act("Edit PCs...", "Takes effect at once for new contacts; a removed PC loses its seat and is refused at its next contact. " + effects, onServer,
			[this, hash]() { editPcs(hash); });
	act("Validity...", "Takes effect with the next lease (next application start).", onServer, [this, hash]() { changeValidity(hash); });
	act("Properties...", "Takes effect with the next lease. " + effects, onServer, [this, hash]() { changePropertiesDialog(hash); });
	act("Apply a property to all...", "One property for all online licenses of the server; a confirmation lists what changes.",
		m_online->hasSnapshot() && !m_online->snapshot().licenses.isEmpty(), [this]() { applyPropertyToAll(); });
	bool anyMachine = false;
	for (const ServerActivation& a : m_online->snapshot().activations)
		anyMachine = anyMachine || (sv && a.hash == hash);
	act("Free all seats...", "Takes effect at once; every machine is refused at its next contact. " + OnlineTexts::freeSeat(), onServer && anyMachine,
		[this, hash]() { freeSeat(hash, QString()); });
	const bool pending = rec && rec->pending;
	const QString pendingHint = "Not confirmed yet: refresh in a few seconds.";
	if (localOnly)
		act("Restore to server", pending ? pendingHint : "Adds the license to the server again with its stored hash; seats, validity and values come from the project record. Machines must activate again.",
			rec != nullptr && !pending, [this, hash]() { restoreLicense(hash); });
	act("Assign to customer...", "Local only: the server stores no customer.", rec != nullptr || serverSide, [this, hash]() { assign(hash); });
	act("Delete...", pending ? pendingHint : localOnly || unread ? "Removes the local record." : "Removes the license, its machines and releases from the server and the local record. This cannot be undone.",
		!unread && !pending, [this, hash]() { deleteOnline(hash); });
	v->addLayout(acts);

	QLabel* note = label(QString(), "muted");
	QHBoxLayout* more = new QHBoxLayout;
	QPushButton* deliveryBtn = new QPushButton("Copy delivery text");
	deliveryBtn->setEnabled(!productKey.isEmpty());
	QPushButton* editDeliveryBtn = new QPushButton("Edit delivery text...");
	editDeliveryBtn->setObjectName("detailEditDelivery");
	QPushButton* customerBtn = new QPushButton("Open customer");
	PageUtil::hideUnless(customerBtn, customer != nullptr);
	more->addWidget(deliveryBtn);
	more->addWidget(editDeliveryBtn);
	more->addWidget(customerBtn);
	more->addStretch(1);
	v->addLayout(more);
	v->addWidget(note);
	v->addWidget(label("Only the product key and the delivery text are copied to the clipboard. The tool sends nothing itself.", "muted"));

	if (rec)
	{
		v->addWidget(label("HISTORY", "h2"));
		v->addWidget(PageUtil::historyTable(*rec));
	}
	v->addStretch(1);

	connect(reveal, &QPushButton::clicked, this, [this]() { m_reveal = !m_reveal; showDetail(); });
	connect(copyKey, &QPushButton::clicked, this, [productKey, note]() {
		QGuiApplication::clipboard()->setText(productKey);
		note->setText("Product key copied to the clipboard.");
	});
	connect(deliveryBtn, &QPushButton::clicked, this, [this, hash, note]() {
		if (const LicenseRecord* r = record(hash))
		{
			QGuiApplication::clipboard()->setText(deliveryText(m_session->document(), *r));
			note->setText("Delivery text copied to the clipboard.");
		}
	});
	connect(editDeliveryBtn, &QPushButton::clicked, this, [this, hash]() {
		if (const LicenseRecord* r = record(hash))
		{
			DeliveryTextDialog dlg(m_session->document(), *r, this);
			if (dlg.exec() == QDialog::Accepted)
			{
				m_session->document().deliveryText = dlg.storedText();
				m_session->markChanged();
			}
		}
	});
	if (customer)
		connect(customerBtn, &QPushButton::clicked, this, [this, id = customer->id]() { emit openCustomerRequested(id); });
	PageUtil::setDetail(m_detail, w);
}

// ---------------------------------------------------------------- actions

void LicensesPage::blockLicense(const QString& hash, bool block)
{
	if (busyRefused() || !serverRow(hash))
		return;
	const int lease = m_session->document().leaseDays;
	if (!confirm(block ? "Block license" : "Unblock license",
				 (block ? "The license is refused at the next contact of each machine with the server.\n\n" : "The license works again at the next contact with the server.\n\n") +
					 OnlineTexts::offlinePc(lease),
				 block ? "Block" : "Unblock") ||
		!serverRow(hash))   // gone while the question was open
		return;
	runCall(callBlock(hash, block), [this, hash, block](const ScriptResult& r) {
		if (failed(r))
			return;
		afterChange(applyBlock(m_session->document(), hash, block));
	});
}

void LicensesPage::changeSeats(const QString& hash)
{
	if (busyRefused())
		return;
	const ServerLicense* sv = serverRow(hash);
	if (!sv)
		return;
	const ServerLicense before = *sv;   // a copy: the snapshot can be replaced while the dialog is open
	SeatsDialog dlg(before.seats, before.inUse, this);
	if (dlg.exec() != QDialog::Accepted || dlg.seats() == before.seats || !unchangedAfterDialog(before))
		return;
	const int seats = dlg.seats();
	runCall(callSeats(hash, seats, record(hash)), [this, hash, seats](const ScriptResult& r) {
		if (failed(r))
			return;
		afterChange(applySeats(m_session->document(), hash, seats));
	});
}

void LicensesPage::editPcs(const QString& hash)
{
	if (busyRefused())
		return;
	const ServerLicense* sv = serverRow(hash);
	const LicenseRecord* rec = record(hash);
	if (!sv || !rec || rec->pcs.isEmpty())
		return;
	const ProjectDocument& doc = m_session->document();
	const ServerLicense before = *sv;   // a copy: the snapshot can be replaced while the dialog is open
	QDialog dlg(this);
	dlg.setWindowTitle("Edit PCs");
	dlg.setMinimumWidth(620);
	PcListEditor* editor = new PcListEditor(doc, rec->pcs, true);
	editor->setObjectName("editPcs");
	QLabel* removedNote = label(QString(), "warn");
	removedNote->setVisible(false);
	QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	buttons->button(QDialogButtonBox::Ok)->setText("Send PC list");
	buttons->button(QDialogButtonBox::Ok)->setObjectName("primary");
	QVBoxLayout* v = new QVBoxLayout(&dlg);
	v->setContentsMargins(18, 16, 18, 14);
	v->addWidget(label("PCs of the license", "h1"));
	v->addWidget(label("Only these PCs can take a seat. The server list becomes exactly this list; a removed PC loses its seat now and is refused at its next contact. " +
					   OnlineTexts::offlinePc(doc.leaseDays), "muted"));
	v->addWidget(editor);
	v->addWidget(removedNote);
	v->addWidget(buttons);
	auto refresh = [&]() {
		const QStringList removed = editor->removedNames();
		removedNote->setText(removed.isEmpty() ? QString() : "Removed: " + removed.join(", ") + ". Their seats are freed.");
		removedNote->setVisible(!removed.isEmpty());
		buttons->button(QDialogButtonBox::Ok)->setEnabled(editor->isValid() && editor->changed());
	};
	connect(editor, &PcListEditor::edited, &dlg, refresh);
	refresh();
	connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
	if (dlg.exec() != QDialog::Accepted || !unchangedAfterDialog(before))
		return;
	const QList<SeatPc> pcs = editor->pcs();
	runCall(callAllow(m_session->document(), hash, pcs), [this, hash, pcs](const ScriptResult& r) {
		if (failed(r))
			return;
		afterChange(applyAllow(m_session->document(), hash, pcs, r.doc.value("freed").toInt()));
	});
}

void LicensesPage::sendPcList(const QString& hash)
{
	if (busyRefused())
		return;
	const LicenseRecord* rec = record(hash);
	if (!rec || rec->pcs.isEmpty() || !serverRow(hash))
		return;
	const QList<SeatPc> pcs = rec->pcs;
	if (!confirm("Send PC list", QString("The server's PC list becomes the project's list (%1 PCs). PCs that are not in it lose their seat and are refused at their next contact.").arg(pcs.size()),
				 "Send PC list") ||
		!serverRow(hash))
		return;
	runCall(callAllow(m_session->document(), hash, pcs), [this, hash, pcs](const ScriptResult& r) {
		if (failed(r))
			return;
		afterChange(applyAllow(m_session->document(), hash, pcs, r.doc.value("freed").toInt()));
	});
}

void LicensesPage::changeValidity(const QString& hash, const QString& suggestedUntil)
{
	if (busyRefused())
		return;
	const ServerLicense* sv = serverRow(hash);
	if (!sv)
	{
		QMessageBox::information(this, "Change validity", "The license is not in the last server reading. Press \"Refresh from server\" on the Licenses page first.");
		return;
	}
	const ServerLicense before = *sv;   // a copy: the snapshot can be replaced while the dialog is open
	const QString oldFrom = editable(before.validFrom, false), oldUntil = editable(before.validUntil, true);
	ValidityDialog dlg(oldFrom, suggestedUntil.isEmpty() ? oldUntil : suggestedUntil, m_session->document().leaseDays, this);
	if (dlg.exec() != QDialog::Accepted || (dlg.from() == oldFrom && dlg.until() == oldUntil) || !unchangedAfterDialog(before))
		return;
	// The script takes both dates: the unchanged one is sent as the server holds it.
	const QString from = dlg.from() == oldFrom ? before.validFrom : dlg.from();
	const QString until = dlg.until() == oldUntil ? before.validUntil : dlg.until();
	runCall(callValidity(hash, from, until), [this, hash, from, until](const ScriptResult& r) {
		if (failed(r))
			return;
		afterChange(applyValidity(m_session->document(), hash, from, until));
	});
}

void LicensesPage::changePropertiesDialog(const QString& hash)
{
	if (busyRefused())
		return;
	const ServerLicense* sv = serverRow(hash);
	if (!sv)
		return;
	const ProjectDocument& doc = m_session->document();
	const ServerLicense before = *sv;   // a copy: the snapshot can be replaced while the dialog is open
	const QMap<QString, QString> current = before.data;
	QDialog dlg(this);
	dlg.setWindowTitle("Properties of the license");
	dlg.setMinimumWidth(560);
	ValuesEditor* editor = new ValuesEditor;
	editor->setup(doc, current);
	QScrollArea* area = new QScrollArea;
	area->setWidgetResizable(true);
	area->setMinimumHeight(160);
	QWidget* holder = new QWidget;
	QVBoxLayout* hl = new QVBoxLayout(holder);
	hl->addWidget(editor);
	hl->addStretch(1);
	area->setWidget(holder);
	QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	buttons->button(QDialogButtonBox::Ok)->setText("Change properties");
	buttons->button(QDialogButtonBox::Ok)->setObjectName("primary");
	QVBoxLayout* v = new QVBoxLayout(&dlg);
	v->setContentsMargins(18, 16, 18, 14);
	v->addWidget(label("Properties of the license", "h1"));
	v->addWidget(label("Takes effect with the next lease. " + OnlineTexts::offlinePc(doc.leaseDays), "muted"));
	v->addWidget(area, 1);
	v->addWidget(buttons);
	connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
	if (dlg.exec() != QDialog::Accepted || !unchangedAfterDialog(before))
		return;
	const QMap<QString, QString> now = editor->values();
	QMap<QString, QString> merge;
	QStringList remove;
	for (auto it = now.begin(); it != now.end(); ++it)
		if (current.value(it.key(), QString()) != it.value() || !current.contains(it.key()))
			merge[it.key()] = it.value();
	for (const Property& p : doc.properties)   // only defined keys are removed: keys the project does not know stay on the server
		if (!p.retired && current.contains(p.key) && !now.contains(p.key))
			remove << p.key;
	if (merge.isEmpty() && remove.isEmpty())
		return;
	runCall(callData(doc, hash, merge, remove), [this, hash, merge, remove](const ScriptResult& r) {
		if (failed(r))
			return;
		afterChange(applyData(m_session->document(), hash, merge, remove));
	});
}

void LicensesPage::applyPropertyToAll()
{
	if (busyRefused() || !m_online->hasSnapshot())
		return;
	const ProjectDocument& doc = m_session->document();
	const int count = m_online->snapshot().licenses.size();
	ApplyPropertyDialog dlg(doc, count, this);
	if (dlg.exec() != QDialog::Accepted || !m_online->hasSnapshot())
		return;
	if (m_online->snapshot().licenses.size() != count)
	{
		QMessageBox::information(this, "Server data changed", "The number of licenses on the server changed while the dialog was open. Nothing was sent. Try again.");
		return;
	}
	const QMap<QString, QString> merge = dlg.merge();
	const QStringList remove = dlg.remove();
	const OnlineCall call = callData(doc, QString(), merge, remove);
	if (!call.ok)
	{
		QMessageBox::warning(this, "Not sent", call.error);
		return;
	}
	if (!confirm("Apply to all online licenses",
				 QString("All %1 licenses on the server change: %2.\n\nTakes effect with the next lease. %3").arg(count).arg(dlg.summary(), OnlineTexts::offlinePc(doc.leaseDays)),
				 "Change all"))
		return;
	runCall(call, [this, merge, remove](const ScriptResult& r) {
		if (failed(r))
			return;
		afterChange(applyDataAll(m_session->document(), merge, remove) > 0);
	});
}

void LicensesPage::freeSeat(const QString& hash, const QString& hardwareId)
{
	if (busyRefused() || !serverRow(hash))
		return;
	const QString what = hardwareId.isEmpty() ? QString("all machines of this license") : "the machine " + hardwareId.left(12) + "...";
	if (!confirm("Free seat", "Frees the seat of " + what + ".\n\nThe seat is free at once. The machine is refused at its next contact with the server. " +
					 OnlineTexts::offlinePc(m_session->document().leaseDays) + "\n\n" + OnlineTexts::freeSeat(),
				 "Free seat") ||
		!serverRow(hash))   // gone while the question was open
		return;
	runCall(callFree(hash, hardwareId), [this, hash, hardwareId](const ScriptResult& r) {
		if (failed(r))
			return;
		afterChange(applyFree(m_session->document(), hash, hardwareId, r.doc.value("freed").toInt()));
	});
}

void LicensesPage::restoreLicense(const QString& hash)
{
	if (busyRefused())
		return;
	const LicenseRecord* rec = record(hash);
	if (!rec || rec->pending)
		return;
	const OnlineCall call = callRestore(*rec, m_session->document().serverProtocol);   // built from the record now: the call holds copies
	if (!call.ok)
	{
		QMessageBox::warning(this, "Not sent", call.error);
		return;
	}
	if (!confirm("Restore to server", "Adds this license to the server again with the stored hash. Seats, validity and values come from the project record. "
				 "Machines must activate again.", "Restore to server") ||
		!record(hash) || serverRow(hash))   // the record vanished, or the license is on the server by now
		return;
	runCall(call, [this, hash](const ScriptResult& r) {
		if (failed(r))
			return;
		afterChange(applyRestore(m_session->document(), hash));
	});
}

void LicensesPage::deleteOnline(const QString& hash)
{
	if (busyRefused())
		return;
	if (const LicenseRecord* p = record(hash))
		if (p->pending)   // the license may exist and this record holds its only copy of the product key
			return;
	const bool onServer = serverRow(hash) != nullptr;
	const QString word = hash.left(8);
	if (!typedConfirm("Delete license",
					  onServer ? "This removes the license, its machines and releases from the server and the local record. This cannot be undone."
							   : "This removes the local record from the project. The server does not have the license.",
					  word) ||
		(serverRow(hash) != nullptr) != onServer)   // the server view changed while the question was open
		return;
	if (!onServer)
	{
		if (applyDelete(m_session->document(), hash))
			m_session->markChanged();
		m_selected.clear();
		return;
	}
	runCall(callDelete(hash), [this, hash](const ScriptResult& r) {
		if (failed(r))
			return;
		const bool removed = applyDelete(m_session->document(), hash);   // a server-only row has no record: the call still happened
		m_selected.clear();
		afterChange(removed);
	});
}

void LicensesPage::newOnlineLicense(const OnlineIssue& issue)
{
	runCall(callAdd(m_session->document(), issue), [this, issue](const ScriptResult& r) {
		ProjectDocument& doc = m_session->document();
		const AddOutcome o = applyAdd(doc, issue, r);
		if (o.ok || o.pending)
		{
			selectLicense(o.hash);
			m_session->markChanged();
			if (o.pending)
				PageUtil::messagePlain(this, QMessageBox::Warning, "License not confirmed",
									 "The server did not give a clear answer. The license may exist on the server. The record is kept as not confirmed; "
									 "the next read of the server decides.\n\n" + o.error);
			else
				showNotice("License created. Show or copy the product key in the detail pane.", false);
			m_online->refresh(this);
			return;
		}
		if (!o.licenseId.isEmpty())
		{
			// The server created it but no record could be stored: the id must not get lost.
			if (QMessageBox::question(this, "License not stored", o.error + "\n\nThe license exists on the server. Copy its product key to the clipboard now?") == QMessageBox::Yes)
				QGuiApplication::clipboard()->setText(QString::fromStdString(License::formatProductKey(o.licenseId.toStdString())));
			m_online->refresh(this);
			return;
		}
		if (r.mayExist || r.ok())   // an OK answer that does not hold a usable id and hash: the license may exist too
		{
			QMessageBox::warning(this, "License not confirmed",
								 "The call ended without a usable answer. The license may exist on the server. The tool reads the server now; "
								 "a license that is there without a record shows as \"server only\".");
			m_online->refresh(this);
			return;
		}
		if (!failed(r))
			PageUtil::messagePlain(this, QMessageBox::Warning, "License not created", o.error);
	});
}

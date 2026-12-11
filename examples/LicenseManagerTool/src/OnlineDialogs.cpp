#include "OnlineDialogs.h"

#include "OnlineAdmin.h"
#include "PageUtil.h"
#include "ProjectOps.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpressionValidator>
#include <QSpinBox>
#include <QStyle>
#include <QVBoxLayout>

using namespace LicenseTool;
using PageUtil::label;

namespace OnlineTexts
{
	QString offlinePc(int leaseDays)
	{
		return QString("A PC that stays offline keeps its current state until its lease ends (default up to %1 days). "
					   "This applies to a block, to a removed feature and to a freed seat.").arg(leaseDays);
	}
	QString lowerSeats()
	{
		return "Lowering the seat count below the number of machines already activated removes nobody. "
			   "No further machine gets in until enough seats are freed.";
	}
	QString freeSeat() { return "Freeing a seat in the tool does not count against the customer's release limit."; }
}

static QDialogButtonBox* okCancel(QDialog* d, const QString& okText)
{
	QDialogButtonBox* b = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	b->button(QDialogButtonBox::Ok)->setText(okText);
	b->button(QDialogButtonBox::Ok)->setObjectName("primary");
	QObject::connect(b, &QDialogButtonBox::accepted, d, &QDialog::accept);
	QObject::connect(b, &QDialogButtonBox::rejected, d, &QDialog::reject);
	return b;
}

// ---------------------------------------------------------------- ScriptsFolderDialog

ScriptsFolderDialog::ScriptsFolderDialog(const QString& candidate, QWidget* parent)
	: QDialog(parent)
{
	setWindowTitle("Scripts folder (advanced)");
	setMinimumWidth(620);
	m_path = new QLineEdit(candidate);
	m_path->setAccessibleName("Scripts folder");
	m_path->setPlaceholderText("Folder server/cloudflare of the License Manager repository");
	QPushButton* browse = new QPushButton("Browse...");
	m_state = label(QString(), "muted");
	m_buttons = okCancel(this, "Use this folder");
	QPushButton* builtIn = m_buttons->addButton("Use the built-in scripts", QDialogButtonBox::ActionRole);
	connect(builtIn, &QPushButton::clicked, this, [this]() { done(UseBuiltIn); });

	QHBoxLayout* row = new QHBoxLayout;
	row->addWidget(m_path, 1);
	row->addWidget(browse);
	QVBoxLayout* v = new QVBoxLayout(this);
	v->setContentsMargins(18, 16, 18, 14);
	v->setSpacing(8);
	v->addWidget(label("Scripts folder (advanced)", "h1"));
	v->addWidget(label("The tool contains the server scripts and needs no folder. Only if you edit the scripts yourself, run them from your own "
					   "server/cloudflare folder. They run with your user rights and use your Cloudflare login. Confirm only a folder you trust.", "muted"));
	v->addWidget(label("Folder (full path):", "h2"));
	v->addLayout(row);
	v->addWidget(m_state);
	v->addWidget(m_buttons);
	connect(m_path, &QLineEdit::textChanged, this, &ScriptsFolderDialog::refresh);
	connect(browse, &QPushButton::clicked, this, &ScriptsFolderDialog::browse);
	refresh();
}

QString ScriptsFolderDialog::path() const { return QDir::cleanPath(m_path->text().trimmed()); }

void ScriptsFolderDialog::refresh()
{
	const bool ok = OnlineAdmin::validScriptsFolder(path());
	m_state->setText(ok ? "The folder holds scripts/license.mjs, scripts/setup.mjs, scripts/backup.mjs and package.json."
						: "Not a scripts folder: give the full path of a folder that contains scripts/license.mjs, scripts/setup.mjs, scripts/backup.mjs and package.json.");
	m_state->setObjectName(ok ? "muted" : "crit");
	m_state->style()->unpolish(m_state);
	m_state->style()->polish(m_state);
	m_buttons->button(QDialogButtonBox::Ok)->setEnabled(ok);
}

void ScriptsFolderDialog::browse()
{
	const QString dir = QFileDialog::getExistingDirectory(this, "Scripts folder (server/cloudflare)", path());
	if (!dir.isEmpty())
		m_path->setText(dir);
}

// ---------------------------------------------------------------- SeatsDialog

SeatsDialog::SeatsDialog(int current, int inUse, QWidget* parent)
	: QDialog(parent)
{
	setWindowTitle("Change seat count");
	setMinimumWidth(460);
	m_seats = new QSpinBox;
	m_seats->setRange(1, 1000000);
	m_seats->setValue(qMax(1, current));
	m_seats->setAccessibleName("Seats");
	QFormLayout* form = new QFormLayout;
	form->addRow("Seats", m_seats);
	QVBoxLayout* v = new QVBoxLayout(this);
	v->setContentsMargins(18, 16, 18, 14);
	v->setSpacing(8);
	v->addWidget(label("Change seat count", "h1"));
	v->addWidget(label(QString("Now %1 seats, %2 machines in use. Takes effect at once for new machines.").arg(current).arg(inUse)));
	v->addLayout(form);
	v->addWidget(label(OnlineTexts::lowerSeats(), "muted"));
	v->addWidget(okCancel(this, "Change seats"));
}

int SeatsDialog::seats() const { return m_seats->value(); }

// ---------------------------------------------------------------- ValidityDialog

ValidityDialog::ValidityDialog(const QString& from, const QString& until, int leaseDays, QWidget* parent)
	: QDialog(parent)
{
	setWindowTitle("Change validity");
	setMinimumWidth(500);
	m_from = new QLineEdit(from);
	m_from->setPlaceholderText("YYYY-MM-DD, empty = no start");
	m_from->setAccessibleName("Valid from");
	m_until = new QLineEdit(until);
	m_until->setPlaceholderText("YYYY-MM-DD, empty = no end");
	m_until->setAccessibleName("Valid until");
	m_from->setObjectName("validityFrom");
	m_until->setObjectName("validityUntil");
	QFormLayout* form = new QFormLayout;
	form->addRow("Valid from", PageUtil::dateRow(m_from));
	form->addRow("Valid until (through the end of that day, UTC)", PageUtil::dateRow(m_until, m_from));
	QVBoxLayout* v = new QVBoxLayout(this);
	v->setContentsMargins(18, 16, 18, 14);
	v->setSpacing(8);
	v->addWidget(label("Change validity", "h1"));
	v->addLayout(form);
	v->addWidget(label(QString("Takes effect with the next lease: a running application sees it at its next start or lease renewal (up to %1 days offline).").arg(leaseDays), "muted"));
	v->addWidget(okCancel(this, "Change validity"));
}

QString ValidityDialog::from() const { return m_from->text().trimmed(); }
QString ValidityDialog::until() const { return m_until->text().trimmed(); }

// ---------------------------------------------------------------- ApplyPropertyDialog

ApplyPropertyDialog::ApplyPropertyDialog(const ProjectDocument& doc, int licenseCount, QWidget* parent)
	: QDialog(parent), m_doc(doc)
{
	setWindowTitle("Apply a property to all online licenses");
	setMinimumWidth(520);
	m_prop = new QComboBox;
	m_prop->setAccessibleName("Property");
	for (const Property& p : doc.properties)
		if (!p.retired)
			m_prop->addItem((p.label.isEmpty() ? p.key : p.label) + "  [" + p.key + "]", p.key);
	m_box = new QCheckBox("On");
	m_edit = new QLineEdit;
	m_edit->setAccessibleName("Value");
	m_remove = new QCheckBox("Remove the key from the licenses (off / 0 / empty)");
	QFormLayout* form = new QFormLayout;
	form->addRow("Property", m_prop);
	form->addRow("Value", m_box);
	form->addRow(QString(), m_edit);
	form->addRow(QString(), m_remove);
	QDialogButtonBox* b = okCancel(this, "Continue...");
	b->button(QDialogButtonBox::Ok)->setEnabled(m_prop->count() > 0);
	QVBoxLayout* v = new QVBoxLayout(this);
	v->setContentsMargins(18, 16, 18, 14);
	v->setSpacing(8);
	v->addWidget(label("Apply a property to all online licenses", "h1"));
	v->addWidget(label(QString("Sets one property on all %1 licenses of the server, also those of customers you did not think of. "
							   "A confirmation lists what changes. Takes effect with the next lease.").arg(licenseCount), "muted"));
	v->addLayout(form);
	v->addWidget(b);
	connect(m_prop, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &ApplyPropertyDialog::refresh);
	connect(m_remove, &QCheckBox::toggled, this, &ApplyPropertyDialog::refresh);
	refresh();
}

void ApplyPropertyDialog::refresh()
{
	const QString key = m_prop->currentData().toString();
	const Property* prop = nullptr;
	for (const Property& p : m_doc.properties)
		if (p.key == key)
			prop = &p;
	const bool isBool = prop && prop->type == "bool";
	const bool remove = m_remove->isChecked();
	m_box->setVisible(isBool);
	m_edit->setVisible(!isBool);
	m_box->setEnabled(!remove);
	m_edit->setEnabled(!remove);
	if (prop && !isBool)
	{
		m_edit->setValidator(prop->type == "int" ? new QRegularExpressionValidator(QRegularExpression("-?[0-9]{0,19}"), m_edit) : nullptr);
		m_edit->setMaxLength(kMaxTextValue);
	}
}

QMap<QString, QString> ApplyPropertyDialog::merge() const
{
	if (m_remove->isChecked())
		return {};
	const QString key = m_prop->currentData().toString();
	for (const Property& p : m_doc.properties)
		if (p.key == key)
		{
			const QString v = p.type == "bool" ? (m_box->isChecked() ? "1" : "0") : m_edit->text();
			// An off value is not stored: it removes the key (see remove()).
			return isEnabledValue(p, v) ? QMap<QString, QString>{ { key, v } } : QMap<QString, QString>();
		}
	return {};
}

QStringList ApplyPropertyDialog::remove() const
{
	if (m_remove->isChecked() || (merge().isEmpty() && !m_prop->currentData().toString().isEmpty()))
		return { m_prop->currentData().toString() };
	return {};
}

QString ApplyPropertyDialog::summary() const
{
	const QString key = m_prop->currentData().toString();
	if (!remove().isEmpty())
		return "remove " + key + (m_remove->isChecked() ? QString() : " (off value)");
	for (const Property& p : m_doc.properties)
		if (p.key == key)
			return key + " = " + PageUtil::displayValue(p, merge().value(key));
	return key;
}

// ---------------------------------------------------------------- ServerSettingsDialog

ServerSettingsDialog::ServerSettingsDialog(const QString& instance, int leaseDays, int maxReleases, int logMaxRows, QWidget* parent)
	: QDialog(parent)
{
	setWindowTitle("Change server settings");
	setMinimumWidth(520);
	m_lease = new QSpinBox;
	m_lease->setRange(1, 365);
	m_lease->setValue(qBound(1, leaseDays, 365));
	m_lease->setSuffix(" days");
	m_lease->setAccessibleName("Lease days");
	m_releases = new QSpinBox;
	m_releases->setRange(0, 100);
	m_releases->setValue(qBound(0, maxReleases, 100));
	m_releases->setAccessibleName("Releases per 30 days");
	m_logRows = new QSpinBox;
	m_logRows->setRange(0, 2000000);
	m_logRows->setSingleStep(10000);
	m_logRows->setValue(qBound(0, logMaxRows, 2000000));
	m_logRows->setSuffix(" rows");
	m_logRows->setAccessibleName("Request log size");
	m_logSize = new QLabel;
	m_logSize->setObjectName("muted");
	auto showSize = [this]() {
		const double mb = m_logRows->value() * 200.0 / 1e6;   // about 200 bytes per row
		m_logSize->setText(m_logRows->value() == 0 ? "off" : QString("\u2248 %1 MB on the server").arg(mb < 10 ? QString::number(mb, 'f', 1) : QString::number(qRound(mb))));
	};
	connect(m_logRows, QOverload<int>::of(&QSpinBox::valueChanged), this, showSize);
	showSize();
	QHBoxLayout* logRow = new QHBoxLayout;
	logRow->addWidget(m_logRows, 1);
	logRow->addWidget(m_logSize);
	QFormLayout* form = new QFormLayout;
	form->addRow("Lease length", m_lease);
	form->addRow("Seat releases per 30 days", m_releases);
	form->addRow("Request log size", logRow);
	QVBoxLayout* v = new QVBoxLayout(this);
	v->setContentsMargins(18, 16, 18, 14);
	v->setSpacing(8);
	v->addWidget(label("Change server settings", "h1"));
	v->addWidget(label("Server instance: " + instance, "muted"));
	v->addLayout(form);
	v->addWidget(label("The lease length is how long a PC may stay offline. A block, a removed feature and a freed seat reach it only when its lease ends. "
					   "0 releases per 30 days switches the release function off. The request log keeps the newest rows of every lease, release and status request "
					   "(license, hardware id, result; no IP address); the tool downloads and clears it when you open the project. 0 switches it off.", "muted"));
	v->addWidget(label("The settings are written to the instance configuration and the server is deployed again with the keys of this project.", "muted"));
	v->addWidget(okCancel(this, "Save and deploy"));
}

int ServerSettingsDialog::leaseDays() const { return m_lease->value(); }
int ServerSettingsDialog::maxReleases() const { return m_releases->value(); }
int ServerSettingsDialog::logMaxRows() const { return m_logRows->value(); }

// ---------------------------------------------------------------- DeleteServerDialog

DeleteServerDialog::DeleteServerDialog(const QString& instance, QWidget* parent)
	: QDialog(parent)
{
	setWindowTitle("Delete server");
	setMinimumWidth(520);
	m_typed = new QLineEdit;
	m_typed->setAccessibleName("Instance name");
	QDialogButtonBox* b = okCancel(this, "Delete server");
	b->button(QDialogButtonBox::Ok)->setEnabled(false);
	QVBoxLayout* v = new QVBoxLayout(this);
	v->setContentsMargins(18, 16, 18, 14);
	v->setSpacing(8);
	v->addWidget(label("Delete server", "h1"));
	v->addWidget(label("Deletes the Worker and the database " + instance + " from your Cloudflare account, with every license, machine and release on it. "
					   "This cannot be undone.", "crit"));
	v->addWidget(label("Local license records stay in the project and show as \"local only\"; the keys stay in the project. "
					   "A deployment with the same name can restore the licenses from the records.", "muted"));
	v->addWidget(label("Type the instance name to confirm: " + instance, "h2"));
	v->addWidget(m_typed);
	v->addWidget(b);
	connect(m_typed, &QLineEdit::textChanged, this, [b, instance](const QString& t) { b->button(QDialogButtonBox::Ok)->setEnabled(t.trimmed() == instance); });
}

#include "ChecksPage.h"

#include "CodeGen.h"
#include "PageUtil.h"
#include "ProjectOps.h"
#include "Session.h"

#include "LicenseManager.h"

#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QStyle>
#include <QVBoxLayout>

using namespace LicenseTool;
using PageUtil::label;

namespace
{
	struct ComponentInfo
	{
		const char* name;
		const char* tip;
	};
	// Order = bit number of HardwareId::Component.
	const ComponentInfo kComponents[9] = {
		{"Volume serial", "Serial number of the system drive. Changes if the drive is reformatted."},
		{"Machine GUID", "Windows installation GUID. Stable across app reinstalls, changes with an OS reinstall."},
		{"Computer name", "NetBIOS name. The user can rename the PC."},
		{"MAC address", "First physical network adapter. Weak: changes with adapters, docking stations and VPNs."},
		{"CPU info", "CPU vendor and feature signature. Not unique: shared by many PCs of the same model, use it as one factor among several."},
		{"BIOS info", "Baseboard and BIOS identifiers from the registry."},
		{"User name", "Current OS user. A second user on the PC gets another id."},
		{"System UUID", "SMBIOS firmware UUID. Survives OS reinstall and disk swaps; unavailable on boards that ship a placeholder UUID."},
		{"Disk serial", "Serial of the physical disk with the system volume. Changes if the disk is replaced; may be unavailable on virtual disks."}};

	const char* const kChangedTip = "Changed since the C++ code was generated: generate it again on the Code page.";

	// Orange marker (style sheet property) plus the tooltip note; the widget's own tooltip stays.
	void mark(QWidget* w, bool changed)
	{
		if (w->property("baseTip").isNull())
			w->setProperty("baseTip", w->toolTip());
		if (w->property("codeChanged").toBool() == changed)
			return;
		w->setProperty("codeChanged", changed);
		const QString base = w->property("baseTip").toString();
		w->setToolTip(changed ? (base.isEmpty() ? QString(kChangedTip) : base + "\n\n" + kChangedTip) : base);
		w->style()->unpolish(w);
		w->style()->polish(w);
	}

	QComboBox* choice(const QStringList& values, const QString& name)
	{
		QComboBox* c = new QComboBox;
		c->addItems(values);
		c->setAccessibleName(name);
		return c;
	}

	void select(QComboBox* c, const QString& value)
	{
		c->setCurrentIndex(qMax(0, c->findText(value)));
	}

	std::uint32_t readMask(QCheckBox* const (&boxes)[9])
	{
		std::uint32_t m = 0;
		for (int i = 0; i < 9; ++i)
			if (boxes[i]->isChecked())
				m |= 1u << i;
		return m;
	}

	void showMask(QCheckBox* const (&boxes)[9], std::uint32_t mask)
	{
		for (int i = 0; i < 9; ++i)
			boxes[i]->setChecked((mask >> i) & 1u);
	}

	int bits(std::uint32_t m)
	{
		int n = 0;
		for (; m; m &= m - 1)
			++n;
		return n;
	}

	QGridLayout* componentGrid(QCheckBox* (&boxes)[9], const QString& what)
	{
		QGridLayout* g = new QGridLayout;
		for (int i = 0; i < 9; ++i)
		{
			boxes[i] = new QCheckBox(kComponents[i].name);
			boxes[i]->setToolTip(kComponents[i].tip);
			boxes[i]->setAccessibleName(what + ": " + kComponents[i].name);
			g->addWidget(boxes[i], i / 3, i % 3);
		}
		return g;
	}
}

ChecksPage::ChecksPage(Session* session, QWidget* parent)
	: QFrame(parent), m_session(session)
{
	setObjectName("page");

	// 1. Integrity (always on)
	QGroupBox* integrity = new QGroupBox("Integrity");
	QVBoxLayout* il = new QVBoxLayout(integrity);
	for (const char* text : {"Signature of the license file or lease is verified", "Public keys and the server URL are stored encrypted in the generated header"})
	{
		QCheckBox* b = new QCheckBox(text);
		b->setChecked(true);
		b->setEnabled(false);
		il->addWidget(b);
	}
	il->addWidget(label("Not generated, to be added in your application: debugger and timing checks, code checksum, guard token, static linking of the library "
						"(see Hardening.md, sections 1 to 5 and 7 to 9).", "muted"));

	// 2. Time range
	QGroupBox* timeGroup = new QGroupBox("Time range");
	m_time = choice({"off", "optional", "required"}, "Time range");
	QVBoxLayout* tl = new QVBoxLayout(timeGroup);
	tl->addWidget(m_time);
	tl->addWidget(label("off: licenses have no dates; the issuing refuses them. optional: a license may have a start and an end. "
						"required: every license needs an end date; the generated code rejects one without. Online leases are always time-limited, whatever you choose.", "muted"));

	// 3. Hardware binding
	m_hardwareGroup = new QGroupBox("Hardware binding (offline licenses)");
	m_binding = choice({"off", "optional", "required"}, "Hardware binding");
	m_default = new QPushButton("Library default");
	m_default->setToolTip("The components HardwareId::Default uses: volume serial, machine GUID, CPU info, system UUID, disk serial.");
	m_salt = new QLineEdit;
	m_salt->setAccessibleName("Hardware salt");
	m_salt->setMaximumWidth(320);
	m_lockNote = label(QString(), "warn");
	QVBoxLayout* hl = new QVBoxLayout(m_hardwareGroup);
	hl->addWidget(m_binding);
	hl->addWidget(label("off: licenses are never bound. optional: a license may be bound to a PC (request code). required: every license must be bound; the generated code rejects one that is not.", "muted"));
	hl->addLayout(componentGrid(m_comp, "Hardware component"));
	QHBoxLayout* saltRow = new QHBoxLayout;
	saltRow->addWidget(label("Salt", nullptr, false));
	saltRow->addWidget(m_salt);
	saltRow->addWidget(m_default);
	saltRow->addStretch(1);
	hl->addLayout(saltRow);
	hl->addWidget(m_lockNote);

	// 4. Clock
	m_clockGroup = new QGroupBox("Clock");
	m_clock = new QCheckBox("Rollback check (state file)");
	m_clock->setToolTip("Remembers the latest time seen, so turning the clock back does not revive an expired license.");
	m_clockRegistry = new QCheckBox("Also in the registry");
	m_clockRegistry->setToolTip("A second store under HKEY_CURRENT_USER; deleting only the file does not reset the mark.");
	m_tpmClock = new QCheckBox("TPM clock anchor");
	m_tpmClock->setToolTip("Anchors the mark to the TPM 2.0 clock. Fails closed when the TPM becomes unreadable.");
	QVBoxLayout* cl = new QVBoxLayout(m_clockGroup);
	cl->addWidget(m_clock);
	cl->addWidget(m_clockRegistry);
	cl->addWidget(m_tpmClock);
	cl->addWidget(label("Only licenses with dates use the clock. The group applies when the time range is not off, or in online mode.", "muted"));

	// 5. TPM key
	m_tpmGroup = new QGroupBox("TPM key binding");
	m_tpmKey = choice({"off", "preferred", "required"}, "TPM key binding");
	QVBoxLayout* pl = new QVBoxLayout(m_tpmGroup);
	pl->addWidget(m_tpmKey);
	pl->addWidget(label("Adds to the hardware id: the application key is also wrapped for a non-exportable key of the customer's TPM. "
						"preferred: used when the request has a TPM key. required: PCs without a TPM 2.0 cannot be licensed. Only with hardware binding.", "muted"));

	// 6. Online identity
	m_onlineGroup = new QGroupBox("Online identity");
	m_sameOnline = new QCheckBox("Same as offline binding");
	m_onlineLockNote = label(QString(), "warn");
	QVBoxLayout* ol = new QVBoxLayout(m_onlineGroup);
	ol->addWidget(m_sameOnline);
	ol->addLayout(componentGrid(m_onlineComp, "Online component"));
	ol->addWidget(label("Leases are always time-limited and bound to this id. Seats are counted per id. Changing the components gives every machine a new id, so every machine uses a new seat.", "muted"));
	ol->addWidget(m_onlineLockNote);

	m_codeBanner = label("Settings changed since the C++ code was generated. Generate it again on the Code page (changed controls are orange).", "warn");
	m_codeBanner->setVisible(false);
	m_codeBanner->setProperty("testId", "checksCodeBanner");
	m_warnings = label(QString(), "warn");
	m_notMeeting = label(QString(), "crit");

	QWidget* body = new QWidget;
	QVBoxLayout* bl = new QVBoxLayout(body);
	bl->addWidget(integrity);
	bl->addWidget(timeGroup);
	bl->addWidget(m_hardwareGroup);
	bl->addWidget(m_clockGroup);
	bl->addWidget(m_tpmGroup);
	bl->addWidget(m_onlineGroup);
	bl->addWidget(m_warnings);
	bl->addWidget(m_notMeeting);
	bl->addStretch(1);
	QScrollArea* area = PageUtil::makeDetailArea();
	area->setWidget(body);

	QVBoxLayout* top = new QVBoxLayout(this);
	top->setContentsMargins(20, 16, 20, 16);
	top->addWidget(label("Checks", "h1", false));
	top->addWidget(label("Which opt-in checks the licenses of this project use. Without any, the library only verifies the signature. "
						 "The issuing follows these settings, and the Code page generates the matching application header.", "muted"));
	top->addWidget(m_codeBanner);
	top->addWidget(area, 1);

	// Stable names for the GUI tests (labels keep their style name in objectName, so they get a testId property).
	m_time->setObjectName("checksTime");
	m_binding->setObjectName("checksBinding");
	m_tpmKey->setObjectName("checksTpmKey");
	m_default->setObjectName("checksDefault");
	m_salt->setObjectName("checksSalt");
	m_clock->setObjectName("checksClock");
	m_clockRegistry->setObjectName("checksClockRegistry");
	m_tpmClock->setObjectName("checksTpmClock");
	m_sameOnline->setObjectName("checksSameOnline");
	m_hardwareGroup->setObjectName("checksHardwareGroup");
	m_clockGroup->setObjectName("checksClockGroup");
	m_tpmGroup->setObjectName("checksTpmGroup");
	m_onlineGroup->setObjectName("checksOnlineGroup");
	for (int i = 0; i < 9; ++i)
	{
		m_comp[i]->setObjectName(QString("checksComp%1").arg(i));
		m_onlineComp[i]->setObjectName(QString("checksOnlineComp%1").arg(i));
	}
	m_lockNote->setProperty("testId", "checksLockNote");
	m_onlineLockNote->setProperty("testId", "checksOnlineLockNote");
	m_warnings->setProperty("testId", "checksWarnings");
	m_notMeeting->setProperty("testId", "checksNotMeeting");

	for (QComboBox* c : {m_time, m_binding, m_tpmKey})
		connect(c, &QComboBox::currentTextChanged, this, &ChecksPage::apply);
	for (QCheckBox* b : {m_clock, m_clockRegistry, m_tpmClock, m_sameOnline})
		connect(b, &QCheckBox::toggled, this, &ChecksPage::apply);
	for (int i = 0; i < 9; ++i)
	{
		connect(m_comp[i], &QCheckBox::toggled, this, &ChecksPage::apply);
		connect(m_onlineComp[i], &QCheckBox::toggled, this, &ChecksPage::apply);
	}
	connect(m_salt, &QLineEdit::editingFinished, this, &ChecksPage::apply);
	connect(m_default, &QPushButton::clicked, this, [this]() {
		showMask(m_comp, LicenseManager::HardwareId::Default);
		apply();
	});
	connect(session, &Session::opened, this, &ChecksPage::refresh);
	connect(session, &Session::changed, this, &ChecksPage::refresh);
	connect(session, &Session::closed, this, &ChecksPage::refresh);
	refresh();
}

void ChecksPage::refresh()
{
	setEnabled(m_session->isOpen());
	if (!m_session->isOpen())
		return;
	const ProjectDocument& d = m_session->document();
	const CheckProfile& c = d.checks;
	m_updating = true;
	select(m_time, c.time);
	select(m_binding, c.binding);
	select(m_tpmKey, c.tpmKey);
	showMask(m_comp, static_cast<std::uint32_t>(d.hardwareComponents));
	if (!m_salt->hasFocus())
		m_salt->setText(d.hardwareSalt);
	m_clock->setChecked(c.clock);
	m_clockRegistry->setChecked(c.clockRegistry);
	m_tpmClock->setChecked(c.tpmClock);
	m_sameOnline->setChecked(c.onlineComponents == 0);
	showMask(m_onlineComp, static_cast<std::uint32_t>(c.onlineComponents != 0 ? c.onlineComponents : d.hardwareComponents));

	const bool locked = hardwareSettingsLocked(d);
	const bool onlineLocked = onlineComponentsLocked(d);
	const bool binding = c.binding != "off";
	for (QCheckBox* b : m_comp)
		b->setEnabled(!locked);
	m_salt->setEnabled(!locked);
	m_default->setEnabled(!locked);
	m_lockNote->setVisible(locked);
	m_lockNote->setText("The components and the salt are fixed: an issued offline license is bound to the hardware id they produce. Changing them would give every customer a new id.");
	m_tpmKey->setEnabled(binding);
	m_clockGroup->setEnabled(c.time != "off" || d.onlineMode);
	m_clockRegistry->setEnabled(c.clock);
	m_tpmClock->setEnabled(c.clock);
	m_onlineGroup->setVisible(d.onlineMode);
	m_sameOnline->setEnabled(!onlineLocked);
	for (QCheckBox* b : m_onlineComp)
		b->setEnabled(!onlineLocked && c.onlineComponents != 0);
	m_onlineLockNote->setVisible(onlineLocked);
	m_onlineLockNote->setText("The online identity is fixed: online licenses exist, and their seats are counted per id.");

	QStringList warn;
	if (binding && bits(static_cast<std::uint32_t>(d.hardwareComponents)) < 2)
		warn << (d.hardwareComponents == 0 ? "No hardware component is selected: licenses cannot be bound."
										  : "Fewer than two components: one change (or one shared value) breaks the binding. Select at least two.");
	if (d.hardwareComponents & (1 << 3))
		warn << "The MAC address is weak: it changes with network adapters, docking stations and VPNs.";
	if (c.tpmKey != "off")
		warn << "TPM key: it is lost after a TPM clear, an OS reinstall or a new Windows profile (the license must be issued again). Each decryption takes 50 to 500 ms. "
				"Keys are not attested, so the TPM key adds to the hardware id but does not replace it." +
				QString(c.tpmKey == "required" ? " With required, PCs without a TPM 2.0 cannot be licensed." : "");
	if (c.tpmClock)
		warn << "TPM clock: when the TPM becomes unreadable (service stopped, TPM cleared) the check fails closed and the license stops working.";
	if (d.onlineMode && d.checks.onlineComponents != 0 && d.hardwareComponents != d.checks.onlineComponents)
		warn << "The online identity differs from the offline binding.";
	m_warnings->setVisible(!warn.isEmpty());
	m_warnings->setText(warn.join("\n"));

	const int notMeeting = countNotMeetingProfile(d, c);
	m_notMeeting->setVisible(notMeeting > 0);
	m_notMeeting->setText(QString("%1 issued license%2 do%3 not meet this and will be rejected by a newly built app.")
							  .arg(notMeeting).arg(notMeeting == 1 ? "" : "s").arg(notMeeting == 1 ? "es" : ""));
	m_updating = false;
	markChanges();
}

void ChecksPage::markChanges()
{
	const ProjectDocument& d = m_session->document();
	const QJsonObject& s = d.codeSettings;
	const bool have = !d.codeHash.isEmpty();   // no snapshot: nothing is marked
	const CheckProfile& c = d.checks;
	bool any = false;
	auto flag = [&](QWidget* w, bool differs) {
		differs = have && differs;
		mark(w, differs);
		any = any || differs;
	};
	flag(m_time, c.time != s["time"].toString());
	flag(m_binding, c.binding != s["binding"].toString());
	flag(m_tpmKey, c.tpmKey != s["tpmKey"].toString());
	flag(m_clock, c.clock != s["clock"].toBool());
	flag(m_clockRegistry, c.clockRegistry != s["clockRegistry"].toBool());
	flag(m_tpmClock, c.tpmClock != s["tpmClock"].toBool());
	flag(m_salt, d.hardwareSalt != s["hardwareSalt"].toString());
	const int oldOffline = s["hardwareComponents"].toInt(), oldOnlineRaw = s["onlineComponents"].toInt();
	const int oldOnline = oldOnlineRaw != 0 ? oldOnlineRaw : oldOffline;
	const int nowOnline = c.onlineComponents != 0 ? c.onlineComponents : d.hardwareComponents;
	for (int i = 0; i < 9; ++i)
	{
		flag(m_comp[i], ((d.hardwareComponents ^ oldOffline) >> i) & 1);
		flag(m_onlineComp[i], d.onlineMode && (((nowOnline ^ oldOnline) >> i) & 1));
	}
	flag(m_sameOnline, d.onlineMode && ((c.onlineComponents == 0) != (oldOnlineRaw == 0)));
	// online mode itself is not edited here, but the generated code depends on it
	any = any || (have && d.onlineMode != s["onlineMode"].toBool());
	m_codeBanner->setVisible(any);
}

void ChecksPage::apply()
{
	if (m_updating || !m_session->isOpen())
		return;
	ProjectDocument& d = m_session->document();
	CheckProfile c = d.checks;
	c.time = m_time->currentText();
	c.binding = m_binding->currentText();
	c.tpmKey = c.binding == "off" ? QString("off") : m_tpmKey->currentText();
	c.clock = m_clock->isChecked();
	c.clockRegistry = c.clock && m_clockRegistry->isChecked();
	c.tpmClock = c.clock && m_tpmClock->isChecked();
	int components = d.hardwareComponents;
	QString salt = d.hardwareSalt;
	if (!hardwareSettingsLocked(d))
	{
		components = static_cast<int>(readMask(m_comp));
		salt = m_salt->text().trimmed();
	}
	if (!onlineComponentsLocked(d))
		c.onlineComponents = m_sameOnline->isChecked() ? 0 : static_cast<int>(readMask(m_onlineComp));
	// An explicit mask equal to the offline one is kept: only the "same" box stores 0.
	const bool changed = c.time != d.checks.time || c.binding != d.checks.binding || c.tpmKey != d.checks.tpmKey || c.clock != d.checks.clock ||
						 c.clockRegistry != d.checks.clockRegistry || c.tpmClock != d.checks.tpmClock || c.onlineComponents != d.checks.onlineComponents ||
						 components != d.hardwareComponents || salt != d.hardwareSalt;
	if (!changed)
	{
		refresh();   // puts back what coupling reverted
		return;
	}
	d.checks = c;
	d.hardwareComponents = components;
	d.hardwareSalt = salt;
	m_session->markChanged();   // also refreshes the page
}

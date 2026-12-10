#pragma once

#include "TST_GuiSupport.h"
#include "ChecksPage.h"

/*
    GUI tests of the Checks page (LM-33 / LM-35): every control changes the document, the lock rule,
    the dependencies between the controls, and the warnings. Synthetic input, windows kept off-screen (main.cpp).
*/

class TST_GuiChecks : public UnitTest::Test
{
	TEST_CLASS(TST_GuiChecks)
public:
	TST_GuiChecks()
		: Test("TST_GuiChecks")
	{
		ADD_TEST(TST_GuiChecks::controlsChangeTheDocument);
		ADD_TEST(TST_GuiChecks::lockRuleDisablesTheHardwareControls);
		ADD_TEST(TST_GuiChecks::onlineMaskLock);
		ADD_TEST(TST_GuiChecks::tpmKeyNeedsBinding);
		ADD_TEST(TST_GuiChecks::clockGroupDependencies);
		ADD_TEST(TST_GuiChecks::warnings);
		ADD_TEST(TST_GuiChecks::notMeetingCount);
	}

private:
	using Doc = GuiTest::Doc;
	template<class T> static T* get(QWidget& root, const QString& id) { return GuiTest::get<T>(&root, id); }

	// An unbound, undated license: locks nothing but fails a required time or binding rule.
	static void issueUnbound(GuiTest::Project& p)
	{
		LicenseTool::IssueResult r = LicenseTool::issueOfflineLicense(p.doc(), LicenseTool::OfflineIssue());
		p.session.markChanged();
		(void)r;
	}

	TEST_FUNCTION(controlsChangeTheDocument)
	{
		TEST_START;
		using namespace GuiTest;
		Project p(baseDoc(false));
		TEST_ASSERT(p.ok);
		ChecksPage page(&p.session);
		TEST_ASSERT(present(page));
		TEST_ASSERT(!p.session.isDirty());

		TEST_ASSERT(G::selectComboText(get<QComboBox>(page, "checksTime"), "required"));
		TEST_ASSERT(p.doc().checks.time == "required" && p.session.isDirty());
		TEST_ASSERT(G::selectComboText(get<QComboBox>(page, "checksTime"), "off"));
		TEST_ASSERT(p.doc().checks.time == "off");
		TEST_ASSERT(G::selectComboText(get<QComboBox>(page, "checksTime"), "optional"));
		TEST_ASSERT(p.doc().checks.time == "optional");

		TEST_ASSERT(G::selectComboText(get<QComboBox>(page, "checksBinding"), "required"));
		TEST_ASSERT(p.doc().checks.binding == "required");
		TEST_ASSERT(G::selectComboText(get<QComboBox>(page, "checksTpmKey"), "preferred"));
		TEST_ASSERT(p.doc().checks.tpmKey == "preferred");

		// clock: on by default
		TEST_ASSERT(p.doc().checks.clock && get<QCheckBox>(page, "checksClock")->isChecked());
		TEST_ASSERT(G::setChecked(get<QCheckBox>(page, "checksClockRegistry"), true));
		TEST_ASSERT(p.doc().checks.clockRegistry);
		TEST_ASSERT(G::setChecked(get<QCheckBox>(page, "checksTpmClock"), true));
		TEST_ASSERT(p.doc().checks.tpmClock);
		TEST_ASSERT(G::setChecked(get<QCheckBox>(page, "checksClock"), false));
		TEST_ASSERT(!p.doc().checks.clock && !p.doc().checks.clockRegistry && !p.doc().checks.tpmClock);

		// one component box per bit
		TEST_ASSERT(p.doc().hardwareComponents == (HW::VolumeSerial | HW::MachineGuid));
		TEST_ASSERT(G::setChecked(get<QCheckBox>(page, "checksComp2"), true));
		TEST_ASSERT(p.doc().hardwareComponents == (HW::VolumeSerial | HW::MachineGuid | HW::ComputerName));
		TEST_ASSERT(G::setChecked(get<QCheckBox>(page, "checksComp0"), false));
		TEST_ASSERT(p.doc().hardwareComponents == (HW::MachineGuid | HW::ComputerName));

		// "Library default" selects exactly HardwareId::Default
		TEST_ASSERT(G::click(get<QPushButton>(page, "checksDefault")));
		TEST_ASSERT(p.doc().hardwareComponents == static_cast<int>(HW::Default));
		for (int i = 0; i < 9; ++i)
			TEST_ASSERT(get<QCheckBox>(page, QString("checksComp%1").arg(i))->isChecked() == (((HW::Default >> i) & 1u) != 0));

		// salt: committed with Enter, trimmed
		QLineEdit* salt = get<QLineEdit>(page, "checksSalt");
		TEST_ASSERT(salt->text() == "gui-test");
		TEST_ASSERT(G::clearAndType(salt, "  new-salt "));
		TEST_ASSERT(G::keyClick(salt, Qt::Key_Return));
		TEST_ASSERT(p.doc().hardwareSalt == "new-salt");
	}

	TEST_FUNCTION(lockRuleDisablesTheHardwareControls)
	{
		TEST_START;
		using namespace GuiTest;
		Project p(baseDoc(false));
		TEST_ASSERT(p.ok);
		ChecksPage page(&p.session);
		TEST_ASSERT(present(page));
		// before the first bound license everything is editable and no note shows
		TEST_ASSERT(get<QCheckBox>(page, "checksComp0")->isEnabled() && get<QLineEdit>(page, "checksSalt")->isEnabled());
		TEST_ASSERT(!shown(get<QLabel>(page, "checksLockNote")));

		LicenseTool::OfflineIssue is;
		is.bind = true;
		is.requestText = request(p.doc());
		TEST_ASSERT(LicenseTool::issueOfflineLicense(p.doc(), is).ok);
		p.session.markChanged();

		TEST_ASSERT(LicenseTool::hardwareSettingsLocked(p.doc()));
		for (int i = 0; i < 9; ++i)
			TEST_ASSERT(!get<QCheckBox>(page, QString("checksComp%1").arg(i))->isEnabled());
		TEST_ASSERT(!get<QLineEdit>(page, "checksSalt")->isEnabled());
		TEST_ASSERT(!get<QPushButton>(page, "checksDefault")->isEnabled());
		TEST_ASSERT(shown(get<QLabel>(page, "checksLockNote")) && text(&page, "checksLockNote").contains("are fixed"));

		// the disabled controls refuse input, the document keeps its components and salt
		const int comps = p.doc().hardwareComponents;
		TEST_ASSERT(!G::setChecked(get<QCheckBox>(page, "checksComp2"), true));
		TEST_ASSERT(!G::click(get<QPushButton>(page, "checksDefault")));
		TEST_ASSERT(!G::clearAndType(get<QLineEdit>(page, "checksSalt"), "other"));
		TEST_ASSERT(p.doc().hardwareComponents == comps && p.doc().hardwareSalt == "gui-test");
		// the rest of the page stays editable
		TEST_ASSERT(G::selectComboText(get<QComboBox>(page, "checksTime"), "required"));
		TEST_ASSERT(p.doc().hardwareComponents == comps);
	}

	TEST_FUNCTION(onlineMaskLock)
	{
		TEST_START;
		using namespace GuiTest;
		Project p(baseDoc(true));
		TEST_ASSERT(p.ok);
		ChecksPage page(&p.session);
		TEST_ASSERT(present(page));
		TEST_ASSERT(shown(byId(&page, "checksOnlineGroup")));
		QCheckBox* same = get<QCheckBox>(page, "checksSameOnline");
		TEST_ASSERT(same->isChecked() && same->isEnabled());
		TEST_ASSERT(!get<QCheckBox>(page, "checksOnlineComp0")->isEnabled());   // follows the offline mask
		// KNOWN TOOL BUG (reported with LM-35): unticking "Same as offline binding" has no effect. apply() reads the
		// still disabled online boxes (= the offline mask), stores "same" again and refresh() ticks the box back, so
		// the online mask can never be edited in the window. This pins today's behaviour; when it is fixed, change
		// the next line to expect true and drop the document edit below.
		TEST_ASSERT(!G::setChecked(same, false) && same->isChecked());
		p.doc().checks.onlineComponents = HW::VolumeSerial | HW::MachineGuid | HW::ComputerName;   // what the page cannot do yet
		p.session.markChanged();
		TEST_ASSERT(!same->isChecked() && get<QCheckBox>(page, "checksOnlineComp0")->isEnabled());
		TEST_ASSERT(G::setChecked(get<QCheckBox>(page, "checksOnlineComp2"), false));
		TEST_ASSERT(p.doc().checks.onlineComponents == 0);   // equal to the offline mask: stored as "same"
		p.doc().checks.onlineComponents = HW::VolumeSerial | HW::MachineGuid | HW::ComputerName;
		p.session.markChanged();
		TEST_ASSERT(G::setChecked(get<QCheckBox>(page, "checksOnlineComp4"), true));
		TEST_ASSERT(G::setChecked(get<QCheckBox>(page, "checksOnlineComp2"), false));
		TEST_ASSERT(p.doc().checks.onlineComponents == (HW::VolumeSerial | HW::MachineGuid | HW::CpuInfo));
		TEST_ASSERT(text(&page, "checksWarnings").contains("online identity differs"));

		LicenseTool::LicenseRecord online;
		online.hash = QString(64, 'c');
		online.kind = "online";
		p.doc().licenses.append(online);
		p.session.markChanged();
		TEST_ASSERT(LicenseTool::onlineComponentsLocked(p.doc()));
		TEST_ASSERT(!same->isEnabled());
		for (int i = 0; i < 9; ++i)
			TEST_ASSERT(!get<QCheckBox>(page, QString("checksOnlineComp%1").arg(i))->isEnabled());
		TEST_ASSERT(shown(get<QLabel>(page, "checksOnlineLockNote")));
		const int mask = p.doc().checks.onlineComponents;
		TEST_ASSERT(!G::setChecked(get<QCheckBox>(page, "checksOnlineComp5"), true));
		TEST_ASSERT(!G::setChecked(same, true));
		TEST_ASSERT(p.doc().checks.onlineComponents == mask);
		// the offline mask is not locked by an online license
		TEST_ASSERT(get<QCheckBox>(page, "checksComp0")->isEnabled());
	}

	TEST_FUNCTION(tpmKeyNeedsBinding)
	{
		TEST_START;
		using namespace GuiTest;
		Project p(baseDoc(false));
		TEST_ASSERT(p.ok);
		ChecksPage page(&p.session);
		TEST_ASSERT(present(page));
		QComboBox* tpm = get<QComboBox>(page, "checksTpmKey");
		QComboBox* binding = get<QComboBox>(page, "checksBinding");
		TEST_ASSERT(tpm->isEnabled());
		TEST_ASSERT(G::selectComboText(tpm, "required"));
		TEST_ASSERT(p.doc().checks.tpmKey == "required");
		TEST_ASSERT(text(&page, "checksWarnings").contains("TPM key"));

		TEST_ASSERT(G::selectComboText(binding, "off"));
		TEST_ASSERT(!tpm->isEnabled());
		TEST_ASSERT(p.doc().checks.tpmKey == "off" && tpm->currentText() == "off");   // forced back
		TEST_ASSERT(!G::selectComboText(tpm, "preferred"));   // refused while disabled
		TEST_ASSERT(p.doc().checks.tpmKey == "off");

		TEST_ASSERT(G::selectComboText(binding, "optional"));
		TEST_ASSERT(tpm->isEnabled() && tpm->currentText() == "off");
		TEST_ASSERT(G::selectComboText(tpm, "preferred"));
		TEST_ASSERT(p.doc().checks.tpmKey == "preferred");
	}

	TEST_FUNCTION(clockGroupDependencies)
	{
		TEST_START;
		using namespace GuiTest;
		{
			Project p(baseDoc(false));   // offline only
			TEST_ASSERT(p.ok);
			ChecksPage page(&p.session);
			TEST_ASSERT(present(page));
			QCheckBox* clock = get<QCheckBox>(page, "checksClock");
			QCheckBox* reg = get<QCheckBox>(page, "checksClockRegistry");
			QCheckBox* tpmClock = get<QCheckBox>(page, "checksTpmClock");
			TEST_ASSERT(byId(&page, "checksClockGroup")->isEnabled() && clock->isEnabled() && reg->isEnabled() && tpmClock->isEnabled());

			// no dates at all: the clock is not used
			TEST_ASSERT(G::selectComboText(get<QComboBox>(page, "checksTime"), "off"));
			TEST_ASSERT(!byId(&page, "checksClockGroup")->isEnabled() && !clock->isEnabled());
			TEST_ASSERT(!G::setChecked(clock, false));
			TEST_ASSERT(p.doc().checks.clock);
			TEST_ASSERT(G::selectComboText(get<QComboBox>(page, "checksTime"), "required"));
			TEST_ASSERT(byId(&page, "checksClockGroup")->isEnabled());

			// registry and TPM clock follow the rollback check
			TEST_ASSERT(G::setChecked(reg, true));
			TEST_ASSERT(G::setChecked(tpmClock, true));
			TEST_ASSERT(p.doc().checks.clockRegistry && p.doc().checks.tpmClock);
			TEST_ASSERT(G::setChecked(clock, false));
			TEST_ASSERT(!reg->isEnabled() && !tpmClock->isEnabled());
			TEST_ASSERT(!reg->isChecked() && !tpmClock->isChecked());
			TEST_ASSERT(!G::setChecked(reg, true));
			TEST_ASSERT(!p.doc().checks.clockRegistry);
			TEST_ASSERT(text(&page, "checksWarnings").isEmpty() || !text(&page, "checksWarnings").contains("TPM clock"));
			TEST_ASSERT(G::setChecked(clock, true));
			TEST_ASSERT(reg->isEnabled() && tpmClock->isEnabled());
			TEST_ASSERT(G::setChecked(tpmClock, true));
			TEST_ASSERT(text(&page, "checksWarnings").contains("TPM clock"));
		}
		{
			Project p(baseDoc(true));   // online mode: leases always have a time, so time off keeps the group
			TEST_ASSERT(p.ok);
			ChecksPage page(&p.session);
			TEST_ASSERT(present(page));
			TEST_ASSERT(G::selectComboText(get<QComboBox>(page, "checksTime"), "off"));
			TEST_ASSERT(byId(&page, "checksClockGroup")->isEnabled() && get<QCheckBox>(page, "checksClock")->isEnabled());
		}
	}

	TEST_FUNCTION(warnings)
	{
		TEST_START;
		using namespace GuiTest;
		Project p(baseDoc(false));   // two components, binding optional
		TEST_ASSERT(p.ok);
		ChecksPage page(&p.session);
		TEST_ASSERT(present(page));
		QLabel* warn = get<QLabel>(page, "checksWarnings");
		TEST_ASSERT(!shown(warn));

		// MAC address
		TEST_ASSERT(G::setChecked(get<QCheckBox>(page, "checksComp3"), true));
		TEST_ASSERT(shown(warn) && warn->text().contains("MAC address is weak"));
		TEST_ASSERT(G::setChecked(get<QCheckBox>(page, "checksComp3"), false));
		TEST_ASSERT(!shown(warn));

		// fewer than two components
		TEST_ASSERT(G::setChecked(get<QCheckBox>(page, "checksComp1"), false));
		TEST_ASSERT(shown(warn) && warn->text().contains("Fewer than two components"));
		TEST_ASSERT(G::setChecked(get<QCheckBox>(page, "checksComp0"), false));
		TEST_ASSERT(shown(warn) && warn->text().contains("No hardware component is selected"));
		// without binding the count does not matter
		TEST_ASSERT(G::selectComboText(get<QComboBox>(page, "checksBinding"), "off"));
		TEST_ASSERT(!shown(warn));
		TEST_ASSERT(G::selectComboText(get<QComboBox>(page, "checksBinding"), "required"));
		TEST_ASSERT(shown(warn) && warn->text().contains("No hardware component"));
		TEST_ASSERT(G::setChecked(get<QCheckBox>(page, "checksComp0"), true));
		TEST_ASSERT(G::setChecked(get<QCheckBox>(page, "checksComp1"), true));
		TEST_ASSERT(!shown(warn));
	}

	TEST_FUNCTION(notMeetingCount)
	{
		TEST_START;
		using namespace GuiTest;
		Project p(baseDoc(false));
		TEST_ASSERT(p.ok);
		ChecksPage page(&p.session);
		TEST_ASSERT(present(page));
		QLabel* crit = get<QLabel>(page, "checksNotMeeting");
		TEST_ASSERT(!shown(crit));
		issueUnbound(p);
		TEST_ASSERT(p.doc().licenses.size() == 1);
		TEST_ASSERT(!shown(crit));   // optional rules: it meets them

		TEST_ASSERT(G::selectComboText(get<QComboBox>(page, "checksTime"), "required"));
		TEST_ASSERT(shown(crit) && crit->text().startsWith("1 issued license does not meet"));
		TEST_ASSERT(G::selectComboText(get<QComboBox>(page, "checksTime"), "optional"));
		TEST_ASSERT(!shown(crit));
		issueUnbound(p);   // (a required end date would refuse this one)
		TEST_ASSERT(p.doc().licenses.size() == 2);
		TEST_ASSERT(G::selectComboText(get<QComboBox>(page, "checksTime"), "required"));
		TEST_ASSERT(shown(crit) && crit->text().startsWith("2 issued licenses do not meet"));
		TEST_ASSERT(G::selectComboText(get<QComboBox>(page, "checksTime"), "optional"));
		TEST_ASSERT(!shown(crit));
		TEST_ASSERT(G::selectComboText(get<QComboBox>(page, "checksBinding"), "required"));
		TEST_ASSERT(shown(crit) && crit->text().startsWith("2 issued licenses do not meet"));
		TEST_ASSERT(G::selectComboText(get<QComboBox>(page, "checksBinding"), "off"));
		TEST_ASSERT(!shown(crit));
	}
};

TEST_INSTANTIATE(TST_GuiChecks);

#pragma once

#include "TST_GuiSupport.h"
#include "LicenseDialogs.h"
#include "OnlineDialogs.h"

#include <QDateTime>
#include <QDialogButtonBox>
#include <QRadioButton>
#include <QRegularExpression>
#include <QSpinBox>
#include <QTableWidget>

/*
    GUI tests of the "New license" dialog per check profile (LM-33 / LM-35): which controls the profile hides,
    the request code feedback, and what a template fills in per kind. The dialog is shown, not exec()'d.
*/

class TST_GuiNewLicense : public UnitTest::Test
{
	TEST_CLASS(TST_GuiNewLicense)
public:
	TST_GuiNewLicense()
		: Test("TST_GuiNewLicense")
	{
		ADD_TEST(TST_GuiNewLicense::bindingOptional);
		ADD_TEST(TST_GuiNewLicense::bindingOff);
		ADD_TEST(TST_GuiNewLicense::bindingRequired);
		ADD_TEST(TST_GuiNewLicense::tpmKeyRequiredHidesUnbound);
		ADD_TEST(TST_GuiNewLicense::requestCodeFeedback);
		ADD_TEST(TST_GuiNewLicense::timeOffHidesDatesForOfflineOnly);
		ADD_TEST(TST_GuiNewLicense::timeRequiredHint);
		ADD_TEST(TST_GuiNewLicense::quickEndButtons);
		ADD_TEST(TST_GuiNewLicense::templateAppliedPerKind);
		ADD_TEST(TST_GuiNewLicense::templateWithTimeOff);
		ADD_TEST(TST_GuiNewLicense::issueCollectsTheInput);
		ADD_TEST(TST_GuiNewLicense::valuesEditorStoresEnabledOnly);
		ADD_TEST(TST_GuiNewLicense::deliveryTextDialog);
		ADD_TEST(TST_GuiNewLicense::pcCheckboxSwapsWidgets);
		ADD_TEST(TST_GuiNewLicense::pcCheckboxOnline);
		ADD_TEST(TST_GuiNewLicense::pcLineImport);
		ADD_TEST(TST_GuiNewLicense::pcAddDisabledAt250);
		ADD_TEST(TST_GuiNewLicense::pcIssueThroughDialog);
		ADD_TEST(TST_GuiNewLicense::pcReissueWarning);
	}

private:
	using Doc = GuiTest::Doc;

	template<class T> static T* get(QWidget& root, const QString& id) { return GuiTest::get<T>(&root, id); }
	static QPushButton* ok(QWidget& dlg) { return get<QDialogButtonBox>(dlg, "newButtons")->button(QDialogButtonBox::Ok); }
	static bool shown(QWidget& dlg, const QString& id) { return GuiTest::shown(GuiTest::byId(&dlg, id)); }

	static LicenseTool::Template tpl(const char* name, const char* kind, int seats, int days)
	{
		LicenseTool::Template t;
		t.name = name;
		t.kind = kind;
		t.seats = seats;
		t.validDays = days;
		return t;
	}

	static QString pcCode(const Doc& d, const char* pc)
	{
		return QString::fromStdString(GuiTest::HW::makeLicenseRequest(static_cast<std::uint32_t>(d.hardwareComponents), d.hardwareSalt.toStdString() + "-" + pc));
	}
	static std::string pcHw(const Doc& d, const char* pc)
	{
		return GuiTest::HW::generate(static_cast<std::uint32_t>(d.hardwareComponents), d.hardwareSalt.toStdString() + "-" + pc);
	}

	TEST_FUNCTION(bindingOptional)
	{
		TEST_START;
		using namespace GuiTest;
		Doc d = baseDoc(false);
		NewLicenseDialog dlg(d, QString(), QString());
		TEST_ASSERT(present(dlg));
		TEST_ASSERT(shown(dlg, "newBind") && shown(dlg, "newUnbound") && shown(dlg, "newRequest"));
		TEST_ASSERT(get<QRadioButton>(dlg, "newBind")->isChecked());
		TEST_ASSERT(!ok(dlg)->isEnabled());   // bound, but no request code yet
		TEST_ASSERT(!shown(dlg, "newUnboundWarning"));
		TEST_ASSERT(!shown(dlg, "newKind"));   // one kind only: no choice

		TEST_ASSERT(G::click(get<QRadioButton>(dlg, "newUnbound")));
		TEST_ASSERT(!shown(dlg, "newRequest"));
		TEST_ASSERT(shown(dlg, "newUnboundWarning") && text(&dlg, "newUnboundWarning").contains("cannot be revoked"));
		TEST_ASSERT(ok(dlg)->isEnabled());
		TEST_ASSERT(!dlg.issue().bind && dlg.issue().requestText.isEmpty());
		TEST_ASSERT(G::click(get<QRadioButton>(dlg, "newBind")));
		TEST_ASSERT(shown(dlg, "newRequest") && !ok(dlg)->isEnabled() && !shown(dlg, "newUnboundWarning"));
	}

	TEST_FUNCTION(bindingOff)
	{
		TEST_START;
		using namespace GuiTest;
		Doc d = baseDoc(false);
		d.checks.binding = "off";
		NewLicenseDialog dlg(d, QString(), QString());
		TEST_ASSERT(present(dlg));
		// the bind choice is gone, the license is never bound, and nothing warns about it
		TEST_ASSERT(!shown(dlg, "newBind") && !get<QRadioButton>(dlg, "newBind")->isEnabled());
		TEST_ASSERT(!shown(dlg, "newRequest") && !shown(dlg, "newUnboundWarning"));
		TEST_ASSERT(get<QRadioButton>(dlg, "newUnbound")->isChecked() && !get<QRadioButton>(dlg, "newUnbound")->isEnabled());
		TEST_ASSERT(!shown(dlg, "newUnbound"));   // no lone radio button that cannot be clicked: a text explains instead
		TEST_ASSERT(!shown(dlg, "newBindPcs"));
		TEST_ASSERT(text(&dlg, "newRequestInfo").contains("Checks page"));
		TEST_ASSERT(ok(dlg)->isEnabled());
		TEST_ASSERT(!G::click(get<QRadioButton>(dlg, "newBind")));   // hidden: refuses input
		TEST_ASSERT(!dlg.issue().bind);
	}

	TEST_FUNCTION(bindingRequired)
	{
		TEST_START;
		using namespace GuiTest;
		Doc d = baseDoc(false);
		d.checks.binding = "required";
		NewLicenseDialog dlg(d, QString(), QString());
		TEST_ASSERT(present(dlg));
		TEST_ASSERT(!shown(dlg, "newBind") && get<QRadioButton>(dlg, "newBind")->isChecked());   // forced: no lone radio button
		TEST_ASSERT(!shown(dlg, "newUnbound") && !get<QRadioButton>(dlg, "newUnbound")->isEnabled());
		TEST_ASSERT(!G::click(get<QRadioButton>(dlg, "newUnbound")));
		TEST_ASSERT(shown(dlg, "newRequest") && !ok(dlg)->isEnabled());
		TEST_ASSERT(dlg.issue().bind);
	}

	TEST_FUNCTION(tpmKeyRequiredHidesUnbound)
	{
		TEST_START;
		using namespace GuiTest;
		Doc d = baseDoc(false);
		d.checks.binding = "optional";
		d.checks.tpmKey = "required";   // a TPM key only exists for a bound license
		NewLicenseDialog dlg(d, QString(), QString());
		TEST_ASSERT(present(dlg));
		TEST_ASSERT(!shown(dlg, "newBind") && !shown(dlg, "newUnbound") && shown(dlg, "newRequest"));
		TEST_ASSERT(!G::click(get<QRadioButton>(dlg, "newUnbound")));
		TEST_ASSERT(get<QRadioButton>(dlg, "newBind")->isChecked());
		// "preferred" keeps the choice
		d.checks.tpmKey = "preferred";
		NewLicenseDialog dlg2(d, QString(), QString());
		TEST_ASSERT(present(dlg2));
		TEST_ASSERT(shown(dlg2, "newUnbound"));
	}

	TEST_FUNCTION(requestCodeFeedback)
	{
		TEST_START;
		using namespace GuiTest;
		Doc d = baseDoc(false);
		NewLicenseDialog dlg(d, QString(), QString());
		TEST_ASSERT(present(dlg));
		QPlainTextEdit* req = get<QPlainTextEdit>(dlg, "newRequest");
		const QString code = request(d);
		TEST_ASSERT(code.startsWith("LMREQ"));

		TEST_ASSERT(G::type(req, code));
		TEST_ASSERT(req->toPlainText() == code);
		TEST_ASSERT(ok(dlg)->isEnabled());
		TEST_ASSERT(text(&dlg, "newRequestInfo").startsWith("Bound to hardware id"));
		TEST_ASSERT(dlg.issue().bind && dlg.issue().requestText == code);

		// one changed character: the checksum catches the typo, nothing can be issued
		QString typo = code;
		typo[12] = typo[12] == 'A' ? 'B' : 'A';
		req->clear();
		TEST_ASSERT(G::type(req, typo));
		TEST_ASSERT(!ok(dlg)->isEnabled());
		TEST_ASSERT(text(&dlg, "newRequestInfo").contains("typo"));
		TEST_ASSERT(GuiTest::byId(&dlg, "newRequestInfo")->objectName() == "crit");

		req->clear();
		TEST_ASSERT(G::type(req, "LMREQ1:not-a-code"));
		TEST_ASSERT(!ok(dlg)->isEnabled() && text(&dlg, "newRequestInfo").startsWith("Invalid"));
		req->clear();
		TEST_ASSERT(G::type(req, "   "));
		TEST_ASSERT(!ok(dlg)->isEnabled() && text(&dlg, "newRequestInfo").startsWith("Only spaces"));
		// a bare hardware id is accepted, without a wrapped key
		req->clear();
		TEST_ASSERT(G::type(req, QString::fromStdString(GuiTest::HW::generate(static_cast<std::uint32_t>(d.hardwareComponents), d.hardwareSalt.toStdString()))));
		TEST_ASSERT(ok(dlg)->isEnabled() && text(&dlg, "newRequestInfo").contains("no wrapped key"));
	}

	TEST_FUNCTION(timeOffHidesDatesForOfflineOnly)
	{
		TEST_START;
		using namespace GuiTest;
		Doc d = baseDoc(true);
		d.checks.time = "off";
		NewLicenseDialog dlg(d, QString(), QString());
		TEST_ASSERT(present(dlg));
		QComboBox* kind = get<QComboBox>(dlg, "newKind");
		TEST_ASSERT(shown(dlg, "newKind") && kind->count() == 2);
		TEST_ASSERT(!dlg.isOnline());
		// offline: no dates
		for (const char* id : {"newFrom", "newUntil", "newFromLabel", "newUntilLabel"})
			TEST_ASSERT_M(!shown(dlg, id), id);
		TEST_ASSERT(!get<QLineEdit>(dlg, "newFrom")->isEnabled() && !get<QLineEdit>(dlg, "newUntil")->isEnabled());
		TEST_ASSERT(!G::type(get<QLineEdit>(dlg, "newUntil"), "2999-01-01"));
		TEST_ASSERT(shown(dlg, "newName") && !shown(dlg, "newSeats"));

		// online: a lease is always time-limited, the dates stay
		TEST_ASSERT(G::selectComboText(kind, "Online (server)"));
		TEST_ASSERT(dlg.isOnline());
		for (const char* id : {"newFrom", "newUntil", "newFromLabel", "newUntilLabel", "newSeats"})
			TEST_ASSERT_M(shown(dlg, id), id);
		TEST_ASSERT(get<QLineEdit>(dlg, "newFrom")->isEnabled() && get<QLineEdit>(dlg, "newUntil")->isEnabled());
		TEST_ASSERT(!shown(dlg, "newName") && !shown(dlg, "newOfflineOnly"));
		TEST_ASSERT(G::clearAndType(get<QLineEdit>(dlg, "newUntil"), "2999-01-01"));
		TEST_ASSERT(dlg.onlineIssue().validUntil == "2999-01-01");

		// and back
		TEST_ASSERT(G::selectComboText(kind, "Offline (license file)"));
		TEST_ASSERT(!shown(dlg, "newUntil") && !shown(dlg, "newFromLabel") && shown(dlg, "newOfflineOnly"));
	}

	TEST_FUNCTION(timeRequiredHint)
	{
		TEST_START;
		using namespace GuiTest;
		Doc d = baseDoc(true);
		d.checks.time = "required";
		NewLicenseDialog dlg(d, QString(), QString());
		TEST_ASSERT(present(dlg));
		TEST_ASSERT(shown(dlg, "newUntil") && get<QLineEdit>(dlg, "newUntil")->placeholderText().contains("(required)"));
		TEST_ASSERT(G::selectComboText(get<QComboBox>(dlg, "newKind"), "Online (server)"));
		TEST_ASSERT(!get<QLineEdit>(dlg, "newUntil")->placeholderText().contains("(required)"));   // leases always have an end anyway
	}

	TEST_FUNCTION(quickEndButtons)
	{
		TEST_START;
		using namespace GuiTest;
		Doc d = baseDoc(true);
		NewLicenseDialog dlg(d, QString(), QString());
		TEST_ASSERT(present(dlg));
		QLineEdit* from = get<QLineEdit>(dlg, "newFrom");
		QLineEdit* until = get<QLineEdit>(dlg, "newUntil");
		from->clear();
		get<QPushButton>(dlg, "newUntilPlus30")->click();
		TEST_ASSERT(until->text() == QDate::currentDate().addDays(30).toString(Qt::ISODate));
		from->setText("2030-01-01");
		get<QPushButton>(dlg, "newUntilPlus365")->click();
		TEST_ASSERT(until->text() == "2031-01-01");
		TEST_ASSERT(shown(dlg, "newFromPick") && shown(dlg, "newUntilPick"));

		// online "Change validity": same row, a stored timestamp counts by its date
		ValidityDialog val("2030-01-01T00:00:00", QString(), 7);
		TEST_ASSERT(present(val));
		get<QPushButton>(val, "validityUntilPlus365")->click();
		TEST_ASSERT(val.until() == "2031-01-01" && shown(val, "validityFromPick"));
	}

	TEST_FUNCTION(templateAppliedPerKind)
	{
		TEST_START;
		using namespace GuiTest;
		Doc d = baseDoc(true);
		QString err;
		TEST_ASSERT(LicenseTool::addTemplate(d, tpl("Yearly", "offline", 1, 365), &err));
		TEST_ASSERT(LicenseTool::addTemplate(d, tpl("Team", "online", 4, 30), &err));
		TEST_ASSERT(LicenseTool::addTemplate(d, tpl("Forever", "offline", 1, 0), &err));
		const QRegularExpression endOfDay("^\\d{4}-\\d{2}-\\d{2}T23:59:59$");
		auto expectedEnd = [&](const char* name) {
			LicenseTool::LicenseDraft draft;
			return LicenseTool::draftFromTemplate(d, name, draft) ? draft.validUntil : QString("<no draft>");
		};

		NewLicenseDialog dlg(d, QString(), QString());
		TEST_ASSERT(present(dlg));
		QComboBox* tplBox = get<QComboBox>(dlg, "newTemplate");
		QLineEdit* until = get<QLineEdit>(dlg, "newUntil");
		// offline kind lists the offline templates only
		TEST_ASSERT(tplBox->count() == 3 && tplBox->findText("Yearly") >= 0 && tplBox->findText("Forever") >= 0 && tplBox->findText("Team") < 0);
		TEST_ASSERT(G::selectComboText(tplBox, "Yearly"));
		TEST_ASSERT(endOfDay.match(until->text()).hasMatch() && until->text() == expectedEnd("Yearly"));
		const QDate today = QDateTime::currentDateTimeUtc().date();
		TEST_ASSERT(until->text().startsWith(today.addDays(365).toString("yyyy-MM-dd")) || until->text().startsWith(today.addDays(364).toString("yyyy-MM-dd")));
		TEST_ASSERT(dlg.issue().templateName == "Yearly" && dlg.issue().validUntil == until->text());
		TEST_ASSERT(G::selectComboText(tplBox, "Forever"));
		TEST_ASSERT(until->text().isEmpty());   // no days: no end
		TEST_ASSERT(G::selectComboText(tplBox, "(no template)"));
		TEST_ASSERT(until->text().isEmpty());

		// switching to online: its own templates, seats and end date
		TEST_ASSERT(G::selectComboText(get<QComboBox>(dlg, "newKind"), "Online (server)"));
		TEST_ASSERT(tplBox->count() == 2 && tplBox->findText("Team") >= 0 && tplBox->findText("Yearly") < 0);
		TEST_ASSERT(G::selectComboText(tplBox, "Team"));
		TEST_ASSERT(get<QSpinBox>(dlg, "newSeats")->value() == 4);
		TEST_ASSERT(until->text() == expectedEnd("Team") && endOfDay.match(until->text()).hasMatch());
		TEST_ASSERT(dlg.onlineIssue().seats == 4 && dlg.onlineIssue().validUntil == until->text() && dlg.onlineIssue().templateName == "Team");
		// back to offline: the offline-only template list again, the online end date is not carried over
		TEST_ASSERT(G::selectComboText(get<QComboBox>(dlg, "newKind"), "Offline (license file)"));
		TEST_ASSERT(tplBox->findText("Team") < 0);
		TEST_ASSERT(until->text().isEmpty() && tplBox->currentText() == "(no template)");

		// a dialog opened for a named template starts with it (and with its kind)
		NewLicenseDialog dlg2(d, QString(), "Team");
		TEST_ASSERT(present(dlg2));
		TEST_ASSERT(dlg2.isOnline() && get<QComboBox>(dlg2, "newTemplate")->currentText() == "Team");
		TEST_ASSERT(get<QLineEdit>(dlg2, "newUntil")->text() == expectedEnd("Team"));
	}

	TEST_FUNCTION(templateWithTimeOff)
	{
		TEST_START;
		using namespace GuiTest;
		Doc d = baseDoc(true);
		d.checks.time = "off";
		QString err;
		TEST_ASSERT(LicenseTool::addTemplate(d, tpl("Yearly", "offline", 1, 365), &err));
		TEST_ASSERT(LicenseTool::addTemplate(d, tpl("Team", "online", 2, 30), &err));
		NewLicenseDialog dlg(d, QString(), QString());
		TEST_ASSERT(present(dlg));
		TEST_ASSERT(G::selectComboText(get<QComboBox>(dlg, "newTemplate"), "Yearly"));
		// the offline license has no dates, even though the template names a duration
		TEST_ASSERT(get<QLineEdit>(dlg, "newUntil")->text().isEmpty() && get<QLineEdit>(dlg, "newFrom")->text().isEmpty());
		TEST_ASSERT(dlg.issue().validUntil.isEmpty() && dlg.issue().validFrom.isEmpty());
		// the online one keeps its end date
		TEST_ASSERT(G::selectComboText(get<QComboBox>(dlg, "newKind"), "Online (server)"));
		TEST_ASSERT(G::selectComboText(get<QComboBox>(dlg, "newTemplate"), "Team"));
		TEST_ASSERT(!get<QLineEdit>(dlg, "newUntil")->text().isEmpty() && shown(dlg, "newUntil"));
		TEST_ASSERT(dlg.onlineIssue().validUntil == get<QLineEdit>(dlg, "newUntil")->text() && dlg.onlineIssue().seats == 2);
	}

	TEST_FUNCTION(issueCollectsTheInput)
	{
		TEST_START;
		using namespace GuiTest;
		Doc d = baseDoc(false);
		QString err;
		LicenseTool::Customer c;
		c.name = "Alice";
		const QString cid = LicenseTool::addCustomer(d, c, &err);
		TEST_ASSERT(!cid.isEmpty());
		NewLicenseDialog dlg(d, cid, QString());
		TEST_ASSERT(present(dlg));
		TEST_ASSERT(get<QComboBox>(dlg, "newCustomer")->currentText() == "Alice");
		TEST_ASSERT(G::clearAndType(get<QLineEdit>(dlg, "newName"), "Alice Lab"));
		TEST_ASSERT(G::clearAndType(get<QLineEdit>(dlg, "newFrom"), "2030-01-01"));
		TEST_ASSERT(G::clearAndType(get<QLineEdit>(dlg, "newUntil"), "2031-01-01"));
		TEST_ASSERT(G::type(get<QPlainTextEdit>(dlg, "newRequest"), request(d)));
		const LicenseTool::OfflineIssue is = dlg.issue();
		TEST_ASSERT(is.customerId == cid && is.name == "Alice Lab" && is.validFrom == "2030-01-01" && is.validUntil == "2031-01-01");
		TEST_ASSERT(is.bind && is.requestText == request(d));
		// what the dialog collected is accepted by the issuing rules
		TEST_ASSERT(LicenseTool::issueOfflineLicense(d, is).ok);
	}

	// LM-51: only enabled values come out; the default prefills only without a source.
	TEST_FUNCTION(valuesEditorStoresEnabledOnly)
	{
		TEST_START;
		LicenseTool::ProjectDocument d;
		const char* keys[] = { "f.bool", "f.int", "f.text" };
		const char* types[] = { "bool", "int", "text" };
		const char* defs[] = { "1", "3", "std" };
		for (int k = 0; k < 3; ++k)
		{
			LicenseTool::Property p;
			p.key = keys[k];
			p.type = types[k];
			p.defaultValue = defs[k];
			TEST_ASSERT(LicenseTool::addProperty(d, p));
		}
		ValuesEditor ed;
		ed.setup(d, {}, true);   // prefilled with the defaults: all enabled and equal to the default, so stored
		TEST_ASSERT(ed.values() == (QMap<QString, QString>{ { "f.bool", "1" }, { "f.int", "3" }, { "f.text", "std" } }));
		ed.setup(d, {});         // existing license without values: missing means off
		TEST_ASSERT(ed.values().isEmpty());
		ed.setup(d, { { "f.bool", "1" } });
		TEST_ASSERT(ed.values() == (QMap<QString, QString>{ { "f.bool", "1" } }));
		for (QCheckBox* c : ed.findChildren<QCheckBox*>())
			c->setChecked(false);
		for (QLineEdit* e : ed.findChildren<QLineEdit*>())
			e->setText(QString());
		TEST_ASSERT(ed.values().isEmpty());   // an off bool, "" and 0 are not stored although the defaults are not off
		for (QLineEdit* e : ed.findChildren<QLineEdit*>())
			e->setText("0");
		TEST_ASSERT(ed.values().size() == 1 && ed.values().contains("f.text"));   // "0" is an enabled text, an int 0 is not
	}

	TEST_FUNCTION(deliveryTextDialog)
	{
		TEST_START;
		using namespace GuiTest;
		Doc d = baseDoc(false);
		LicenseTool::Customer c;
		c.name = "Eva";
		d.deliveryText = "";
		const QString cid = LicenseTool::addCustomer(d, c);
		LicenseTool::OfflineIssue is;
		is.customerId = cid;
		TEST_ASSERT(LicenseTool::issueOfflineLicense(d, is).ok);
		const LicenseTool::LicenseRecord rec = d.licenses[0];
		{
			DeliveryTextDialog dlg(d, rec);
			TEST_ASSERT(present(dlg));
			QPlainTextEdit* edit = get<QPlainTextEdit>(dlg, "deliveryEdit");
			QPlainTextEdit* preview = get<QPlainTextEdit>(dlg, "deliveryPreview");
			TEST_ASSERT(edit && preview);
			TEST_ASSERT(edit->toPlainText() == LicenseTool::defaultDeliveryText());   // empty project text shows the default
			TEST_ASSERT(preview->toPlainText().contains("Hello Eva,"));
			TEST_ASSERT(dlg.storedText().isEmpty());
			edit->setPlainText("Dear {customer}, key {licenseId}");
			TEST_ASSERT(preview->toPlainText().startsWith("Dear Eva, key "));   // live preview
			TEST_ASSERT(dlg.storedText() == "Dear {customer}, key {licenseId}");
			TEST_ASSERT(G::click(get<QPushButton>(dlg, "deliveryReset")));
			TEST_ASSERT(edit->toPlainText() == LicenseTool::defaultDeliveryText());
			TEST_ASSERT(preview->toPlainText().contains("Hello Eva,"));
			TEST_ASSERT(dlg.storedText().isEmpty());   // equal to the default: store "" so a later default change applies
		}
		d.deliveryText = "Custom {seats}";
		DeliveryTextDialog dlg(d, rec);
		TEST_ASSERT(get<QPlainTextEdit>(dlg, "deliveryEdit")->toPlainText() == "Custom {seats}");
		TEST_ASSERT(dlg.storedText() == "Custom {seats}");
	}

	TEST_FUNCTION(pcCheckboxSwapsWidgets)
	{
		TEST_START;
		using namespace GuiTest;
		Doc d = baseDoc(false);
		NewLicenseDialog dlg(d, QString(), QString());
		TEST_ASSERT(present(dlg));
		TEST_ASSERT(shown(dlg, "newBindPcs") && !get<QCheckBox>(dlg, "newBindPcs")->isChecked());
		TEST_ASSERT(shown(dlg, "newRequest") && shown(dlg, "newBind") && !shown(dlg, "newPcs"));
		TEST_ASSERT(G::click(get<QCheckBox>(dlg, "newBindPcs")));
		TEST_ASSERT(shown(dlg, "newPcs") && !shown(dlg, "newRequest") && !shown(dlg, "newBind") && !shown(dlg, "newUnbound") && !shown(dlg, "newRequestInfo"));
		TEST_ASSERT(!shown(dlg, "newSeats"));
		TEST_ASSERT(!ok(dlg)->isEnabled());   // no PC yet
		TEST_ASSERT(dlg.issue().pcs.isEmpty() && !dlg.issue().bind);
		TEST_ASSERT(G::click(get<QCheckBox>(dlg, "newBindPcs")));
		TEST_ASSERT(!shown(dlg, "newPcs") && shown(dlg, "newRequest") && shown(dlg, "newBind"));

		// binding off or a required TPM key: no PC list; online licenses: hidden for now
		Doc off = baseDoc(false);
		off.checks.binding = "off";
		NewLicenseDialog dOff(off, QString(), QString());
		TEST_ASSERT(present(dOff) && !shown(dOff, "newBindPcs"));
		Doc tpm = baseDoc(false);
		tpm.checks.tpmKey = "required";
		NewLicenseDialog dTpm(tpm, QString(), QString());
		TEST_ASSERT(present(dTpm) && !shown(dTpm, "newBindPcs"));
	}

	TEST_FUNCTION(pcCheckboxOnline)
	{
		TEST_START;
		using namespace GuiTest;
		// an older server: the choice shows but is off, with the reason
		Doc old = baseDoc(true);
		old.serverProtocol = 1;
		NewLicenseDialog dOld(old, QString(), QString());
		TEST_ASSERT(present(dOld));
		get<QComboBox>(dOld, "newKind")->setCurrentIndex(get<QComboBox>(dOld, "newKind")->findData("online"));
		TEST_ASSERT(shown(dOld, "newBindPcs") && !get<QCheckBox>(dOld, "newBindPcs")->isEnabled() && get<QCheckBox>(dOld, "newBindPcs")->toolTip().contains("Redeploy"));
		TEST_ASSERT(!G::click(get<QCheckBox>(dOld, "newBindPcs")) && shown(dOld, "newSeats"));

		Doc d = baseDoc(true);
		d.serverProtocol = 2;
		NewLicenseDialog dlg(d, QString(), QString());
		TEST_ASSERT(present(dlg));
		TEST_ASSERT(shown(dlg, "newBindPcs") && !shown(dlg, "newPcs"));   // offline first
		get<QComboBox>(dlg, "newKind")->setCurrentIndex(get<QComboBox>(dlg, "newKind")->findData("online"));
		TEST_ASSERT(shown(dlg, "newBindPcs") && shown(dlg, "newSeats") && !shown(dlg, "newPcs") && ok(dlg)->isEnabled());
		TEST_ASSERT(G::click(get<QCheckBox>(dlg, "newBindPcs")));
		TEST_ASSERT(shown(dlg, "newPcs") && !shown(dlg, "newSeats") && !ok(dlg)->isEnabled());
		// a request code of the online identity is added; the list gives the online ids
		PcListEditor* ed = get<PcListEditor>(dlg, "newPcs");
		TEST_ASSERT(ed->addPc("Office", pcCode(d, "a")).isEmpty() && ok(dlg)->isEnabled());
		const LicenseTool::OnlineIssue oi = dlg.onlineIssue();
		TEST_ASSERT(oi.pcs.size() == 1 && oi.seats == 1 && oi.pcs[0].name == "Office");
		TEST_ASSERT(oi.pcs[0].hardwareId.toStdString() == pcHw(d, "a"));   // same mask offline and online here
		// back to offline: the list of the other kind is gone
		get<QComboBox>(dlg, "newKind")->setCurrentIndex(get<QComboBox>(dlg, "newKind")->findData("offline"));
		TEST_ASSERT(ed->count() == 0);
	}

	TEST_FUNCTION(pcLineImport)
	{
		TEST_START;
		using namespace GuiTest;
		Doc d = baseDoc(false);
		NewLicenseDialog dlg(d, QString(), QString());
		TEST_ASSERT(present(dlg));
		TEST_ASSERT(G::click(get<QCheckBox>(dlg, "newBindPcs")));
		PcListEditor* ed = get<PcListEditor>(dlg, "newPcs");
		TEST_ASSERT(ed);
		QString err = ed->importLines("Office 1;" + pcCode(d, "a") + "\n\n  Office 2\t" + pcCode(d, "b") + "\r\n");
		TEST_ASSERT(err.isEmpty() && ed->count() == 2 && ok(dlg)->isEnabled());
		QTableWidget* table = get<QTableWidget>(dlg, "pcTable");
		TEST_ASSERT(table->rowCount() == 2 && table->item(1, 0)->text() == "Office 2" && table->item(0, 1)->text().size() == 13);

		// a bad line names the line and nothing is added
		QString bad = pcCode(d, "c");
		bad[12] = bad[12] == 'A' ? 'B' : 'A';
		err = ed->importLines("Lab 1;" + pcCode(d, "c") + "\nLab 2;" + bad);
		TEST_ASSERT(err.startsWith("Line 2:") && err.contains("Lab 2") && ed->count() == 2);
		err = ed->importLines("no separator here");
		TEST_ASSERT(err.startsWith("Line 1:") && ed->count() == 2);
		err = ed->importLines("Office 1;" + pcCode(d, "c"));   // duplicate name
		TEST_ASSERT(err.startsWith("Line 1:") && err.contains("twice") && ed->count() == 2);
		const std::size_t n = dlg.issue().pcs.size();
		TEST_ASSERT(n == 2);
	}

	TEST_FUNCTION(pcAddDisabledAt250)
	{
		TEST_START;
		using namespace GuiTest;
		Doc d = baseDoc(false);
		NewLicenseDialog dlg(d, QString(), QString());
		TEST_ASSERT(present(dlg));
		TEST_ASSERT(G::click(get<QCheckBox>(dlg, "newBindPcs")));
		PcListEditor* ed = get<PcListEditor>(dlg, "newPcs");
		QString lines;
		for (int i = 0; i < 249; ++i)
			lines += QString("pc%1;%2\n").arg(i).arg(i + 1, 64, 16, QChar('0'));
		TEST_ASSERT(ed->importLines(lines).isEmpty() && ed->count() == 249);
		QPushButton* add = get<QPushButton>(dlg, "pcAdd");
		TEST_ASSERT(G::clearAndType(get<QLineEdit>(dlg, "pcName"), "last"));
		TEST_ASSERT(G::type(get<QPlainTextEdit>(dlg, "pcCode"), pcCode(d, "a")));
		TEST_ASSERT(add->isEnabled());
		TEST_ASSERT(G::click(add));
		TEST_ASSERT(ed->count() == 250 && !add->isEnabled() && add->toolTip().contains("250"));
		TEST_ASSERT(G::clearAndType(get<QLineEdit>(dlg, "pcName"), "one more"));
		TEST_ASSERT(G::type(get<QPlainTextEdit>(dlg, "pcCode"), pcCode(d, "b")));
		TEST_ASSERT(!add->isEnabled() && text(&dlg, "pcInfo").contains("250"));
		TEST_ASSERT(!ed->importLines("x;" + pcCode(d, "b")).isEmpty() && ed->count() == 250);
		TEST_ASSERT(ok(dlg)->isEnabled());
	}

	TEST_FUNCTION(pcIssueThroughDialog)
	{
		TEST_START;
		using namespace GuiTest;
		Doc d = baseDoc(false);
		NewLicenseDialog dlg(d, QString(), QString());
		TEST_ASSERT(present(dlg));
		TEST_ASSERT(G::click(get<QCheckBox>(dlg, "newBindPcs")));
		for (const char* pc : { "a", "b" })
		{
			TEST_ASSERT(G::clearAndType(get<QLineEdit>(dlg, "pcName"), QString("PC ") + pc));
			TEST_ASSERT(G::type(get<QPlainTextEdit>(dlg, "pcCode"), pcCode(d, pc)));
			TEST_ASSERT(text(&dlg, "pcInfo").contains("Ready"));
			TEST_ASSERT(G::click(get<QPushButton>(dlg, "pcAdd")));
			TEST_ASSERT(get<QLineEdit>(dlg, "pcName")->text().isEmpty() && get<QPlainTextEdit>(dlg, "pcCode")->toPlainText().isEmpty());
		}
		// a typo is shown live and names the PC
		QString bad = pcCode(d, "c");
		bad[12] = bad[12] == 'A' ? 'B' : 'A';
		TEST_ASSERT(G::clearAndType(get<QLineEdit>(dlg, "pcName"), "PC c"));
		TEST_ASSERT(G::type(get<QPlainTextEdit>(dlg, "pcCode"), bad));
		TEST_ASSERT(text(&dlg, "pcInfo").contains("typo") && !get<QPushButton>(dlg, "pcAdd")->isEnabled());
		TEST_ASSERT(ok(dlg)->isEnabled());

		const LicenseTool::IssueResult r = LicenseTool::issueOfflineLicense(d, dlg.issue());
		TEST_ASSERT(r.ok);
		LicenseManager::License lic;
		TEST_ASSERT(lic.loadFromString(r.fileText.toStdString()) && lic.getSchema() == 4 && lic.getSeats().size() == 2);
		const std::string pub = d.offlineKey.publicPem.toStdString();
		TEST_ASSERT(lic.check(pub, pcHw(d, "a")) == LicenseManager::License::VerificationResult::valid);
		TEST_ASSERT(lic.check(pub, pcHw(d, "c")) == LicenseManager::License::VerificationResult::wrongMachine);
		TEST_ASSERT(d.licenses[0].pcs.size() == 2 && d.licenses[0].pcs[0].name == "PC a");
	}

	TEST_FUNCTION(pcReissueWarning)
	{
		TEST_START;
		using namespace GuiTest;
		Doc d = baseDoc(false);
		LicenseTool::OfflineIssue is;
		is.pcs.append({ "PC a", pcCode(d, "a"), QString() });
		is.pcs.append({ "PC b", pcCode(d, "b"), QString() });
		is.validUntil = "2999-12-31";
		const LicenseTool::IssueResult r = LicenseTool::issueOfflineLicense(d, is);
		TEST_ASSERT(r.ok);
		ReissueDialog dlg(d, d.licenses[0]);
		TEST_ASSERT(present(dlg));
		TEST_ASSERT(shown(dlg, "reissuePcs") && !shown(dlg, "reissueRemovedWarning"));
		TEST_ASSERT(!dlg.changes().setPcs);
		get<QLineEdit>(dlg, "reissueFrom")->setText("2030-01-01");
		get<QPushButton>(dlg, "reissueUntilPlus30")->click();
		TEST_ASSERT(dlg.changes().validUntil == "2030-01-31" && dlg.changes().setValidity && shown(dlg, "reissueUntilPick"));
		get<QLineEdit>(dlg, "reissueFrom")->setText(d.licenses[0].validFrom);
		get<QLineEdit>(dlg, "reissueUntil")->setText(d.licenses[0].validUntil);
		// rename only: no warning, but a changed list
		PcListEditor* ed = get<PcListEditor>(dlg, "reissuePcs");
		TEST_ASSERT(ed->renameRow(0, "Office").isEmpty() && !shown(dlg, "reissueRemovedWarning") && dlg.changes().setPcs);
		// remove one: the warning names it and the date
		get<QTableWidget>(dlg, "pcTable")->selectRow(1);
		TEST_ASSERT(G::click(get<QPushButton>(dlg, "pcRemove")));
		TEST_ASSERT(shown(dlg, "reissueRemovedWarning"));
		TEST_ASSERT(text(&dlg, "reissueRemovedWarning").contains("PC b") && text(&dlg, "reissueRemovedWarning").contains("2999-12-31"));
		const LicenseTool::ReissueChanges ch = dlg.changes();
		TEST_ASSERT(ch.setPcs && ch.pcs.size() == 1 && ch.pcs[0].requestText.isEmpty() && ch.pcs[0].hardwareId.toStdString() == pcHw(d, "a") && ch.pcs[0].name == "Office");
		// the list may not become empty
		get<QTableWidget>(dlg, "pcTable")->selectRow(0);
		TEST_ASSERT(G::click(get<QPushButton>(dlg, "pcRemove")));
		auto* buttons = get<QDialogButtonBox>(dlg, "reissueButtons");
		TEST_ASSERT(!buttons->button(QDialogButtonBox::Ok)->isEnabled());
	}
};

TEST_INSTANTIATE(TST_GuiNewLicense);

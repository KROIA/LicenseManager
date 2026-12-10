#pragma once

#include "TST_GuiSupport.h"
#include "LicenseDialogs.h"

#include <QDateTime>
#include <QDialogButtonBox>
#include <QRadioButton>
#include <QRegularExpression>
#include <QSpinBox>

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
		ADD_TEST(TST_GuiNewLicense::templateAppliedPerKind);
		ADD_TEST(TST_GuiNewLicense::templateWithTimeOff);
		ADD_TEST(TST_GuiNewLicense::issueCollectsTheInput);
		ADD_TEST(TST_GuiNewLicense::valuesEditorStoresEnabledOnly);
		ADD_TEST(TST_GuiNewLicense::deliveryTextDialog);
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
		TEST_ASSERT(shown(dlg, "newBind") && get<QRadioButton>(dlg, "newBind")->isChecked());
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
		TEST_ASSERT(shown(dlg, "newBind") && !shown(dlg, "newUnbound"));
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
		TEST_ASSERT(G::type(req, QString::fromStdString(HW::generate(static_cast<std::uint32_t>(d.hardwareComponents), d.hardwareSalt.toStdString()))));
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
};

TEST_INSTANTIATE(TST_GuiNewLicense);

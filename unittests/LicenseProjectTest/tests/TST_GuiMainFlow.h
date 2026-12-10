#pragma once

#include "TST_GuiSupport.h"
#include "LicenseDialogs.h"
#include "LicensesPage.h"
#include "OverviewPage.h"
#include "ToolWindow.h"

#include <QFile>
#include <QHeaderView>
#include <QInputDialog>
#include <QComboBox>
#include <QListWidget>
#include <QScrollArea>
#include <QScrollBar>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QWheelEvent>

/*
    GUI tests of the main flow (LM-35): new project in a temp folder, issue an offline license from a request code,
    the typo message, re-issue, delete, lock and unlock. Windows are driven with synthetic input on the offscreen
    platform; every modal dialog is answered from a callback registered before the call that opens it.
*/

class TST_GuiMainFlow : public UnitTest::Test
{
	TEST_CLASS(TST_GuiMainFlow)
public:
	TST_GuiMainFlow()
		: Test("TST_GuiMainFlow")
	{
		ADD_TEST(TST_GuiMainFlow::newProjectInTempFolder);
		ADD_TEST(TST_GuiMainFlow::licenseListSortsAndMarksExpired);
		ADD_TEST(TST_GuiMainFlow::issueTypoReissueDelete);
		ADD_TEST(TST_GuiMainFlow::lockAndUnlock);
		ADD_TEST(TST_GuiMainFlow::wheelScrollsNotCombos);
	}

private:
	template<class T> static T* get(QWidget* root, const QString& id) { return GuiTest::get<T>(root, id); }

	TEST_FUNCTION(newProjectInTempFolder)
	{
		TEST_START;
		using namespace GuiTest;
		ModalGuard guard;
		QTemporaryDir tmp;
		TEST_ASSERT(tmp.isValid());
		Preferences prefs;
		prefs.persistent = false;   // never read or write the user's settings
		prefs.lastFolder = tmp.path();
		ToolWindow win(prefs);
		TEST_ASSERT(present(win, 1280, 800));
		QWidget* nav = byId(&win, "nav");
		TEST_ASSERT(nav && !shown(nav));   // the start page: no project, no navigation
		QWidget* newButton = byId(&win, "welcomeNew");
		TEST_ASSERT(shown(newButton));

		Checks c;
		QString hint;
		G::onNextWindowOfClass("NewProjectDialog", [&](QWidget* dlg) {
			QPushButton* ok = dialogButton(dlg, QDialogButtonBox::Ok);
			QLineEdit* pw1 = get<QLineEdit>(dlg, "projPw1");
			QLineEdit* pw2 = get<QLineEdit>(dlg, "projPw2");
			GUI_CHECK(c, ok && !ok->isEnabled());
			GUI_CHECK(c, text(dlg, "projHint") == "Enter the application name.");
			GUI_CHECK(c, G::type(get<QLineEdit>(dlg, "projName"), "Gui Flow Project"));
			// the file name follows the application name, inside the remembered folder
			const QString path = get<QLineEdit>(dlg, "projPath")->text();
			GUI_CHECK(c, QDir::cleanPath(path).startsWith(QDir::cleanPath(prefs.lastFolder)) && path.endsWith(".lmproj"));
			GUI_CHECK(c, text(dlg, "projHint").startsWith("The password needs"));
			GUI_CHECK(c, G::type(pw1, "short"));
			GUI_CHECK(c, !ok->isEnabled() && text(dlg, "projHint").contains("at least"));
			GUI_CHECK(c, G::type(pw1, "-long-enough-1"));
			GUI_CHECK(c, text(dlg, "projHint").contains("differ"));
			GUI_CHECK(c, G::type(pw2, "short-long-enough-0"));
			GUI_CHECK(c, !ok->isEnabled() && text(dlg, "projHint").contains("differ"));
			GUI_CHECK(c, G::clearAndType(pw2, "short-long-enough-1"));
			GUI_CHECK(c, ok->isEnabled() && text(dlg, "projHint").isEmpty());
			// a project needs a mode
			GUI_CHECK(c, G::setChecked(get<QCheckBox>(dlg, "projOffline"), false));
			GUI_CHECK(c, !ok->isEnabled() && text(dlg, "projHint") == "Choose at least one mode.");
			GUI_CHECK(c, G::setChecked(get<QCheckBox>(dlg, "projOffline"), true));
			GUI_CHECK(c, ok->isEnabled());
			if (c.ok())
				G::click(ok);
			rejectIfOpen(dlg);
		});
		TEST_ASSERT(G::click(newButton));   // returns when the dialog is gone
		TEST_ASSERT_M(c.ok(), c.text());

		Session& s = win.session();
		TEST_ASSERT(s.isOpen() && !s.isDirty());
		TEST_ASSERT(QFileInfo(s.path()).dir().absolutePath() == QFileInfo(tmp.path()).absoluteFilePath());
		TEST_ASSERT(QFile::exists(s.path()) && s.path().endsWith(".lmproj"));
		TEST_ASSERT(s.document().name == "Gui Flow Project" && s.document().offlineMode && !s.document().onlineMode);
		TEST_ASSERT(!s.document().offlineKey.privatePem.isEmpty() && s.document().serverKey.privatePem.isEmpty());
		TEST_ASSERT(shown(nav) && !shown(newButton));
		TEST_ASSERT(text(&win, "projectName").contains("Gui Flow Project"));
		TEST_ASSERT(prefs.recent.size() == 1);

		// the pages are reachable through the navigation
		QListWidget* list = qobject_cast<QListWidget*>(nav);
		for (const char* page : {"Licenses", "Checks", "Customers", "Overview"})
			TEST_ASSERT_M(G::clickListItem(list, page), page);
		TEST_ASSERT(shown(win.overviewPage()));
	}

	TEST_FUNCTION(licenseListSortsAndMarksExpired)
	{
		TEST_START;
		using namespace GuiTest;
		Project p(baseDoc(false));
		TEST_ASSERT(p.ok);
		auto add = [&](const char* hash, const char* tpl, const char* until) {
			LicenseTool::LicenseRecord r;
			r.hash = hash;
			r.kind = "offline";
			r.templateName = tpl;
			r.validUntil = until;
			p.doc().licenses.append(r);
		};
		add("h1", "Beta", "2001-01-01T23:59:59");
		add("h2", "alpha", "");
		add("h3", "Gamma", "2999-01-01T23:59:59");
		LicensesPage page(&p.session);
		TEST_ASSERT(present(page));
		QTableWidget* table = get<QTableWidget>(&page, "licensesTable");
		auto col = [&](int c) { QStringList s; for (int r = 0; r < table->rowCount(); ++r) s << table->item(r, c)->text(); return s; };
		TEST_ASSERT(table->rowCount() == 3);
		table->horizontalHeader()->setSortIndicator(1, Qt::AscendingOrder);   // what a header click does
		TEST_ASSERT_M(col(1) == QStringList({"alpha", "Beta", "Gamma"}), col(1).join(",").toStdString());
		table->horizontalHeader()->setSortIndicator(3, Qt::DescendingOrder);   // "no end" counts as the latest
		TEST_ASSERT_M(col(1) == QStringList({"alpha", "Gamma", "Beta"}), col(1).join(",").toStdString());
		// expired is red, the others keep the default colour
		const int expiredRow = col(1).indexOf("Beta");
		TEST_ASSERT(table->item(expiredRow, 4)->text().contains("Expired", Qt::CaseInsensitive));
		TEST_ASSERT(table->item(expiredRow, 4)->data(Qt::ForegroundRole).isValid());
		TEST_ASSERT(!table->item(col(1).indexOf("Gamma"), 4)->data(Qt::ForegroundRole).isValid());
	}

	TEST_FUNCTION(issueTypoReissueDelete)
	{
		TEST_START;
		using namespace GuiTest;
		ModalGuard guard;
		Project p(baseDoc(false));
		TEST_ASSERT(p.ok);
		LicensesPage page(&p.session);
		TEST_ASSERT(present(page));
		QTableWidget* table = get<QTableWidget>(&page, "licensesTable");
		QWidget* newButton = byId(&page, "licensesNew");
		TEST_ASSERT(table && shown(newButton) && text(&page, "licensesCount") == "0 of 0 licenses");
		const QString code = request(p.doc());
		TEST_ASSERT(code.startsWith("LMREQ"));

		// --- a request code with one changed character: the typo is named and nothing can be issued
		QString typo = code;
		typo[12] = typo[12] == 'A' ? 'B' : 'A';
		Checks typoChecks;
		G::onNextWindowOfClass("NewLicenseDialog", [&](QWidget* dlg) {
			QPushButton* ok = dialogButton(dlg, QDialogButtonBox::Ok);
			GUI_CHECK(typoChecks, G::type(get<QPlainTextEdit>(dlg, "newRequest"), typo));
			GUI_CHECK(typoChecks, text(dlg, "newRequestInfo").contains("typo") && text(dlg, "newRequestInfo").contains("copy it again"));
			GUI_CHECK(typoChecks, !ok->isEnabled() && !G::click(ok));   // refuses input
			G::click(dialogButton(dlg, QDialogButtonBox::Cancel));
			rejectIfOpen(dlg);
		});
		TEST_ASSERT(G::click(newButton));
		TEST_ASSERT_M(typoChecks.ok(), typoChecks.text());
		TEST_ASSERT(p.doc().licenses.isEmpty() && !p.session.isDirty());

		// --- the issuing rules refuse an end in the past: a message box, then the dialog opens again
		Checks pastChecks;
		QString boxTitle, boxText;
		G::onNextWindowOfClass("NewLicenseDialog", [&](QWidget* dlg) {
			GUI_CHECK(pastChecks, G::type(get<QPlainTextEdit>(dlg, "newRequest"), code));
			GUI_CHECK(pastChecks, G::clearAndType(get<QLineEdit>(dlg, "newUntil"), "2000-01-01"));
			// next: the refusal, and after it the same dialog again (cancel that one)
			answerNextMessageBox(&boxTitle, &boxText, "OK");
			G::onNextWindowOfClass("NewLicenseDialog", [&](QWidget* again) {
				G::click(dialogButton(again, QDialogButtonBox::Cancel));
				rejectIfOpen(again);
			});
			GUI_CHECK(pastChecks, G::click(dialogButton(dlg, QDialogButtonBox::Ok)));
		});
		TEST_ASSERT(G::click(newButton));
		TEST_ASSERT_M(pastChecks.ok(), pastChecks.text());
		TEST_ASSERT(boxTitle == "License not created" && !boxText.isEmpty());
		TEST_ASSERT(p.doc().licenses.isEmpty());

		// --- a valid request code
		Checks issueChecks;
		G::onNextWindowOfClass("NewLicenseDialog", [&](QWidget* dlg) {
			GUI_CHECK(issueChecks, G::type(get<QPlainTextEdit>(dlg, "newRequest"), code));
			GUI_CHECK(issueChecks, text(dlg, "newRequestInfo").startsWith("Bound to hardware id"));
			GUI_CHECK(issueChecks, G::click(dialogButton(dlg, QDialogButtonBox::Ok)));
			rejectIfOpen(dlg);
		});
		TEST_ASSERT(G::click(newButton));
		TEST_ASSERT_M(issueChecks.ok(), issueChecks.text());
		TEST_ASSERT(p.doc().licenses.size() == 1 && p.session.isDirty());
		const LicenseTool::LicenseRecord first = p.doc().licenses.first();
		TEST_ASSERT(first.kind == "offline" && !first.file.isEmpty() && !first.licenseId.isEmpty());
		TEST_ASSERT(first.hardwareId.toStdString() == HW::generate(static_cast<std::uint32_t>(p.doc().hardwareComponents), p.doc().hardwareSalt.toStdString()));
		TEST_ASSERT(first.wrappedKey);   // a request code carries the machine key
		{
			LicenseManager::License lic;
			TEST_ASSERT(lic.loadFromString(first.file.toStdString()));
			TEST_ASSERT(lic.check(p.doc().offlineKey.publicPem.toStdString(), first.hardwareId.toStdString()) == LicenseManager::License::VerificationResult::valid);
		}
		TEST_ASSERT(G::rowCount(table) == 1 && text(&page, "licensesCount") == "1 of 1 licenses");
		TEST_ASSERT(table->currentRow() == 0);   // the new license is selected, its detail shown
		TEST_ASSERT(shown(byId(&page, "detailReissue")) && byId(&page, "detailReissue")->isEnabled());

		// --- re-issue: same license id and binding, new file
		Checks reissueChecks;
		QString reTitle, reText;
		G::onNextWindowOfClass("ReissueDialog", [&](QWidget* dlg) {
			answerNextMessageBox(&reTitle, &reText, "OK");
			GUI_CHECK(reissueChecks, G::click(dialogButton(dlg, QDialogButtonBox::Ok)));
			rejectIfOpen(dlg);
		});
		TEST_ASSERT(G::click(byId(&page, "detailReissue")));
		TEST_ASSERT_M(reissueChecks.ok(), reissueChecks.text());
		TEST_ASSERT(reTitle == "License re-issued");
		const LicenseTool::LicenseRecord again = p.doc().licenses.first();
		TEST_ASSERT(p.doc().licenses.size() == 1 && again.licenseId == first.licenseId && again.hardwareId == first.hardwareId);
		TEST_ASSERT(again.file != first.file && again.history.size() > first.history.size());

		// --- delete: the first 8 characters of the hash must be typed; a wrong text deletes nothing
		auto confirmDelete = [&](const QString& typed, QString* title, QString* body, Checks& ch) {
			answerNextMessageBox(title, body, "OK");
			G::onNextWindowOfClass("QInputDialog", [&ch, typed](QWidget* dlg) {
				QLineEdit* edit = dlg->findChild<QLineEdit*>();
				GUI_CHECK(ch, edit && G::type(edit, typed));
				GUI_CHECK(ch, G::click(dialogButton(dlg, QDialogButtonBox::Ok)));
				rejectIfOpen(dlg);
			});
		};
		Checks wrong, right;
		QString t1, b1, t2, b2;
		confirmDelete("nope", &t1, &b1, wrong);
		TEST_ASSERT(G::click(byId(&page, "detailDelete")));
		TEST_ASSERT_M(wrong.ok(), wrong.text());
		TEST_ASSERT(t1 == "Delete license" && b1.contains("does not match") && p.doc().licenses.size() == 1);
		const QString word = p.doc().licenses.first().hash.left(8);
		QString none;
		G::onNextWindowOfClass("QInputDialog", [&right, word](QWidget* dlg) {
			GUI_CHECK(right, G::type(dlg->findChild<QLineEdit*>(), word));
			GUI_CHECK(right, G::click(dialogButton(dlg, QDialogButtonBox::Ok)));
			rejectIfOpen(dlg);
		});
		TEST_ASSERT(G::click(byId(&page, "detailDelete")));
		TEST_ASSERT_M(right.ok(), right.text());
		TEST_ASSERT(p.doc().licenses.isEmpty() && G::rowCount(table) == 0 && text(&page, "licensesCount") == "0 of 0 licenses");
		TEST_ASSERT(!byId(&page, "detailDelete"));   // the detail pane is empty again
	}

	// The wheel over a combo box in a scrollable area scrolls the area; outside one it still changes the value.
	TEST_FUNCTION(wheelScrollsNotCombos)
	{
		TEST_START;
		Preferences prefs;
		prefs.persistent = false;
		ToolWindow win(prefs);   // installs the application-wide filter
		auto combo = [] { QComboBox* c = new QComboBox; c->addItems({ "a", "b", "c" }); return c; };
		auto wheel = [](QWidget* w) {
			QWheelEvent e(QPointF(5, 5), QPointF(5, 5), QPoint(), QPoint(0, -120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
			QApplication::sendEvent(w, &e);
		};
		QScrollArea area;
		area.resize(200, 100);
		QWidget* content = new QWidget;
		QVBoxLayout* l = new QVBoxLayout(content);
		QComboBox* inside = combo();
		l->addWidget(inside);
		l->addSpacing(1000);
		area.setWidget(content);
		area.show();
		QSpinBox* spin = new QSpinBox;
		l->addWidget(spin);
		wheel(inside);
		wheel(spin);
		TEST_ASSERT(inside->currentIndex() == 0 && spin->value() == 0);
		TEST_ASSERT(area.verticalScrollBar()->value() > 0);
		QComboBox* outside = combo();
		outside->show();
		wheel(outside);
		TEST_ASSERT(outside->currentIndex() == 1);
		delete outside;
	}

	TEST_FUNCTION(lockAndUnlock)
	{
		TEST_START;
		using namespace GuiTest;
		ModalGuard guard;
		QTemporaryDir tmp;
		TEST_ASSERT(tmp.isValid());
		Preferences prefs;
		prefs.persistent = false;
		prefs.lastFolder = tmp.path();
		ToolWindow win(prefs);
		TEST_ASSERT(present(win, 1280, 800));
		Doc d = baseDoc(false);
		const QString path = tmp.filePath("lock.lmproj");
		TEST_ASSERT(win.session().create(path, d, "unlock-password-1") == Session::Error::none);
		QWidget* nav = byId(&win, "nav");
		QWidget* lock = byId(&win, "lockButton");
		TEST_ASSERT(shown(nav) && shown(lock));

		Checks c;
		G::onNextWindowOfClass("UnlockDialog", [&](QWidget* dlg) {
			QPushButton* ok = dialogButton(dlg, QDialogButtonBox::Ok);
			QLineEdit* pw = get<QLineEdit>(dlg, "unlockPw");
			GUI_CHECK(c, !shown(nav));   // locked: back to the start page
			GUI_CHECK(c, !ok->isEnabled() && !G::click(ok));   // an empty password cannot be sent
			GUI_CHECK(c, !shown(byId(dlg, "unlockError")));
			GUI_CHECK(c, G::type(pw, "not-the-password"));
			// the wrong password: the error shows, the field is empty again, and the same dialog stays
			G::onNextWindowOfClass("UnlockDialog", [&](QWidget* again) {
				GUI_CHECK(c, shown(byId(again, "unlockError")) && !text(again, "unlockError").isEmpty());
				GUI_CHECK(c, get<QLineEdit>(again, "unlockPw")->text().isEmpty());
				GUI_CHECK(c, G::type(get<QLineEdit>(again, "unlockPw"), "unlock-password-1"));
				GUI_CHECK(c, G::click(dialogButton(again, QDialogButtonBox::Ok)));
				rejectIfOpen(again);
			});
			GUI_CHECK(c, G::click(ok));
			rejectIfOpen(dlg);
		});
		TEST_ASSERT(G::click(lock));
		TEST_ASSERT_M(c.ok(), c.text());
		TEST_ASSERT(win.session().isOpen() && win.session().path() == path && shown(nav));
		TEST_ASSERT(win.session().document().id == d.id || !win.session().document().id.isEmpty());
	}
};

TEST_INSTANTIATE(TST_GuiMainFlow);

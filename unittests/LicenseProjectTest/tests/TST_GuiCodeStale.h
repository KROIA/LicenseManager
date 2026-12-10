#pragma once

#include "TST_GuiSupport.h"
#include "ChecksPage.h"
#include "CodeGen.h"
#include "CodePage.h"

/*
    LM-55: settings that need the C++ code generated again are marked orange on the Checks page, the Code page
    says when its header is out of date. The snapshot is stored when the user copies or saves the header.
*/

class TST_GuiCodeStale : public UnitTest::Test
{
	TEST_CLASS(TST_GuiCodeStale)
public:
	TST_GuiCodeStale()
		: Test("TST_GuiCodeStale")
	{
		ADD_TEST(TST_GuiCodeStale::snapshotRoundTrip);
		ADD_TEST(TST_GuiCodeStale::changeMarksAndRevertClears);
		ADD_TEST(TST_GuiCodeStale::noSnapshotNoMarks);
		ADD_TEST(TST_GuiCodeStale::codePageActionStoresSnapshot);
		ADD_TEST(TST_GuiCodeStale::codePageNoteAfterPropertyChange);
	}

private:
	template<class T> static T* get(QWidget& root, const QString& id) { return GuiTest::get<T>(&root, id); }
	static bool marked(QWidget* w) { return w->property("codeChanged").toBool() && w->toolTip().contains("Changed since the C++ code was generated: generate it again on the Code page."); }

	TEST_FUNCTION(snapshotRoundTrip)
	{
		TEST_START;
		using namespace GuiTest;
		Doc d = baseDoc(false);
		// without a snapshot nothing is written and the file reads back identical
		TEST_ASSERT(!d.toJson()["project"].toObject()["codegen"].toObject().contains("codeHash"));
		Doc back;
		TEST_ASSERT(Doc::fromJson(d.toJson(), back) && back.codeHash.isEmpty() && back.codeSettings.isEmpty() && back.toJson() == d.toJson());
		// with one it survives
		TEST_ASSERT(LicenseTool::recordCodeTaken(d));
		TEST_ASSERT(d.codeHash.size() == 64 && !d.codeSettings.isEmpty());
		TEST_ASSERT(!LicenseTool::recordCodeTaken(d));   // same code, same settings: nothing changes
		Doc again;
		TEST_ASSERT(Doc::fromJson(d.toJson(), again) && again.codeHash == d.codeHash && again.codeSettings == d.codeSettings && again.toJson() == d.toJson());
	}

	TEST_FUNCTION(changeMarksAndRevertClears)
	{
		TEST_START;
		using namespace GuiTest;
		Project p(baseDoc(false));
		TEST_ASSERT(p.ok);
		TEST_ASSERT(LicenseTool::recordCodeTaken(p.doc()));
		ChecksPage page(&p.session);
		TEST_ASSERT(present(page));
		QLabel* banner = get<QLabel>(page, "checksCodeBanner");
		TEST_ASSERT(banner && !shown(banner));
		QComboBox* time = get<QComboBox>(page, "checksTime");
		TEST_ASSERT(!marked(time));

		TEST_ASSERT(G::selectComboText(time, "required"));
		TEST_ASSERT(marked(time) && shown(banner) && !marked(get<QComboBox>(page, "checksBinding")));
		TEST_ASSERT(G::setChecked(get<QCheckBox>(page, "checksComp2"), true));
		TEST_ASSERT(marked(get<QCheckBox>(page, "checksComp2")) && !marked(get<QCheckBox>(page, "checksComp0")));
		TEST_ASSERT(G::setChecked(get<QCheckBox>(page, "checksComp2"), false));
		TEST_ASSERT(!marked(get<QCheckBox>(page, "checksComp2")) && shown(banner));   // time still differs

		TEST_ASSERT(G::selectComboText(time, "optional"));
		TEST_ASSERT(!marked(time) && !shown(banner));
	}

	TEST_FUNCTION(noSnapshotNoMarks)
	{
		TEST_START;
		using namespace GuiTest;
		Project p(baseDoc(false));
		TEST_ASSERT(p.ok);
		ChecksPage page(&p.session);
		TEST_ASSERT(present(page));
		TEST_ASSERT(G::selectComboText(get<QComboBox>(page, "checksTime"), "required"));
		TEST_ASSERT(G::setChecked(get<QCheckBox>(page, "checksComp2"), true));
		TEST_ASSERT(!marked(get<QComboBox>(page, "checksTime")) && !marked(get<QCheckBox>(page, "checksComp2")));
		TEST_ASSERT(!shown(get<QLabel>(page, "checksCodeBanner")));
		CodePage code(&p.session);
		TEST_ASSERT(present(code));
		TEST_ASSERT(!shown(get<QLabel>(code, "codeOutOfDate")));
	}

	TEST_FUNCTION(codePageActionStoresSnapshot)
	{
		TEST_START;
		using namespace GuiTest;
		Project p(baseDoc(false));
		TEST_ASSERT(p.ok);
		CodePage code(&p.session);
		TEST_ASSERT(present(code));
		TEST_ASSERT(p.doc().codeHash.isEmpty());
		TEST_ASSERT(G::click(get<QPushButton>(code, "codeCopyHeader")));
		TEST_ASSERT(p.doc().codeHash == LicenseTool::codeHashOf(p.doc()) && !p.doc().codeHash.isEmpty());
		TEST_ASSERT(p.doc().codeSettings == LicenseTool::codeSettingsSnapshot(p.doc()) && p.session.isDirty());
	}

	TEST_FUNCTION(codePageNoteAfterPropertyChange)
	{
		TEST_START;
		using namespace GuiTest;
		Project p(baseDoc(false));
		TEST_ASSERT(p.ok);
		CodePage code(&p.session);
		TEST_ASSERT(present(code));
		TEST_ASSERT(G::click(get<QPushButton>(code, "codeCopyHeader")));
		QLabel* note = get<QLabel>(code, "codeOutOfDate");
		TEST_ASSERT(note && !shown(note));
		LicenseTool::Property prop;
		prop.key = "max_projects";
		prop.type = "int";
		prop.defaultValue = "3";
		p.doc().properties.append(prop);
		p.session.markChanged();
		TEST_ASSERT(shown(note));
		TEST_ASSERT(G::click(get<QPushButton>(code, "codeCopyHeader")));
		TEST_ASSERT(!shown(note));
	}
};

TEST_INSTANTIATE(TST_GuiCodeStale);

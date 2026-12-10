#pragma once

#include "UnitTest.h"
#include "ToolRules.h"
#include <QDir>
#include <QFile>
#include <QTemporaryDir>

/* Rules of the tool window that need no widgets: git working tree check, recent list, file names. */

class TST_ToolRules : public UnitTest::Test
{
	TEST_CLASS(TST_ToolRules)
public:
	TST_ToolRules()
		: Test("TST_ToolRules")
	{
		ADD_TEST(TST_ToolRules::gitCheck);
		ADD_TEST(TST_ToolRules::recent);
		ADD_TEST(TST_ToolRules::fileNames);
		ADD_TEST(TST_ToolRules::arguments);
	}

private:
	TEST_FUNCTION(gitCheck)
	{
		TEST_START;
		QTemporaryDir tmp;
		TEST_ASSERT(tmp.isValid());
		QDir root(tmp.path());
		root.mkpath("repo/.git");
		root.mkpath("repo/sub/deeper");
		root.mkpath("plain/sub");
		root.mkpath("worktree/sub");
		QFile f(root.filePath("worktree/.git"));   // a worktree has a .git file
		TEST_ASSERT(f.open(QIODevice::WriteOnly));
		f.close();
		TEST_ASSERT(LicenseTool::isInsideGitWorkingTree(root.filePath("repo/sub/deeper/a.lmproj")));
		TEST_ASSERT(LicenseTool::isInsideGitWorkingTree(root.filePath("repo/a.lmproj")));
		TEST_ASSERT(LicenseTool::isInsideGitWorkingTree(root.filePath("worktree/sub/a.lmproj")));
		TEST_ASSERT(!LicenseTool::isInsideGitWorkingTree(QString()));
		// Negative case; skipped when the temp folder itself lies in a git working tree.
		if (!LicenseTool::isInsideGitWorkingTree(tmp.path() + "/x"))
			TEST_ASSERT(!LicenseTool::isInsideGitWorkingTree(root.filePath("plain/sub/a.lmproj")));
		// A folder that does not exist yet still finds the .git above it.
		TEST_ASSERT(LicenseTool::isInsideGitWorkingTree(root.filePath("repo/missing/deeper/a.lmproj")));
	}

	TEST_FUNCTION(recent)
	{
		TEST_START;
		using namespace LicenseTool;
		QStringList l;
		for (int i = 0; i < 12; ++i)
			l = recentAdd(l, QString("C:/p/%1.lmproj").arg(i));
		TEST_ASSERT(l.size() == 10);
		TEST_ASSERT(l.first() == "C:/p/11.lmproj");
		l = recentAdd(l, "C:/p/5.lmproj");
		TEST_ASSERT(l.first() == "C:/p/5.lmproj" && l.size() == 10);
		TEST_ASSERT(l.count("C:/p/5.lmproj") == 1);
		l = recentRemove(l, "C:/p/5.lmproj");
		TEST_ASSERT(l.size() == 9 && !l.contains("C:/p/5.lmproj"));
#ifdef Q_OS_WIN
		l = recentAdd(l, "c:\\P\\7.lmproj");
		TEST_ASSERT(l.size() == 9 && l.first() == "c:\\P\\7.lmproj");
#endif
	}

	TEST_FUNCTION(fileNames)
	{
		TEST_START;
		using namespace LicenseTool;
		TEST_ASSERT(defaultProjectPath("C:/Docs", "My App") == "C:/Docs/My App.lmproj");
		TEST_ASSERT(defaultProjectPath("C:/Docs/", "a/b:c") == "C:/Docs/a_b_c.lmproj");
		TEST_ASSERT(defaultProjectPath("C:/Docs", "  ") == "C:/Docs/project.lmproj");
		TEST_ASSERT(withProjectSuffix("x") == "x.lmproj");
		TEST_ASSERT(withProjectSuffix("x.LMPROJ") == "x.LMPROJ");
	}

	TEST_FUNCTION(arguments)
	{
		TEST_START;
		using namespace LicenseTool;
		TEST_ASSERT(projectPathFromArguments({"tool.exe"}).isEmpty());
		TEST_ASSERT(projectPathFromArguments({"tool.exe", "C:/a b/x.lmproj"}) == "C:/a b/x.lmproj");
		TEST_ASSERT(projectPathFromArguments({"tool.exe", "--flag", "X.LMPROJ"}) == "X.LMPROJ");
		TEST_ASSERT(projectPathFromArguments({"tool.exe", "notes.txt", "x.lmproj"}).isEmpty());   // only the first argument counts
	}
};

TEST_INSTANTIATE(TST_ToolRules);

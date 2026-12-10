#include "Screenshots.h"

#include "AppSettingsImpl.h"
#include "Dialogs.h"
#include "ProjectStore.h"
#include "ToolWindow.h"

#include <QApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QPixmap>
#include <QTemporaryDir>
#include <QTextStream>

using namespace LicenseTool;

namespace
{
	const QSize kWindowSize(1280, 800);

	// Made-up data: nothing here is real.
	ProjectDocument sampleDocument()
	{
		ProjectDocument d = ProjectStore::newDocument("Sample App", true, true);
		const char* names[] = {"Ada Example", "Bob Sample", "Cy Placeholder"};
		for (int i = 0; i < 3; ++i)
		{
			Customer c;
			c.id = QString("cus_%1").arg(i + 1, 4, 10, QChar('0'));
			c.name = names[i];
			c.company = QString("Example Company %1").arg(i + 1);
			c.email = QString("customer%1@example.invalid").arg(i + 1);
			c.created = "2026-01-15T10:00:00";
			d.customers.append(c);
		}
		for (int i = 0; i < 5; ++i)
		{
			LicenseRecord l;
			l.licenseId = QString("sample-license-%1").arg(i);
			l.hash = QString::fromLatin1(QCryptographicHash::hash(l.licenseId.toUtf8(), QCryptographicHash::Sha256).toHex());
			l.kind = i % 2 ? "online" : "offline";
			l.customerId = d.customers.at(i % 3).id;
			l.templateName = "Standard";
			l.createdAt = "2026-02-01T09:00:00";
			d.licenses.append(l);
		}
		return d;
	}

	bool save(QWidget& w, const QString& folder, const QString& name, QTextStream& out)
	{
		QPixmap pix = w.grab();
		const QString file = QDir(folder).filePath(name + ".png");
		if (pix.isNull() || !pix.save(file, "PNG"))
			return false;
		out << file << "\n";
		return true;
	}
}

int runScreenshots(const QString& folderArg)
{
	QTextStream out(stdout), err(stderr);
	if (folderArg.isEmpty())
	{
		err << "usage: LicenseManagerTool --screenshots <folder>\n";
		return 2;
	}
	const QString folder = QDir::cleanPath(QDir(folderArg).absolutePath());
	if (!QDir().mkpath(folder))
	{
		err << "cannot create " << folder << "\n";
		return 2;
	}

	// The throwaway project lives in a temporary folder that is removed on return.
	QTemporaryDir tmp(folder + "/sample-XXXXXX");   // under the given folder; removed on return
	if (!tmp.isValid())
		return 2;
	const QString projectPath = tmp.filePath("Sample App.lmproj");
	const QString password = "sample-password-123";

	Preferences prefs;
	prefs.persistent = false;   // never touches the user's settings
	prefs.recent = QStringList{projectPath, tmp.filePath("Old Project.lmproj")};   // the second does not exist: shows "missing"
	ToolWindow window(prefs);
	window.resize(kWindowSize);
	window.session().create(projectPath, sampleDocument(), password);
	const QStringList pageNames = {"overview", "customers", "licenses", "properties", "server", "code", "diagnostics"};
	if (!window.session().isOpen())
	{
		err << "could not create the sample project\n";
		return 1;
	}
	window.session().lock();

	bool ok = true;
	for (bool dark : {false, true})
	{
		const QString suffix = dark ? "-dark" : "-light";
		window.setDark(dark);
		window.resize(kWindowSize);

		window.session().lock();   // start page (project closed)
		ok &= save(window, folder, "start" + suffix, out);

		NewProjectDialog np(tmp.path());
		np.resize(np.sizeHint().expandedTo(QSize(600, 0)));
		ok &= save(np, folder, "new-project" + suffix, out);

		UnlockDialog ul(projectPath);
		ul.showError(ProjectStore::errorText(ProjectStore::Error::wrongPasswordOrDamaged));
		ul.resize(ul.sizeHint().expandedTo(QSize(480, 0)));
		ok &= save(ul, folder, "unlock" + suffix, out);

		if (window.session().open(projectPath, password) != Session::Error::none)
		{
			err << "could not open the sample project\n";
			return 1;
		}
		for (int p = 0; p < ToolWindow::PageCount; ++p)
		{
			window.showPage(p);
			window.resize(kWindowSize);
			ok &= save(window, folder, "main-" + pageNames.at(p) + suffix, out);
		}
		window.session().lock();
	}
	window.session().close();
	out.flush();
	return ok ? 0 : 1;
}

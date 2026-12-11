#include "Screenshots.h"

#include "AppSettingsImpl.h"
#include "Dialogs.h"
#include "LicenseDialogs.h"
#include "LogAnalysisPage.h"
#include "CustomersPage.h"
#include "DiagnosticsPage.h"
#include "LicensesPage.h"
#include "OverviewOps.h"
#include "OverviewPage.h"
#include "OnlineAdmin.h"
#include "OnlineDialogs.h"
#include "ServerAdmin.h"
#include "ServerPage.h"
#include "ProjectOps.h"
#include "ProjectStore.h"
#include "PropertiesPage.h"
#include "ToolWindow.h"

#include <QApplication>
#include <QCryptographicHash>
#include <QDate>
#include <QDateTime>
#include <QCheckBox>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPixmap>
#include <QTemporaryDir>
#include <QTextStream>

using namespace LicenseTool;

namespace
{
	const QSize kWindowSize(1280, 800);

	// Made-up request code (fixed ids): no real hardware id or machine key goes into the sample data.
	QString syntheticRequest()
	{
		QJsonObject o;
		o["h"] = QString("0123456789abcdef").repeated(4);
		o["k"] = QString("fedcba9876543210").repeated(4);
		return "LMREQ1:" + QString::fromLatin1(QJsonDocument(o).toJson(QJsonDocument::Compact)
												   .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
	}

	// Made-up data: nothing here is real.
	ProjectDocument sampleDocument()
	{
		ProjectDocument d = ProjectStore::newDocument("Sample App", true, true);   // keys are generated here; only public data is shown
		d.serverUrl = "https://licenses.example.invalid";
		d.lastBackup = QDateTime::currentDateTimeUtc().addDays(-43).toString("yyyy-MM-ddTHH:mm:ss");   // overdue: the project changed after it
		d.changedAt = QDateTime::currentDateTimeUtc().toString("yyyy-MM-ddTHH:mm:ss");
		auto prop = [&d](const char* key, const char* type, const char* def, const char* label, const char* desc, bool retired = false) {
			Property p;
			p.key = key;
			p.type = type;
			p.defaultValue = def;
			p.label = label;
			p.description = desc;
			addProperty(d, p);
			if (retired)
				setPropertyRetired(d, key, true);
		};
		prop("edition.pro", "bool", "0", "Pro edition", "Unlocks export and scripting");
		prop("export.pdf", "bool", "0", "PDF export", "Enables the PDF exporter");
		prop("max.projects", "int", "3", "Maximum projects", "Projects open at the same time");
		prop("support.level", "text", "community", "Support level", "Shown in the About box");
		prop("beta.scripting", "bool", "1", "Scripting beta", "Early access to the scripting console");
		prop("export.dxf", "bool", "0", "DXF export (old)", "Replaced by export.pdf", true);

		Template pro;
		pro.name = "Pro, 1 year";
		pro.kind = "offline";
		pro.validDays = 365;
		pro.values = {{"edition.pro", "1"}, {"export.pdf", "1"}, {"max.projects", "20"}, {"support.level", "priority"}};
		addTemplate(d, pro);
		Template basic;
		basic.name = "Basic, no end";
		basic.kind = "offline";
		basic.values = {{"max.projects", "5"}};
		addTemplate(d, basic);
		Template team;
		team.name = "Team, 5 seats";
		team.kind = "online";
		team.seats = 5;
		team.validDays = 365;
		team.values = {{"edition.pro", "1"}};
		addTemplate(d, team);

		const char* names[] = {"Ada Example", "Bob Sample", "Cy Placeholder"};
		QStringList ids;
		for (int i = 0; i < 3; ++i)
		{
			Customer c;
			c.name = names[i];
			c.company = QString("Example Company %1").arg(i + 1);
			c.email = QString("customer%1@example.invalid").arg(i + 1);
			c.orderRef = QString("ORD-%1").arg(1000 + i);
			ids << addCustomer(d, c);
		}
		auto issue = [&](const QString& customer, const QString& tpl, const QString& from, const QString& until, bool bound) {
			OfflineIssue o;
			o.customerId = customer;
			o.templateName = tpl;
			o.validFrom = from;
			o.validUntil = until;
			if (tpl == "Pro, 1 year")
				o.values = pro.values;
			else if (tpl == "Basic, no end")
				o.values = basic.values;
			o.bind = bound;
			if (bound)
				o.requestText = syntheticRequest();
			return issueOfflineLicense(d, o);
		};
		const QString today = QDate::currentDate().toString(Qt::ISODate);
		issue(ids.at(0), "Pro, 1 year", today, QDate::currentDate().addYears(1).toString(Qt::ISODate), true);   // active, bound, wrapped key
		issue(ids.at(1), "Pro, 1 year", "", QDate::currentDate().addDays(12).toString(Qt::ISODate), false);     // expiring
		issue(ids.at(1), "Basic, no end", "", "", false);                                                      // active, no end
		issue(ids.at(2), "Basic, no end", QDate::currentDate().addDays(20).toString(Qt::ISODate), "", false);   // not yet valid
		issue(ids.at(2), "Pro, 1 year", "2025-01-01", "2999-12-31", false);                                    // expired:
		d.licenses.last().validUntil = "2025-12-31T23:59:59";   // issuing into the past is refused, so patch the record
		issue(QString(), "Basic, no end", "", "", false);                                                      // unassigned
		// An online record and a blocked one, set directly (the online workflow is a later stage).
		LicenseRecord online;
		online.licenseId = "SAMPLEONLINE0000000000000";
		online.hash = QString::fromLatin1(QCryptographicHash::hash(online.licenseId.toUtf8(), QCryptographicHash::Sha256).toHex());
		online.kind = "online";
		online.customerId = ids.at(0);
		online.templateName = "Team, 5 seats";
		online.seats = 5;
		online.validUntil = QDate::currentDate().addYears(1).toString(Qt::ISODate);
		online.createdAt = "2026-02-01T09:00:00";
		online.onServer = true;
		d.licenses.append(online);
		online.licenseId = "SAMPLEBLOCKED0000000000000";
		online.hash = QString::fromLatin1(QCryptographicHash::hash(online.licenseId.toUtf8(), QCryptographicHash::Sha256).toHex());
		online.blocked = true;
		d.licenses.append(online);
		online.licenseId = "SAMPLEFULL00000000000000";   // seats full on the server (see cannedSnapshot)
		online.hash = QString::fromLatin1(QCryptographicHash::hash(online.licenseId.toUtf8(), QCryptographicHash::Sha256).toHex());
		online.blocked = false;
		online.seats = 2;
		online.customerId = ids.at(1);
		d.licenses.append(online);
		online.licenseId = "SAMPLELOCALONLY000000000";   // not on the server: local only
		online.hash = QString::fromLatin1(QCryptographicHash::hash(online.licenseId.toUtf8(), QCryptographicHash::Sha256).toHex());
		online.seats = 3;
		online.customerId = ids.at(2);
		online.onServer = false;
		d.licenses.append(online);
		return d;
	}

	QString sha(const QString& text)
	{
		return QString::fromLatin1(QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha256).toHex());
	}

	// A made-up server view of the sample project: nothing here comes from a server.
	ServerSnapshot cannedSnapshot(const ProjectDocument& d)
	{
		ServerSnapshot snap;
		snap.readAt = QDateTime::currentDateTimeUtc().toString("yyyy-MM-ddTHH:mm:ss");
		auto hw = [](int n) { return QString("%1").arg(n * 7919 + 1048576, 8, 16, QChar('0')).repeated(8); };
		auto add = [&](const QString& id, int seats, int inUse, bool revoked, int releases) {
			const QString hash = sha(id);
			ServerLicense l;
			l.hash = hash;
			l.seats = seats;
			l.inUse = inUse;
			l.revoked = revoked;
			l.releases30d = releases;
			l.createdAt = "2026-02-01T09:00:00";
			l.data = {{"edition.pro", "1"}, {"max.projects", "20"}};
			for (const LicenseRecord& r : d.licenses)
				if (r.hash == hash)
				{
					l.validUntil = r.validUntil;
					l.validFrom = r.validFrom;
				}
			snap.licenses.append(l);
			for (int i = 0; i < inUse; ++i)
				snap.activations.append({hash, hw(seats * 10 + i), QString("2026-0%1-1%2T08:15:00").arg(3 + i).arg(i), QString("2026-12-0%1T17:%2:00").arg(1 + i).arg(10 + i * 7)});
			for (int i = 0; i < releases; ++i)
				snap.releases.append({hash, QString("2026-12-0%1T10:00:00").arg(2 + i)});
		};
		add("SAMPLEONLINE0000000000000", 5, 2, false, 1);
		add("SAMPLEBLOCKED0000000000000", 5, 1, true, 0);
		add("SAMPLEFULL00000000000000", 2, 2, false, 2);
		add("SAMPLESERVERONLY00000000", 3, 0, false, 0);   // no record in the project: server only
		return snap;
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
	const ProjectDocument sample = sampleDocument();
	window.online()->setCanned(cannedSnapshot(sample), "Cloudflare: dev@example.invalid");   // no server call is made in this mode
	window.online()->setCannedConnection({true, true, "The server answered 404 unknown_license, as a working license server does. Round trip 143 ms.", "2026-12-10T09:50:00"});
	window.online()->setCannedStatus(QJsonObject{{"ok", true}, {"loggedIn", true}, {"account", "dev@example.invalid"}, {"instanceConfig", true},
												 {"databaseId", "00000000-0000-4000-8000-000000000000"}, {"lastDeployment", "2026-12-08T14:02:11Z"}});
	{
		// Made-up request log rows (no server): one license seen on many PCs, one refused.
		QList<LogRow> rows;
		auto pc = [](int n) { return QString("%1").arg(n * 104729 + 1048576, 8, 16, QChar('0')).repeated(8); };
		for (int i = 0; i < 14; ++i)
		{
			const bool full = i % 3 != 0;
			rows.append({i + 1, QString("2026-12-%1T%2:%3:00").arg(1 + i / 2, 2, 10, QChar('0')).arg(8 + i % 9, 2, 10, QChar('0')).arg(i * 4 % 60, 2, 10, QChar('0')),
						 sha(full ? "SAMPLEFULL00000000000000" : "SAMPLEONLINE0000000000000"), pc(full ? i : 1), i % 5 == 4 ? "release" : "lease",
						 full && i % 2 ? "no_seats" : "ok"});
		}
		// A PC that asks for three license keys that do not exist (key guessing); with the refused PCs above this gives several findings.
		for (int i = 0; i < 3; ++i)
			rows.append({int(rows.size()) + 1, QString("2026-12-08T09:0%1:00").arg(i), sha(QString("GUESSED%1").arg(i)), pc(200), "lease", "unknown_license"});
		window.online()->setCannedLog(rows);
	}
	window.session().create(projectPath, sample, password);
	const QStringList pageNames = {"overview", "customers", "licenses", "properties", "checks", "server", "code", "diagnostics", "request-log", "log-analysis"};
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
			const QSize pageSize = p == ToolWindow::Overview ? QSize(kWindowSize.width(), 1150) : p == ToolWindow::LogAnalysis ? QSize(kWindowSize.width(), 1100) : kWindowSize;   // the overview scrolls: show all of it
			window.resize(pageSize);
			if (p == ToolWindow::Diagnostics)
				window.diagnosticsPage()->lookup(sha("SAMPLEFULL00000000000000").left(10));
			if (p == ToolWindow::LogAnalysis)
			{
				window.logAnalysisPage()->refreshNow();   // the page analyses on a timer; the screenshot does not wait for it
				window.logAnalysisPage()->selectLicense(sha("SAMPLEFULL00000000000000"));
			}
			if (p == ToolWindow::Server)
				window.serverPage()->showSample({"Deploying sample-app...", "Uploading the Worker script", "Applying the database schema", "Setting the secrets (values are never printed)",
												 "Deployed Version ID: 00000000-0000-4000-8000-000000000001"},
												"Connection test: the server answered 404 unknown_license, as a working license server does. Round trip 143 ms.", false);
			if (p == ToolWindow::Checks)
			{
				// The sample has an issued bound license, so the hardware settings are locked: their widgets must be disabled.
				const bool locked = hardwareSettingsLocked(window.session().document());
				int seen = 0;
				for (QCheckBox* b : window.findChildren<QCheckBox*>())
					if (b->accessibleName().startsWith("Hardware component"))
					{
						++seen;
						if (locked && b->isEnabled())
						{
							err << "Checks page: " << b->accessibleName() << " is enabled although the hardware settings are locked\n";
							ok = false;
						}
					}
				if (seen != 9)
				{
					err << "Checks page: expected 9 hardware component boxes, found " << seen << "\n";
					ok = false;
				}
			}
			ok &= save(window, folder, "main-" + pageNames.at(p) + suffix, out);
			window.resize(window.minimumSize());   // smallest window: pages scroll instead of squeezing
			ok &= save(window, folder, "main-" + pageNames.at(p) + "-min" + suffix, out);
			window.resize(pageSize);
			if (p == ToolWindow::Overview)
			{
				window.overviewPage()->setExpiryWindow(90);
				ok &= save(window, folder, "main-overview-expiry90" + suffix, out);
				window.overviewPage()->setExpiryWindow(30);
			}
			if (p == ToolWindow::Properties)
			{
				window.propertiesPage()->showTemplates(true);
				ok &= save(window, folder, "main-templates" + suffix, out);
				window.propertiesPage()->showTemplates(false);
			}
		}
		{
			NewLicenseDialog nl(window.session().document(), window.session().document().customers.value(1).id, "Pro, 1 year");
			nl.resize(nl.sizeHint().expandedTo(QSize(640, 0)));
			ok &= save(nl, folder, "new-license" + suffix, out);
			NewLicenseDialog dev(window.session().document(), window.session().document().customers.value(0).id, QString());
			dev.prefillDeveloper(syntheticRequest(), developerValues(window.session().document()));
			dev.resize(dev.sizeHint().expandedTo(QSize(640, 0)));
			ok &= save(dev, folder, "developer-license" + suffix, out);
			NewLicenseDialog nlOnline(window.session().document(), window.session().document().customers.value(0).id, "Team, 5 seats");
			nlOnline.resize(nlOnline.sizeHint().expandedTo(QSize(640, 0)));
			ok &= save(nlOnline, folder, "new-license-online" + suffix, out);
		}
		{
			// Online view: the list joined with the canned server view, one license of each state (tall window: the detail scrolls).
			window.showPage(ToolWindow::Licenses);
			window.resize(kWindowSize.width(), 1500);
			const struct { const char* id; const char* name; } online[] = {
				{"SAMPLEONLINE0000000000000", "linked"}, {"SAMPLESERVERONLY00000000", "server-only"}, {"SAMPLELOCALONLY000000000", "local-only"},
				{"SAMPLEBLOCKED0000000000000", "blocked"}, {"SAMPLEFULL00000000000000", "seats-full"}};
			for (const auto& o : online)
			{
				window.licensesPage()->selectLicense(sha(o.id));
				ok &= save(window, folder, QString("main-licenses-online-") + o.name + suffix, out);
			}
			window.resize(kWindowSize);
			DeleteServerDialog del("sample-app");
			del.resize(del.sizeHint().expandedTo(QSize(560, 0)));
			ok &= save(del, folder, "delete-server" + suffix, out);
			ServerSettingsDialog set("sample-app", 14, 3, 100000);
			set.resize(set.sizeHint().expandedTo(QSize(520, 0)));
			ok &= save(set, folder, "server-settings" + suffix, out);
			ScriptsFolderDialog sf{ QString() };
			sf.resize(sf.sizeHint().expandedTo(QSize(620, 0)));
			ok &= save(sf, folder, "scripts-folder" + suffix, out);
		}
		window.session().lock();
	}
	window.session().close();
	out.flush();
	return ok ? 0 : 1;
}

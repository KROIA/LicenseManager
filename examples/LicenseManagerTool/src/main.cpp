#include "AppSettingsImpl.h"
#include "Screenshots.h"
#include "ToolRules.h"
#include "ToolWindow.h"

#include <QApplication>
#include <QStringList>
#include <QTimer>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

int main(int argc, char* argv[])
{
#if QT_VERSION >= QT_VERSION_CHECK(5, 14, 0)
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
	// Both are deprecated no-ops on Qt 6: high-DPI scaling is always on.
	QGuiApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
	QGuiApplication::setAttribute(Qt::AA_UseHighDpiPixmaps);
#endif
	QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
#endif
	QApplication app(argc, argv);
	app.setApplicationName("License Manager Tool");

	const QStringList args = app.arguments();
	const int shots = args.indexOf("--screenshots");
	if (shots >= 0)
		return runScreenshots(shots + 1 < args.size() ? args.at(shots + 1) : QString());

#ifdef Q_OS_WIN
	::ShowWindow(::GetConsoleWindow(), SW_HIDE);
#endif
	Preferences prefs;
	prefs.load();
	ToolWindow window(prefs);
	window.show();
	const QString startPath = LicenseTool::projectPathFromArguments(args);
	if (!startPath.isEmpty())
		QTimer::singleShot(0, &window, [&window, startPath]() { window.openStartupPath(startPath); });   // after the window is up
	return app.exec();
}

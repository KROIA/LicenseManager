#include <iostream>
#include <QApplication>
#include <QtGlobal>
#ifdef _WIN32
#include <windows.h>
#include <crtdbg.h>
#endif
#include <QEvent>
#include <QWidget>
#include "LicenseManager.h"
#include <iostream>
#include "tests.h"

namespace
{
	// The GUI tests (LM-35) drive real widgets, but nothing may appear on the desktop or take the focus: every
	// top-level window (also the message boxes of the tool) is made fully transparent, click-through and
	// non-activating before its native window exists. Moving it off-screen as well is best effort: Qt/Windows
	// puts a window back on the desktop. (Qt's offscreen platform would be simpler, but QMessageBox crashes
	// on it on Windows: qt_getWindowsSystemMenu needs a native handle.)
	class KeepWindowsOffScreen : public QObject
	{
	public:
		bool eventFilter(QObject* watched, QEvent* event) override
		{
			if (event->type() == QEvent::Polish)
			{
				QWidget* w = qobject_cast<QWidget*>(watched);
				if (w && w->isWindow())
				{
					w->setAttribute(Qt::WA_ShowWithoutActivating);
					w->setWindowOpacity(0.0);
					w->move(-20000, -20000);
				}
			}
#ifdef _WIN32
			else if (event->type() == QEvent::Show)
			{
				// Click-through, never activated, no taskbar button. Set on the native window (changing the Qt
				// window flags of a created widget re-parents it, which trips an assert in QBackingStore).
				QWidget* w = qobject_cast<QWidget*>(watched);
				if (w && w->isWindow())
				{
					HWND h = reinterpret_cast<HWND>(w->winId());
					::SetWindowLongPtr(h, GWL_EXSTYLE, ::GetWindowLongPtr(h, GWL_EXSTYLE) | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW);
				}
			}
#endif
			return false;
		}
	};
}

int main(int argc, char* argv[])
{
	// A failing assert (Qt or CRT) must end the run on stderr, never as a dialog on the user's desktop.
#ifdef _WIN32
	for (int type : {_CRT_WARN, _CRT_ERROR, _CRT_ASSERT})
	{
		_CrtSetReportMode(type, _CRTDBG_MODE_FILE);
		_CrtSetReportFile(type, _CRTDBG_FILE_STDERR);
	}
	::SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
#endif
	qInstallMessageHandler([](QtMsgType type, const QMessageLogContext&, const QString& msg) {
		std::cerr << msg.toStdString() << std::endl;
		if (type == QtFatalMsg)
			std::_Exit(3);
	});
	QApplication app(argc, argv);
	KeepWindowsOffScreen offScreen;
	app.installEventFilter(&offScreen);
	LicenseManager::LibraryInfo::printInfo();

	std::cout << "Running "<< UnitTest::Test::getTests().size() << " tests...\n";
	UnitTest::Test::TestResults results;
	UnitTest::Test::runAllTests(results);
	UnitTest::Test::printResults(results);

	return results.getSuccess();
}

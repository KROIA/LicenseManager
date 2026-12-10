#pragma once

// Shared helpers of the GUI tests (LM-35). Synthetic input only (UnitTest::Gui click/type/...): no real
// cursor, no desktop input. Windows are kept off-screen and unfocused by main.cpp.

#include "UnitTest.h"
#include "UnitTest_Gui.h"
#include "LicenseManager.h"
#include "ProjectOps.h"
#include "ProjectStore.h"
#include "Session.h"

#include <QAbstractButton>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTemporaryDir>
#ifdef _WIN32
#include <windows.h>
#endif
#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QMessageBox>
#include <QTimer>
#include <memory>

namespace GuiTest
{
	namespace G = UnitTest::Gui;
	using HW = LicenseManager::HardwareId;
	using Doc = LicenseTool::ProjectDocument;

	// By objectName; labels carry a "testId" property because their objectName is a style selector.
	inline QWidget* byId(QWidget* root, const QString& id)
	{
		if (QWidget* w = G::findWidget(id, root))
			return w;
		for (QWidget* c : root->findChildren<QWidget*>())
			if (c->property("testId").toString() == id)
				return c;
		return nullptr;
	}
	template<class T>
	T* get(QWidget* root, const QString& id) { return qobject_cast<T*>(byId(root, id)); }

	inline QString text(QWidget* root, const QString& id)
	{
		if (QLabel* l = get<QLabel>(root, id))
			return l->text();
		return QString("<missing:" + id + ">");
	}

	// Visible as the user sees it: shown, and every parent shown.
	inline bool shown(QWidget* w) { return w && w->isVisibleTo(w->window()); }

	// A fresh pair of keys is slow (RSA): make each kind of document once.
	inline Doc baseDoc(bool online)
	{
		static Doc off = LicenseTool::ProjectStore::newDocument("Gui Test", true, false);
		static Doc on = LicenseTool::ProjectStore::newDocument("Gui Test", true, true);
		Doc d = online ? on : off;
		d.hardwareComponents = HW::VolumeSerial | HW::MachineGuid;
		d.hardwareSalt = "gui-test";
		return d;
	}

	inline QString request(const Doc& d)
	{
		return QString::fromStdString(HW::makeLicenseRequest(static_cast<std::uint32_t>(d.hardwareComponents), d.hardwareSalt.toStdString()));
	}

	// An open project in a temp folder (removed with the object).
	struct Project
	{
		QTemporaryDir dir;
		Session session;
		bool ok = false;
		explicit Project(const Doc& d)
		{
			ok = dir.isValid() && session.create(dir.filePath("gui.lmproj"), d, "gui-test-password") == Session::Error::none;
		}
		Doc& doc() { return session.document(); }
	};

	// Shows a widget. main.cpp makes every window transparent, click-through and non-activating; a window
	// that is not fails the test rather than appearing on the user's desktop.
	// Tall enough that scroll areas show everything: input is refused for a widget outside the visible part.
	inline bool present(QWidget& w, int width = 1000, int height = 1500)
	{
		w.resize(width, height);
		if (!G::showAndWait(&w) || w.windowOpacity() != 0.0 || !w.testAttribute(Qt::WA_ShowWithoutActivating))
			return false;
#ifdef _WIN32
		const LONG_PTR ex = ::GetWindowLongPtr(reinterpret_cast<HWND>(w.winId()), GWL_EXSTYLE);
		return (ex & WS_EX_TRANSPARENT) && (ex & WS_EX_NOACTIVATE);
#else
		return true;
#endif
	}

	// Checks made inside a window callback (onNextWindow...): a failing TEST_ASSERT there would return from the
	// callback and leave a modal dialog open, so the test would hang. Collect, close the window, assert afterwards.
	struct Checks
	{
		QStringList failed;
		void operator()(bool condition, const char* what)
		{
			if (!condition)
				failed << what;
		}
		bool ok() const { return failed.isEmpty(); }
		std::string text() const { return ("failed inside the dialog: " + failed.join("; ")).toStdString(); }
	};
#define GUI_CHECK(checks, condition) (checks)((condition), #condition)

	// Safety net: if a modal window is still open after 30 s (a callback never ran), close it so the run ends.
	class ModalGuard : public QObject
	{
	public:
		ModalGuard()
		{
			m_timer.setInterval(1000);
			connect(&m_timer, &QTimer::timeout, this, [this]() {
				if (++m_ticks < 30)
					return;
				if (QWidget* w = QApplication::activeModalWidget())
					w->close();
			});
			m_timer.start();
		}
	private:
		QTimer m_timer;
		int m_ticks = 0;
	};

	// Answers the next message box with the button of that text and records what it said.
	inline void answerNextMessageBox(QString* title, QString* text, const QString& button)
	{
		G::onNextWindowOfClass("QMessageBox", [title, text, button](QWidget* w) {
			QMessageBox* box = qobject_cast<QMessageBox*>(w);
			if (!box)
				return;
			*title = box->windowTitle();
			*text = box->text();
			for (QAbstractButton* b : box->buttons())
				if (b->text().remove('&') == button)
				{
					G::click(b);
					return;
				}
			box->reject();
		});
	}

	// Closes a dialog a callback left open (a failed check), so exec() returns and the test can report it.
	inline void rejectIfOpen(QWidget* w)
	{
		QDialog* d = qobject_cast<QDialog*>(w);
		if (d && d->isVisible())
			d->reject();
	}

	inline QPushButton* dialogButton(QWidget* dialog, QDialogButtonBox::StandardButton which)
	{
		QDialogButtonBox* box = dialog->findChild<QDialogButtonBox*>();
		return box ? box->button(which) : nullptr;
	}
}

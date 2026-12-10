#pragma once

#include "TST_GuiSupport.h"
#include "PropertiesPage.h"

#include <QCoreApplication>
#include <QEvent>

/*
    LM-49: "Save property" must not flash a window. Records every Show / WinIdChange of a top-level widget
    other than the page itself while the button is clicked.
*/

class TST_GuiPropertiesSave : public UnitTest::Test
{
	TEST_CLASS(TST_GuiPropertiesSave)
public:
	TST_GuiPropertiesSave()
		: Test("TST_GuiPropertiesSave")
	{
		ADD_TEST(TST_GuiPropertiesSave::saveShowsNoWindow);
	}

private:
	struct WindowSpy : QObject
	{
		QWidget* ignore = nullptr;
		QStringList seen;
		bool eventFilter(QObject* o, QEvent* e) override
		{
			if (e->type() == QEvent::Show || e->type() == QEvent::WinIdChange)
			{
				QWidget* w = qobject_cast<QWidget*>(o);
				if (w && w->isWindow() && w != ignore && w->window() != ignore)
					seen << QString("%1 (%2)").arg(w->metaObject()->className(), w->windowTitle());
			}
			return false;
		}
	};

	static QPushButton* button(QWidget& root, const QString& text)
	{
		for (QPushButton* b : root.findChildren<QPushButton*>())
			if (b->text() == text)
				return b;
		return nullptr;
	}

	TEST_FUNCTION(saveShowsNoWindow)
	{
		TEST_START;
		using namespace GuiTest;
		Project p(baseDoc(false));
		TEST_ASSERT(p.ok);
		PropertiesPage page(&p.session);
		TEST_ASSERT(present(page));

		WindowSpy spy;
		spy.ignore = &page;
		qApp->installEventFilter(&spy);

		// new property
		TEST_ASSERT(G::click(button(page, "New property...")));
		QLineEdit* key = nullptr;
		for (QLineEdit* e : page.findChildren<QLineEdit*>())
			if (e->placeholderText().startsWith("a-z"))
				key = e;
		TEST_ASSERT(key);
		TEST_ASSERT(G::clearAndType(key, "flash_test"));
		TEST_ASSERT(G::click(button(page, "Save property")));
		QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
		QCoreApplication::processEvents();
		TEST_ASSERT(p.doc().properties.size() == 1);

		// changed property
		QLineEdit* label = nullptr;
		for (QLineEdit* e : page.findChildren<QLineEdit*>())
			if (e->toolTip().startsWith("Readable name"))
				label = e;
		TEST_ASSERT(label);
		TEST_ASSERT(G::clearAndType(label, "Flash"));
		TEST_ASSERT(G::click(button(page, "Save property")));
		QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
		QCoreApplication::processEvents();

		qApp->removeEventFilter(&spy);
		TEST_ASSERT(p.doc().properties.first().label == "Flash");
		TEST_ASSERT_M(spy.seen.isEmpty(), ("windows shown: " + spy.seen.join(", ")).toStdString());
	}
};

TEST_INSTANTIATE(TST_GuiPropertiesSave);

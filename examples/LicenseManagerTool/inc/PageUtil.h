#pragma once
// Small widget helpers shared by the pages (no project logic).

#include "ProjectModel.h"

#include <QCalendarWidget>
#include <QDate>
#include <QHBoxLayout>
#include <QMap>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QToolButton>
#include <QWidgetAction>
#include <QScrollArea>
#include <QString>
#include <QStringList>
#include <QTableWidget>

namespace PageUtil
{
	inline QLabel* label(const QString& text, const char* objectName = nullptr, bool wrap = true)
	{
		QLabel* l = new QLabel(text);
		l->setTextFormat(Qt::PlainText);   // texts can come from a script or the project: never read as rich text
		l->setWordWrap(wrap);
		if (objectName)
			l->setObjectName(objectName);
		return l;
	}

	// A message box whose text is shown as typed (script messages are not rich text).
	inline void messagePlain(QWidget* parent, QMessageBox::Icon icon, const QString& title, const QString& text)
	{
		QMessageBox box(icon, title, text, QMessageBox::Ok, parent);
		box.setTextFormat(Qt::PlainText);
		box.exec();
	}

	// stretchColumn: the column that takes the free width (default: the first); the others fit their content.
	inline QTableWidget* makeTable(const QStringList& headers, int stretchColumn = 0)
	{
		QTableWidget* t = new QTableWidget(0, headers.size());
		t->setHorizontalHeaderLabels(headers);
		t->verticalHeader()->hide();
		t->setSelectionBehavior(QAbstractItemView::SelectRows);
		t->setSelectionMode(QAbstractItemView::SingleSelection);
		t->setEditTriggers(QAbstractItemView::NoEditTriggers);
		t->setShowGrid(false);
		t->horizontalHeader()->setStretchLastSection(false);
		t->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
		t->horizontalHeader()->setSectionResizeMode(stretchColumn, QHeaderView::Stretch);
		t->horizontalHeader()->setHighlightSections(false);
		t->setTabKeyNavigation(false);
		return t;
	}

	inline QScrollArea* makeDetailArea()
	{
		QScrollArea* a = new QScrollArea;
		a->setWidgetResizable(true);
		a->setFrameShape(QFrame::NoFrame);
		a->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
		return a;
	}

	// Hides a widget that has no parent yet. setVisible(true) on a parentless widget would show it as a window
	// (a flash until it is added to a layout), so only the hiding is done; a child is visible anyway.
	inline void hideUnless(QWidget* w, bool visible)
	{
		if (!visible)
			w->hide();
	}

	// Replaces the detail widget; the old one is deleted later because the call may come from its own button.
	inline void setDetail(QScrollArea* area, QWidget* w)
	{
		QWidget* old = area->takeWidget();
		area->setWidget(w);
		if (old)
			old->deleteLater();
	}

	// Value of a property for display: bool as on/off.
	inline QString displayValue(const LicenseTool::Property& p, const QString& value)
	{
		if (p.type == "bool")
			return value == "1" ? "on" : "off";
		return value;
	}

	inline QString dateOnly(const QString& iso) { return iso.left(10); }

	// A YYYY-MM-DD line edit with a calendar button; with `from`, also "+30 days" / "+365 days" counted from that
	// field's date (today when it is empty). The edit stays free text: empty keeps meaning "no date".
	// Child object names: <edit>Pick, <edit>Plus30, <edit>Plus365 (set the edit's objectName first).
	inline QWidget* dateRow(QLineEdit* edit, QLineEdit* from = nullptr)
	{
		QWidget* row = new QWidget;
		QHBoxLayout* h = new QHBoxLayout(row);
		h->setContentsMargins(0, 0, 0, 0);
		h->addWidget(edit, 1);
		QToolButton* pick = new QToolButton;
		pick->setText("...");
		pick->setToolTip("Pick a date");
		pick->setObjectName(edit->objectName() + "Pick");
		QMenu* menu = new QMenu(pick);
		QCalendarWidget* cal = new QCalendarWidget;
		QWidgetAction* act = new QWidgetAction(menu);
		act->setDefaultWidget(cal);
		menu->addAction(act);
		QObject::connect(menu, &QMenu::aboutToShow, cal, [edit, cal] {
			const QDate d = QDate::fromString(edit->text().trimmed().left(10), Qt::ISODate);
			cal->setSelectedDate(d.isValid() ? d : QDate::currentDate());
		});
		QObject::connect(cal, &QCalendarWidget::clicked, menu, [edit, menu](const QDate& d) {
			edit->setText(d.toString(Qt::ISODate));
			menu->close();
		});
		pick->setMenu(menu);
		pick->setPopupMode(QToolButton::InstantPopup);
		h->addWidget(pick);
		if (from)
			for (int days : {30, 365})
			{
				QPushButton* b = new QPushButton(QString("+%1 days").arg(days));
				b->setObjectName(edit->objectName() + "Plus" + QString::number(days));
				b->setToolTip("Valid from date (today when empty) plus " + QString::number(days) + " days");
				QObject::connect(b, &QPushButton::clicked, edit, [edit, from, days] {
					const QDate f = QDate::fromString(from->text().trimmed().left(10), Qt::ISODate);
					edit->setText((f.isValid() ? f : QDate::currentDate()).addDays(days).toString(Qt::ISODate));
				});
				h->addWidget(b);
			}
		return row;
	}

	// Property values of a license (non-retired properties; unset ones show the default).
	inline QTableWidget* valuesTable(const LicenseTool::ProjectDocument& doc, const QMap<QString, QString>& values)
	{
		QTableWidget* props = makeTable({"Key", "Label", "Value"}, 1);
		props->setSelectionMode(QAbstractItemView::NoSelection);
		props->setAccessibleName("Property values");
		for (const LicenseTool::Property& p : doc.properties)
		{
			if (p.retired)
				continue;
			const int row = props->rowCount();
			props->insertRow(row);
			const bool set = values.contains(p.key);
			props->setItem(row, 0, new QTableWidgetItem(p.key));
			props->setItem(row, 1, new QTableWidgetItem(p.label));
			props->setItem(row, 2, new QTableWidgetItem(displayValue(p, set ? values.value(p.key) : p.defaultValue) + (set ? QString() : "  (default)")));
		}
		props->setFixedHeight(36 + 30 * qMin(qMax(1, props->rowCount()), 8));
		return props;
	}

	// History of a record, newest first.
	inline QTableWidget* historyTable(const LicenseTool::LicenseRecord& l)
	{
		QTableWidget* hist = makeTable({"When", "Action", "Detail"}, 2);
		hist->setSelectionMode(QAbstractItemView::NoSelection);
		hist->setAccessibleName("History");
		for (int i = l.history.size() - 1; i >= 0; --i)
		{
			const int row = hist->rowCount();
			hist->insertRow(row);
			hist->setItem(row, 0, new QTableWidgetItem(QString(l.history.at(i).at).replace('T', ' ')));
			hist->setItem(row, 1, new QTableWidgetItem(l.history.at(i).action));
			hist->setItem(row, 2, new QTableWidgetItem(l.history.at(i).detail));
		}
		hist->setFixedHeight(36 + 30 * qMin(qMax(1, hist->rowCount()), 6));
		return hist;
	}

	// What a license is called in the request log pages: its customer and hash start, else "unknown <hash start>".
	inline QMap<QString, QString> licenseNames(const LicenseTool::ProjectDocument& d)
	{
		QMap<QString, QString> names;
		for (const LicenseTool::LicenseRecord& l : d.licenses)
		{
			QString who = "(unassigned)";
			for (const LicenseTool::Customer& c : d.customers)
				if (c.id == l.customerId)
					who = c.name.isEmpty() ? c.company : c.name;
			names[l.hash] = who + " " + l.hash.left(8);
		}
		return names;
	}
	inline QString licenseName(const QMap<QString, QString>& names, const QString& hash)
	{
		return names.value(hash, hash.isEmpty() ? QString("(no license)") : "unknown " + hash.left(8));
	}
}

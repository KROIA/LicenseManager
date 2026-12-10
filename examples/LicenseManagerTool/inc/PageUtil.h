#pragma once
// Small widget helpers shared by the pages (no project logic).

#include "ProjectModel.h"

#include <QHeaderView>
#include <QLabel>
#include <QScrollArea>
#include <QString>
#include <QStringList>
#include <QTableWidget>

namespace PageUtil
{
	inline QLabel* label(const QString& text, const char* objectName = nullptr, bool wrap = true)
	{
		QLabel* l = new QLabel(text);
		l->setWordWrap(wrap);
		if (objectName)
			l->setObjectName(objectName);
		return l;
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
}

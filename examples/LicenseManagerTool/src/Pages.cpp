#include "Pages.h"

#include "Session.h"

#include <QDateTime>
#include <QFormLayout>
#include <QLabel>
#include <QVBoxLayout>

static QLabel* heading(const QString& text)
{
	QLabel* l = new QLabel(text);
	l->setObjectName("h1");
	return l;
}

PlaceholderPage::PlaceholderPage(const QString& title, const QString& stageText, QWidget* parent)
	: QFrame(parent)
{
	setObjectName("page");
	QLabel* text = new QLabel(stageText);
	text->setObjectName("muted");
	text->setWordWrap(true);
	QVBoxLayout* top = new QVBoxLayout(this);
	top->setContentsMargins(20, 16, 20, 16);
	top->addWidget(heading(title));
	top->addWidget(text);
	top->addStretch(1);
}

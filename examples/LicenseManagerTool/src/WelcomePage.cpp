#include "WelcomePage.h"

#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

static const int kPathRole = Qt::UserRole;
static const int kMissingRole = Qt::UserRole + 1;

WelcomePage::WelcomePage(QWidget* parent)
	: QWidget(parent)
{
	QLabel* title = new QLabel("License Manager Tool");
	title->setObjectName("h1");
	QLabel* sub = new QLabel("Keys, licenses and the optional license server of one application, in one encrypted project file.");
	sub->setObjectName("muted");
	sub->setWordWrap(true);

	QPushButton* nw = new QPushButton("New project");
	nw->setObjectName("primary");
	nw->setProperty("testId", "welcomeNew");   // its objectName is the style name "primary"
	QPushButton* op = new QPushButton("Open project...");
	op->setObjectName("welcomeOpen");
	QPushButton* imOld = new QPushButton("Import old project...");
	QPushButton* imKeys = new QPushButton("Import keys folder...");
	QHBoxLayout* row1 = new QHBoxLayout;
	row1->addWidget(nw);
	row1->addWidget(op);
	row1->addStretch(1);
	QHBoxLayout* row3 = new QHBoxLayout;
	row3->addWidget(imOld);
	row3->addWidget(imKeys);
	row3->addStretch(1);

	QLabel* recentTitle = new QLabel("RECENT PROJECTS");
	recentTitle->setObjectName("h2");
	m_list = new QListWidget;
	m_list->setMinimumHeight(180);
	m_openRecent = new QPushButton("Open selected");
	m_remove = new QPushButton("Remove from list");
	QHBoxLayout* row2 = new QHBoxLayout;
	row2->addWidget(m_openRecent);
	row2->addWidget(m_remove);
	row2->addStretch(1);

	QLabel* importTitle = new QLabel("IMPORT");
	importTitle->setObjectName("h2");
	QLabel* importNote = new QLabel("Reads an old license generator project or the keys folder of a license server into a new encrypted project. Nothing is deleted.");
	importNote->setObjectName("muted");
	importNote->setWordWrap(true);

	QVBoxLayout* col = new QVBoxLayout;
	col->setSpacing(8);
	col->addWidget(title);
	col->addWidget(sub);
	col->addSpacing(8);
	col->addLayout(row1);
	col->addSpacing(14);
	col->addWidget(recentTitle);
	col->addWidget(m_list, 1);
	col->addLayout(row2);
	col->addSpacing(14);
	col->addWidget(importTitle);
	col->addWidget(importNote);
	col->addLayout(row3);
	col->addStretch(1);

	QHBoxLayout* outer = new QHBoxLayout(this);
	outer->addStretch(1);
	QWidget* holder = new QWidget;
	holder->setLayout(col);
	holder->setFixedWidth(680);
	outer->addWidget(holder);
	outer->addStretch(1);
	outer->setContentsMargins(0, 36, 0, 24);

	connect(nw, &QPushButton::clicked, this, &WelcomePage::newRequested);
	connect(op, &QPushButton::clicked, this, &WelcomePage::openRequested);
	connect(imOld, &QPushButton::clicked, this, &WelcomePage::importOldRequested);
	connect(imKeys, &QPushButton::clicked, this, &WelcomePage::importKeysRequested);
	connect(m_openRecent, &QPushButton::clicked, this, [this]() { if (!currentPath().isEmpty() && !currentMissing()) emit openRecentRequested(currentPath()); });
	connect(m_remove, &QPushButton::clicked, this, [this]() { if (!currentPath().isEmpty()) emit removeRecentRequested(currentPath()); });
	connect(m_list, &QListWidget::itemActivated, this, [this]() { if (!currentPath().isEmpty() && !currentMissing()) emit openRecentRequested(currentPath()); });
	connect(m_list, &QListWidget::currentItemChanged, this, &WelcomePage::updateButtons);
	setRecent({});
}

QString WelcomePage::currentPath() const
{
	return m_list->currentItem() ? m_list->currentItem()->data(kPathRole).toString() : QString();
}

bool WelcomePage::currentMissing() const
{
	return m_list->currentItem() && m_list->currentItem()->data(kMissingRole).toBool();
}

void WelcomePage::updateButtons()
{
	m_openRecent->setEnabled(!currentPath().isEmpty() && !currentMissing());
	m_remove->setEnabled(!currentPath().isEmpty());
}

void WelcomePage::setRecent(const QStringList& paths)
{
	m_list->clear();
	for (const QString& p : paths)
	{
		const bool missing = !QFileInfo::exists(p);
		QListWidgetItem* it = new QListWidgetItem(missing ? p + "   [file missing]" : p);
		it->setData(kPathRole, p);
		it->setData(kMissingRole, missing);
		it->setToolTip(missing ? "The file does not exist any more. Remove it from the list." : p);
		m_list->addItem(it);
	}
	if (paths.isEmpty())
	{
		QListWidgetItem* it = new QListWidgetItem("No recent projects.");
		it->setFlags(Qt::NoItemFlags);
		m_list->addItem(it);
	}
	else
		m_list->setCurrentRow(0);
	updateButtons();
}

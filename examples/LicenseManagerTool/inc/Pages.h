#pragma once
// Pages of the main window. Each gets the Session and knows no other page.

#include <QFrame>

class QLabel;
class Session;

// Page of a later stage: says which one.
class PlaceholderPage : public QFrame
{
	Q_OBJECT
public:
	PlaceholderPage(const QString& title, const QString& stageText, QWidget* parent = nullptr);
};

#pragma once
// Page shown while no project is open. It offers only what needs no open project.

#include <QStringList>
#include <QWidget>

class QListWidget;
class QPushButton;

class WelcomePage : public QWidget
{
	Q_OBJECT
public:
	explicit WelcomePage(QWidget* parent = nullptr);
	void setRecent(const QStringList& paths);

signals:
	void newRequested();
	void openRequested();
	void openRecentRequested(const QString& path);
	void removeRecentRequested(const QString& path);
	void importOldRequested();
	void importKeysRequested();

private:
	void updateButtons();
	QString currentPath() const;
	bool currentMissing() const;

	QListWidget* m_list;
	QPushButton *m_openRecent, *m_remove;
};

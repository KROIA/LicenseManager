#pragma once
// Modal dialogs of the tool. They only collect input; the caller talks to the Session.
// Passwords leave a dialog as QString: the caller wipes them (LicenseTool::wipeString)
// and calls clearPasswords(). Best effort: characters already in Qt's internal typing history cannot be reached.

#include <QDialog>
#include <QStringList>

class QCheckBox;
class QDialogButtonBox;
class QLabel;
class QLineEdit;

class NewProjectDialog : public QDialog
{
	Q_OBJECT
public:
	explicit NewProjectDialog(const QString& startFolder, QWidget* parent = nullptr);
	// Import: the name is pre-filled, the modes come from the imported document and are fixed.
	void setImported(const QString& name, bool offline, bool online);

	QString name() const;
	bool offlineMode() const;
	bool onlineMode() const;
	QString path() const;       // with the .lmproj suffix
	QString password() const;
	void clearPasswords();

private:
	void refresh();
	void browse();

	QString m_folder;
	bool m_pathEdited = false;
	QLineEdit *m_name, *m_path, *m_pw1, *m_pw2;
	QCheckBox *m_offline, *m_online;
	QLabel *m_git, *m_hint;
	QDialogButtonBox* m_buttons;
};

class UnlockDialog : public QDialog
{
	Q_OBJECT
public:
	explicit UnlockDialog(const QString& path, QWidget* parent = nullptr);
	QString password() const;
	// Shows the message, empties the password field and focuses it for a retry.
	void showError(const QString& text);
	void clearPassword();

private:
	QLineEdit* m_pw;
	QLabel* m_error;
};

// Asks for the project password (restore of a server backup); the field is wiped with clearPassword().
class PasswordPromptDialog : public QDialog
{
	Q_OBJECT
public:
	PasswordPromptDialog(const QString& title, const QString& text, QWidget* parent = nullptr);
	QString password() const;
	void clearPassword();

private:
	QLineEdit* m_pw;
};

class ChangePasswordDialog : public QDialog
{
	Q_OBJECT
public:
	explicit ChangePasswordDialog(QWidget* parent = nullptr);
	QString oldPassword() const;
	QString newPassword() const;
	void clearPasswords();

private:
	void refresh();

	QLineEdit *m_old, *m_new1, *m_new2;
	QLabel* m_hint;
	QDialogButtonBox* m_buttons;
};

// Result of an import: notes and the plain-text files the user should delete by hand.
class ImportReportDialog : public QDialog
{
	Q_OBJECT
public:
	ImportReportDialog(const QStringList& notes, const QStringList& plainFiles, QWidget* parent = nullptr);
};

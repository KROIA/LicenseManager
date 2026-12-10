#include "Dialogs.h"

#include "ProjectStore.h"
#include "ToolRules.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QStandardPaths>
#include <QVBoxLayout>

using LicenseTool::ProjectStore;

namespace
{
	QLabel* label(const QString& text, const char* objectName = nullptr)
	{
		QLabel* l = new QLabel(text);
		l->setWordWrap(true);
		if (objectName)
			l->setObjectName(objectName);
		return l;
	}
	QLineEdit* passwordEdit()
	{
		QLineEdit* e = new QLineEdit;
		e->setEchoMode(QLineEdit::Password);
		return e;
	}
	void wipeEdit(QLineEdit* e)
	{
		QString t = e->text();
		e->setText(QString());   // drops the edit's reference and its undo history; t owns the buffer
		LicenseTool::wipeString(t);
	}
	QString passwordRule()
	{
		return QString("at least %1 characters").arg(ProjectStore::minPasswordLength);
	}
}

// ---------------------------------------------------------------- NewProjectDialog

NewProjectDialog::NewProjectDialog(const QString& startFolder, QWidget* parent)
	: QDialog(parent)
{
	setWindowTitle("New project");
	setMinimumWidth(600);
	m_folder = startFolder.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) : startFolder;

	m_name = new QLineEdit;
	m_name->setPlaceholderText("Name of your application");
	m_offline = new QCheckBox("Offline licenses (signed license files)");
	m_online = new QCheckBox("Online licenses (Cloudflare license server)");
	m_offline->setChecked(true);
	m_path = new QLineEdit;
	QPushButton* browse = new QPushButton("Browse...");
	m_pw1 = passwordEdit();
	m_pw2 = passwordEdit();

	QHBoxLayout* pathRow = new QHBoxLayout;
	pathRow->addWidget(m_path, 1);
	pathRow->addWidget(browse);

	QFormLayout* form = new QFormLayout;
	form->addRow("Application name", m_name);
	form->addRow("Modes", m_offline);
	form->addRow(QString(), m_online);
	form->addRow("Project file", pathRow);
	form->addRow("Password", m_pw1);
	form->addRow("Repeat password", m_pw2);

	QLabel* notice = label("The project file holds your private keys and customer data and is encrypted with this password. "
						   "There is no recovery: a lost password means lost keys and lost customer links. Keep a backup "
						   "of the file and the password in a safe place.", "muted");
	m_git = label("This folder lies inside a git working tree. Do not commit the project file to a repository.", "warn");
	m_hint = label(QString(), "muted");

	m_buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	m_buttons->button(QDialogButtonBox::Ok)->setText("Create project");
	m_buttons->button(QDialogButtonBox::Ok)->setObjectName("primary");

	QVBoxLayout* top = new QVBoxLayout(this);
	top->setContentsMargins(18, 16, 18, 14);
	top->setSpacing(10);
	top->addWidget(label("New project", "h1"));
	top->addLayout(form);
	top->addWidget(m_git);
	top->addWidget(notice);
	top->addWidget(m_hint);
	top->addWidget(m_buttons);

	// Stable names for the GUI tests.
	m_name->setObjectName("projName");
	m_offline->setObjectName("projOffline");
	m_online->setObjectName("projOnline");
	m_path->setObjectName("projPath");
	m_pw1->setObjectName("projPw1");
	m_pw2->setObjectName("projPw2");
	m_buttons->setObjectName("projButtons");
	m_hint->setProperty("testId", "projHint");
	m_git->setProperty("testId", "projGit");

	setTabOrder(m_name, m_offline);
	connect(m_name, &QLineEdit::textChanged, this, [this]() { if (!m_pathEdited) m_path->setText(LicenseTool::defaultProjectPath(m_folder, m_name->text())); });
	connect(m_path, &QLineEdit::textEdited, this, [this]() { m_pathEdited = true; });
	connect(m_path, &QLineEdit::textChanged, this, &NewProjectDialog::refresh);
	for (QLineEdit* e : {m_name, m_pw1, m_pw2})
		connect(e, &QLineEdit::textChanged, this, &NewProjectDialog::refresh);
	connect(m_offline, &QCheckBox::toggled, this, &NewProjectDialog::refresh);
	connect(m_online, &QCheckBox::toggled, this, &NewProjectDialog::refresh);
	connect(browse, &QPushButton::clicked, this, &NewProjectDialog::browse);
	connect(m_buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
	connect(m_buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	m_path->setText(LicenseTool::defaultProjectPath(m_folder, QString()));
	refresh();
}

void NewProjectDialog::setImported(const QString& name, bool offline, bool online)
{
	setWindowTitle("New project from import");
	m_name->setText(name);
	m_offline->setChecked(offline);
	m_online->setChecked(online);
	m_offline->setEnabled(false);
	m_online->setEnabled(false);
	refresh();
}

QString NewProjectDialog::name() const { return m_name->text().trimmed(); }
bool NewProjectDialog::offlineMode() const { return m_offline->isChecked(); }
bool NewProjectDialog::onlineMode() const { return m_online->isChecked(); }
QString NewProjectDialog::path() const { return QFileInfo(LicenseTool::withProjectSuffix(m_path->text().trimmed())).absoluteFilePath(); }
QString NewProjectDialog::password() const { return m_pw1->text(); }
void NewProjectDialog::clearPasswords() { wipeEdit(m_pw1); wipeEdit(m_pw2); }

void NewProjectDialog::browse()
{
	QString p = QFileDialog::getSaveFileName(this, "Project file", m_path->text(), "License project (*.lmproj)",
											 nullptr, QFileDialog::DontConfirmOverwrite);
	if (!p.isEmpty())
	{
		m_pathEdited = true;
		m_path->setText(p);
	}
}

void NewProjectDialog::refresh()
{
	QString problem;
	if (name().isEmpty())
		problem = "Enter the application name.";
	else if (!offlineMode() && !onlineMode())
		problem = "Choose at least one mode.";
	else if (m_path->text().trimmed().isEmpty())
		problem = "Choose the project file.";
	else if (m_pw1->text().size() < ProjectStore::minPasswordLength)
		problem = "The password needs " + passwordRule() + ".";
	else if (m_pw1->text() != m_pw2->text())
		problem = "The two passwords differ.";
	m_hint->setText(problem);
	m_buttons->button(QDialogButtonBox::Ok)->setEnabled(problem.isEmpty());
	m_git->setVisible(LicenseTool::isInsideGitWorkingTree(path()));
}

// ---------------------------------------------------------------- UnlockDialog

UnlockDialog::UnlockDialog(const QString& path, QWidget* parent)
	: QDialog(parent)
{
	setWindowTitle("Unlock project");
	setMinimumWidth(480);
	m_pw = passwordEdit();
	m_error = label(QString(), "crit");
	m_error->hide();
	QLabel* file = label(QFileInfo(path).fileName(), "project");
	QLabel* where = label(path, "muted");
	where->setToolTip(path);
	QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	buttons->button(QDialogButtonBox::Ok)->setText("Unlock");
	buttons->button(QDialogButtonBox::Ok)->setObjectName("primary");

	QVBoxLayout* top = new QVBoxLayout(this);
	top->setContentsMargins(18, 16, 18, 14);
	top->setSpacing(10);
	top->addWidget(label("Unlock project", "h1"));
	top->addWidget(file);
	top->addWidget(where);
	top->addWidget(label("Password", "h2"));
	top->addWidget(m_pw);
	top->addWidget(m_error);
	top->addWidget(buttons);
	m_pw->setObjectName("unlockPw");
	buttons->setObjectName("unlockButtons");
	m_error->setProperty("testId", "unlockError");
	connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	connect(m_pw, &QLineEdit::textChanged, this, [buttons](const QString& t) { buttons->button(QDialogButtonBox::Ok)->setEnabled(!t.isEmpty()); });
	buttons->button(QDialogButtonBox::Ok)->setEnabled(false);
	m_pw->setFocus();
}

QString UnlockDialog::password() const { return m_pw->text(); }
void UnlockDialog::clearPassword() { wipeEdit(m_pw); }

void UnlockDialog::showError(const QString& text)
{
	m_error->setText(text);
	m_error->show();
	clearPassword();
	m_pw->setFocus();
}

// ---------------------------------------------------------------- PasswordPromptDialog

PasswordPromptDialog::PasswordPromptDialog(const QString& title, const QString& text, QWidget* parent)
	: QDialog(parent)
{
	setWindowTitle(title);
	setMinimumWidth(480);
	m_pw = passwordEdit();
	m_pw->setObjectName("promptPw");
	QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	QVBoxLayout* top = new QVBoxLayout(this);
	top->setContentsMargins(18, 16, 18, 14);
	top->setSpacing(10);
	top->addWidget(label(text));
	top->addWidget(m_pw);
	top->addWidget(buttons);
	connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	m_pw->setFocus();
}

QString PasswordPromptDialog::password() const { return m_pw->text(); }
void PasswordPromptDialog::clearPassword() { wipeEdit(m_pw); }

// ---------------------------------------------------------------- ChangePasswordDialog

ChangePasswordDialog::ChangePasswordDialog(QWidget* parent)
	: QDialog(parent)
{
	setWindowTitle("Change password");
	setMinimumWidth(520);
	m_old = passwordEdit();
	m_new1 = passwordEdit();
	m_new2 = passwordEdit();
	m_hint = label(QString(), "muted");
	QFormLayout* form = new QFormLayout;
	form->addRow("Current password", m_old);
	form->addRow("New password", m_new1);
	form->addRow("Repeat new password", m_new2);
	m_buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	m_buttons->button(QDialogButtonBox::Ok)->setText("Change password");
	m_buttons->button(QDialogButtonBox::Ok)->setObjectName("primary");

	QVBoxLayout* top = new QVBoxLayout(this);
	top->setContentsMargins(18, 16, 18, 14);
	top->setSpacing(10);
	top->addWidget(label("Change password", "h1"));
	top->addLayout(form);
	top->addWidget(label("The project file is encrypted again and its .bak copy is replaced. Backups exported earlier "
						 "still open with the old password. There is no recovery for a lost password.", "muted"));
	top->addWidget(m_hint);
	top->addWidget(m_buttons);
	for (QLineEdit* e : {m_old, m_new1, m_new2})
		connect(e, &QLineEdit::textChanged, this, &ChangePasswordDialog::refresh);
	connect(m_buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
	connect(m_buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	refresh();
}

QString ChangePasswordDialog::oldPassword() const { return m_old->text(); }
QString ChangePasswordDialog::newPassword() const { return m_new1->text(); }
void ChangePasswordDialog::clearPasswords() { wipeEdit(m_old); wipeEdit(m_new1); wipeEdit(m_new2); }

void ChangePasswordDialog::refresh()
{
	QString problem;
	if (m_old->text().isEmpty())
		problem = "Enter the current password.";
	else if (m_new1->text().size() < ProjectStore::minPasswordLength)
		problem = "The new password needs " + passwordRule() + ".";
	else if (m_new1->text() != m_new2->text())
		problem = "The two new passwords differ.";
	m_hint->setText(problem);
	m_buttons->button(QDialogButtonBox::Ok)->setEnabled(problem.isEmpty());
}

// ---------------------------------------------------------------- ImportReportDialog

ImportReportDialog::ImportReportDialog(const QStringList& notes, const QStringList& plainFiles, QWidget* parent)
	: QDialog(parent)
{
	setWindowTitle("Import result");
	setMinimumSize(640, 460);
	QListWidget* noteList = new QListWidget;
	noteList->addItems(notes.isEmpty() ? QStringList{"No notes."} : notes);
	QListWidget* fileList = new QListWidget;
	fileList->addItems(plainFiles.isEmpty() ? QStringList{"None."} : plainFiles);
	QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	buttons->button(QDialogButtonBox::Ok)->setText("Continue...");
	buttons->button(QDialogButtonBox::Ok)->setObjectName("primary");

	QVBoxLayout* top = new QVBoxLayout(this);
	top->setContentsMargins(18, 16, 18, 14);
	top->setSpacing(8);
	top->addWidget(label("Import result", "h1"));
	top->addWidget(label("Notes", "h2"));
	top->addWidget(noteList, 1);
	top->addWidget(label("Plain-text files to delete", "h2"));
	top->addWidget(label("These files hold secrets in plain text. The tool deletes nothing: delete them by hand once the "
						 "new encrypted project is created and you have checked it.", "muted"));
	top->addWidget(fileList, 1);
	top->addWidget(label("Continue to choose the project file and password.", "muted"));
	top->addWidget(buttons);
	connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
}

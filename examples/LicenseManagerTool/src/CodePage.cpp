#include "CodePage.h"

#include "CodeGen.h"
#include "PageUtil.h"
#include "Session.h"

#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QVBoxLayout>

using namespace LicenseTool;
using PageUtil::label;

CodePage::CodePage(Session* session, QWidget* parent)
	: QFrame(parent), m_session(session)
{
	setObjectName("page");
	m_fileName = new QLineEdit;
	m_fileName->setAccessibleName("Header file name");
	m_namespace = new QLineEdit;
	m_namespace->setAccessibleName("Namespace");
	m_error = label(QString(), "muted");
	m_problems = label(QString(), "crit");
	m_saved = label(QString(), "muted");
	m_saved->setTextInteractionFlags(Qt::TextSelectableByMouse);
	m_outOfDate = label("The C++ code is out of date: settings, properties or keys changed since you copied or saved it. Copy or save it again and rebuild your application.", "warn");
	m_outOfDate->setProperty("testId", "codeOutOfDate");

	const QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
	auto code = [&mono](const QString& name) {
		QPlainTextEdit* e = new QPlainTextEdit;
		e->setReadOnly(true);
		e->setLineWrapMode(QPlainTextEdit::NoWrap);
		e->setFont(mono);
		e->setTabStopDistance(4 * QFontMetricsF(mono).horizontalAdvance(QLatin1Char(' ')));
		e->setAccessibleName(name);
		return e;
	};
	m_header = code("Generated header");
	m_usage = code("Usage example");

	m_copyHeader = new QPushButton("Copy header");
	m_save = new QPushButton("Save to...");
	m_save->setObjectName("primary");
	m_copyHeader->setObjectName("codeCopyHeader");
	QPushButton* copyUsage = new QPushButton("Copy");

	QFormLayout* form = new QFormLayout;
	form->setHorizontalSpacing(16);
	form->addRow("Header file name", m_fileName);
	form->addRow("Namespace", m_namespace);
	m_fileName->setMaximumWidth(280);
	m_namespace->setMaximumWidth(280);

	QHBoxLayout* bar = new QHBoxLayout;
	bar->addWidget(m_saved, 1);
	bar->addWidget(m_copyHeader);
	bar->addWidget(m_save);
	QHBoxLayout* usageBar = new QHBoxLayout;
	usageBar->addWidget(label("Usage example", nullptr, false), 1);
	usageBar->addWidget(copyUsage);

	QVBoxLayout* top = new QVBoxLayout(this);
	top->setContentsMargins(20, 16, 20, 16);
	QLabel* h = label("Code", "h1", false);
	top->addWidget(h);
	top->addWidget(label("The header for your application. It holds public data only: public keys, server URL, the hardware and check settings of the Checks page, and property functions.", "muted"));
	top->addLayout(form);
	top->addWidget(m_error);
	top->addWidget(m_problems);
	top->addWidget(m_outOfDate);
	top->addLayout(bar);
	top->addWidget(m_header, 3);
	top->addLayout(usageBar);
	top->addWidget(m_usage, 2);

	connect(m_fileName, &QLineEdit::editingFinished, this, &CodePage::applySettings);
	connect(m_namespace, &QLineEdit::editingFinished, this, &CodePage::applySettings);
	connect(m_save, &QPushButton::clicked, this, &CodePage::saveHeader);
	connect(m_copyHeader, &QPushButton::clicked, this, [this]() {
		QGuiApplication::clipboard()->setText(m_header->toPlainText());
		if (m_session->isOpen() && recordCodeTaken(m_session->document()))
			m_session->markChanged();
	});
	connect(copyUsage, &QPushButton::clicked, this, [this]() { QGuiApplication::clipboard()->setText(m_usage->toPlainText()); });
	connect(session, &Session::opened, this, &CodePage::refresh);
	connect(session, &Session::changed, this, &CodePage::refresh);
	connect(session, &Session::closed, this, &CodePage::refresh);
	refresh();
}

void CodePage::refresh()
{
	if (!m_session->isOpen())
	{
		m_fileName->clear();
		m_namespace->clear();
		m_header->clear();
		m_usage->clear();
		m_saved->clear();
		m_error->clear();
		m_problems->clear();
		m_outOfDate->hide();
		m_copyHeader->setEnabled(false);
		m_save->setEnabled(false);
		return;
	}
	const ProjectDocument& d = m_session->document();
	if (!m_fileName->hasFocus())
		m_fileName->setText(d.codegenFileName);
	if (!m_namespace->hasFocus())
		m_namespace->setText(d.codegenNamespace);
	const QStringList problems = codegenProblems(d);
	m_problems->setText(problems.join("\n"));
	m_copyHeader->setEnabled(problems.isEmpty());
	m_save->setEnabled(problems.isEmpty());
	m_outOfDate->setVisible(false);
	if (problems.isEmpty())
	{
		m_header->setPlainText(generateLicenseConfig(d));
		const QString hash = codeHashOf(d);
		m_outOfDate->setVisible(!d.codeHash.isEmpty() && hash != d.codeHash);   // no snapshot: nothing to compare with
		m_usage->setPlainText(generateUsageExample(d));
	}
	else
	{
		m_header->setPlainText("Nothing is generated until the problems above are fixed.");
		m_usage->clear();
	}
	// Stored UTC without a zone suffix (like lastBackup).
	const QDateTime t = QDateTime::fromString(d.codegenLastSavedAt + "Z", Qt::ISODate).toUTC();
	if (!d.codegenLastSavedPath.isEmpty())
		m_saved->setText(QString("Last saved: %1 (%2)").arg(QDir::toNativeSeparators(d.codegenLastSavedPath), t.isValid() ? t.toLocalTime().toString("yyyy-MM-dd HH:mm") : QString("time unknown")));
	else if (!d.codegenSaveDir.isEmpty())
		m_saved->setText("Save folder: " + QDir::toNativeSeparators(d.codegenSaveDir));
	else
		m_saved->setText("Not saved yet.");
}

void CodePage::applySettings()
{
	if (!m_session->isOpen())
		return;
	ProjectDocument& d = m_session->document();
	const QString name = m_fileName->text().trimmed(), ns = m_namespace->text().trimmed();
	QStringList problems;
	if (!isValidHeaderName(name))
		problems << "The file name may contain letters, digits, '_', '-' and '.', and must end in .h or .hpp.";
	if (!isValidCppNamespace(ns))
		problems << "The namespace must be a C++ identifier (letters, digits, '_'; not starting with a digit; no \"__\"; not a keyword).";
	m_error->setText(problems.join(" "));
	if (!problems.isEmpty())
		return;   // the fields keep the wrong text so it can be corrected; the project keeps the last valid values
	if (name != d.codegenFileName || ns != d.codegenNamespace)
	{
		d.codegenFileName = name;
		d.codegenNamespace = ns;
		m_session->markChanged();
	}
}

void CodePage::saveHeader()
{
	if (!m_session->isOpen())
		return;
	applySettings();
	if (!m_error->text().isEmpty())
		return;
	ProjectDocument& d = m_session->document();
	if (!codegenProblems(d).isEmpty())
		return;
	QString start = d.codegenFileName;
	if (!d.codegenSaveDir.isEmpty() && QFileInfo(d.codegenSaveDir).isDir())
		start = QDir(d.codegenSaveDir).filePath(d.codegenFileName);
	const QString path = QFileDialog::getSaveFileName(this, "Save generated header", start, "C++ header (*.h *.hpp);;All files (*)");
	if (path.isEmpty())
		return;
	QSaveFile file(path);
	if (!file.open(QIODevice::WriteOnly) || file.write(generateLicenseConfig(d).toUtf8()) < 0 || !file.commit())
	{
		QMessageBox::warning(this, "Save failed", "Could not write " + QDir::toNativeSeparators(path) + ": " + file.errorString());
		return;
	}
	// Remember folder, file name and time in the project; mark it changed only when something differs.
	const QStringList before{d.codegenSaveDir, d.codegenLastSavedPath, d.codegenLastSavedAt, d.codegenFileName};
	const bool recorded = recordCodeTaken(d);
	d.codegenSaveDir = QFileInfo(path).absolutePath();
	d.codegenLastSavedPath = QFileInfo(path).absoluteFilePath();
	d.codegenLastSavedAt = QDateTime::currentDateTimeUtc().toString("yyyy-MM-ddTHH:mm:ss");
	if (isValidHeaderName(QFileInfo(path).fileName()))
		d.codegenFileName = QFileInfo(path).fileName();
	if (recorded || before != QStringList{d.codegenSaveDir, d.codegenLastSavedPath, d.codegenLastSavedAt, d.codegenFileName})
		m_session->markChanged();   // also refreshes the page
}

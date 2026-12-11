#pragma once
// Dialogs of the online view (spec 7.3, 9.2, 15). They collect input; the page runs the calls.

#include "ProjectModel.h"

#include <QDialog>
#include <QMap>

class QCheckBox;
class QComboBox;
class QDialogButtonBox;
class QLabel;
class QLineEdit;
class QSpinBox;

namespace OnlineTexts
{
	// The three texts of spec 7.3 next to the online actions.
	QString offlinePc(int leaseDays);
	QString lowerSeats();
	QString freeSeat();
}

// Advanced override: the folder server/cloudflare to run the scripts from instead of the embedded ones. The full path is
// confirmed here. Result UseBuiltIn: go back to the embedded scripts.
class ScriptsFolderDialog : public QDialog
{
	Q_OBJECT
public:
	ScriptsFolderDialog(const QString& candidate, QWidget* parent = nullptr);
	static const int UseBuiltIn = 2;
	QString path() const;

private:
	void refresh();
	void browse();

	QLineEdit* m_path;
	QLabel* m_state;
	QDialogButtonBox* m_buttons;
};

class SeatsDialog : public QDialog
{
	Q_OBJECT
public:
	SeatsDialog(int current, int inUse, QWidget* parent = nullptr);
	int seats() const;

private:
	QSpinBox* m_seats;
};

class ValidityDialog : public QDialog
{
	Q_OBJECT
public:
	// Text of the dates as the server holds them (empty = open).
	ValidityDialog(const QString& from, const QString& until, int leaseDays, QWidget* parent = nullptr);
	QString from() const;
	QString until() const;

private:
	QLineEdit *m_from, *m_until;
};

// One property for all online licenses on the server.
class ApplyPropertyDialog : public QDialog
{
	Q_OBJECT
public:
	ApplyPropertyDialog(const LicenseTool::ProjectDocument& doc, int licenseCount, QWidget* parent = nullptr);
	QMap<QString, QString> merge() const;
	QStringList remove() const;
	QString summary() const;   // "key = value" or "remove key"

private:
	void refresh();

	const LicenseTool::ProjectDocument& m_doc;
	QComboBox* m_prop;
	QCheckBox *m_box, *m_remove;
	QLineEdit* m_edit;
};

// Lease days and release limit of the server (spec 10 "Change settings").
class ServerSettingsDialog : public QDialog
{
	Q_OBJECT
public:
	ServerSettingsDialog(const QString& instance, int leaseDays, int maxReleases, int logMaxRows, QWidget* parent = nullptr);
	int leaseDays() const;
	int maxReleases() const;
	int logMaxRows() const;

private:
	QSpinBox *m_lease, *m_releases, *m_logRows;
	QLabel* m_logSize;
};

// Typed confirmation of the instance name before the server is deleted.
class DeleteServerDialog : public QDialog
{
	Q_OBJECT
public:
	DeleteServerDialog(const QString& instance, QWidget* parent = nullptr);

private:
	QLineEdit* m_typed;
};

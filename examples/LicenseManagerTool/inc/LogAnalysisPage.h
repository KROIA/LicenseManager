#pragma once
// Log analysis page (LM-63): charts of the request log and the automatic license-abuse findings.

#include "LogAnalysis.h"

#include <QFrame>

class OnlineAdmin;
class QComboBox;
class QLabel;
class QListWidget;
class QPushButton;
class QTableWidget;
class QTimer;
class Session;
class LogTimelineChart;
class PcUsageChart;

class LogAnalysisPage : public QFrame
{
	Q_OBJECT
public:
	LogAnalysisPage(Session* session, OnlineAdmin* online, QWidget* parent = nullptr);
	// The analysis of the shown data (tests and screenshots).
	const LicenseTool::LogAnalysis& analysis() const { return m_analysis; }
	void selectLicense(const QString& hash);   // the PC usage chart shows this license
	void refreshNow();

protected:
	void showEvent(QShowEvent* event) override;

private:
	void schedule();
	void showPcs();
	bool dark() const;
	QString nameOf(const QString& hash) const;

	Session* m_session;
	OnlineAdmin* m_online;
	QLabel *m_status, *m_pcTitle;
	QComboBox *m_range, *m_license;
	QPushButton* m_refresh;
	QListWidget* m_findings;
	QTableWidget* m_table;
	LogTimelineChart* m_timeline;
	PcUsageChart* m_pcs;
	QTimer* m_timer;
	bool m_dirty = true;
	QString m_selected;
	QMap<QString, QString> m_names;
	LicenseTool::LogAnalysis m_analysis;
};

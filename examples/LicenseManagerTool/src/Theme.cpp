#include "Theme.h"

#include <QApplication>
#include <QMap>
#include <QPalette>
#include <QString>
#include <QStyleFactory>

namespace Theme
{
	// One table for both themes: the mockup's :root variables.
	static QMap<QString, QString> tokens(bool dark)
	{
		if (dark)
			return {{"bg", "#12181d"}, {"surface", "#1a2229"}, {"ink", "#e3eaef"}, {"muted", "#92a3b1"},
					{"line", "#35434e"}, {"accent", "#4fc3d0"}, {"good", "#5fcf8e"}, {"warn", "#e6b04a"},
					{"crit", "#ff7b72"}, {"onaccent", "#12181d"}, {"navbg", "#182830"}};
		return {{"bg", "#e8ecef"}, {"surface", "#fbfcfd"}, {"ink", "#17212b"}, {"muted", "#566675"},
				{"line", "#c3ccd4"}, {"accent", "#0b6e7a"}, {"good", "#1b7544"}, {"warn", "#85560a"},
				{"crit", "#b3261e"}, {"onaccent", "#fbfcfd"}, {"navbg", "#dde8ec"}};
	}

	static const char* kSheet = R"(
QWidget { font-family: "Segoe UI", sans-serif; font-size: 13px; color: @ink@; }
QWidget:disabled { color: @muted@; }
QMainWindow, QDialog { background: @bg@; }
QMenuBar { background: @surface@; border-bottom: 1px solid @line@; }
QMenuBar::item { padding: 4px 10px; background: transparent; }
QMenuBar::item:selected { background: @bg@; border: 1px solid @accent@; }
QMenu { background: @surface@; border: 1px solid @line@; }
QMenu::item { padding: 4px 24px; }
QMenu::item:selected { background: @accent@; color: @onaccent@; }
QStatusBar { background: @surface@; border-top: 1px solid @line@; font-size: 12px; color: @muted@; }
QStatusBar QLabel { color: @muted@; font-size: 12px; }
QToolTip { background: @surface@; color: @ink@; border: 1px solid @line@; }

QPushButton { padding: 4px 12px; border: 1px solid @line@; border-radius: 3px; background: @surface@; }
QPushButton:hover { border-color: @accent@; }
QPushButton:focus { border: 2px solid @accent@; padding: 3px 11px; }
QPushButton:disabled { color: @muted@; background: @bg@; }
QPushButton#primary { background: @accent@; border-color: @accent@; color: @onaccent@; font-weight: 600; }
QPushButton#primary:disabled { background: @bg@; border-color: @line@; color: @muted@; font-weight: 400; }
QPushButton#primary:focus { border: 2px solid @ink@; padding: 3px 11px; }

QLineEdit { padding: 3px 6px; border: 1px solid @line@; border-radius: 3px; background: @surface@; selection-background-color: @accent@; selection-color: @onaccent@; }
QLineEdit:focus { border: 2px solid @accent@; padding: 2px 5px; }
QLineEdit:disabled { background: @bg@; }
QCheckBox { border: 1px solid transparent; padding: 1px 3px; spacing: 6px; }
QCheckBox[codeChanged="true"], QComboBox[codeChanged="true"], QLineEdit[codeChanged="true"] { border: 1px solid @warn@; color: @warn@; }
QCheckBox:focus { border: 1px dashed @accent@; }

QListWidget, QPlainTextEdit { border: 1px solid @line@; background: @surface@; }
QListWidget:focus, QPlainTextEdit:focus { border: 2px solid @accent@; }
QListWidget::item { padding: 4px 6px; }
QListWidget::item:selected { background: @accent@; color: @onaccent@; }

QLabel#h1 { font-size: 20px; font-weight: 600; }
QLabel#h2 { font-size: 11.5px; font-weight: 700; color: @muted@; }
QLabel#muted { color: @muted@; }
QLabel#mono { font-family: Consolas, monospace; font-size: 12px; }
QLabel#warn { color: @warn@; font-weight: 600; }
QLabel#crit { color: @crit@; font-weight: 600; }
QLabel#chip, QLabel#chipWarn { padding: 0 7px; border: 1px solid @muted@; border-radius: 3px; font-size: 11.5px; font-weight: 600; color: @muted@; background: @surface@; }
QLabel#chipWarn { color: @warn@; border-color: @warn@; }

QTableWidget { border: 1px solid @line@; background: @surface@; gridline-color: @line@; }
QTableWidget:focus { border: 2px solid @accent@; }
QTableWidget::item { padding: 3px 6px; border-bottom: 1px solid @line@; }
QTableWidget::item:selected { background: @accent@; color: @onaccent@; }
QHeaderView::section { background: @bg@; color: @ink@; border: 0; border-bottom: 1px solid @line@; border-right: 1px solid @line@; padding: 4px 8px; font-weight: 700; }
QTabWidget::pane { border: 1px solid @line@; background: @surface@; }
QTabBar::tab { padding: 6px 14px; border: 1px solid @line@; border-bottom: 0; background: @bg@; }
QTabBar::tab:selected { background: @surface@; border-top: 3px solid @accent@; }
QTabBar::tab:focus { border: 2px solid @accent@; }
QComboBox, QSpinBox { padding: 2px 6px; border: 1px solid @line@; border-radius: 3px; background: @surface@; }
QComboBox:focus, QSpinBox:focus { border: 2px solid @accent@; }
QPlainTextEdit { padding: 3px; }
QRadioButton { border: 1px solid transparent; padding: 1px 3px; }
QRadioButton::indicator { width: 12px; height: 12px; border: 2px solid @ink@; border-radius: 8px; background: @surface@; }
QRadioButton::indicator:checked { background: @accent@; border: 2px solid @ink@; }
QRadioButton:focus { border: 1px dashed @accent@; }
QScrollArea { background: @surface@; }
QScrollArea > QWidget > QWidget { background: @surface@; }
QFrame#topbar { background: @surface@; border-bottom: 1px solid @line@; }
QLabel#project { font-size: 14px; font-weight: 600; }
QListWidget#nav { background: @navbg@; border: 0; border-right: 1px solid @line@; padding-top: 8px; }
QListWidget#nav::item { padding: 7px 14px; border-left: 3px solid transparent; font-size: 13.5px; }
QListWidget#nav::item:selected { background: @surface@; color: @ink@; border-left: 3px solid @accent@; font-weight: 700; }
QListWidget#nav:focus { border: 2px solid @accent@; }
QFrame#banner { background: @surface@; border-bottom: 2px solid @warn@; }
QFrame#page { background: @surface@; }
QFrame#card { background: @surface@; border: 1px solid @line@; }
)";

	QColor color(const QString& token, bool dark) { return QColor(tokens(dark).value(token)); }

	void apply(QApplication& app, bool dark)
	{
		const QMap<QString, QString> t = tokens(dark);
		app.setStyle(QStyleFactory::create("Fusion"));
		QPalette p;
		p.setColor(QPalette::Window, t["bg"]);
		p.setColor(QPalette::WindowText, t["ink"]);
		p.setColor(QPalette::Base, t["surface"]);
		p.setColor(QPalette::AlternateBase, t["bg"]);
		p.setColor(QPalette::Text, t["ink"]);
		p.setColor(QPalette::Button, t["surface"]);
		p.setColor(QPalette::ButtonText, t["ink"]);
		p.setColor(QPalette::Highlight, t["accent"]);
		p.setColor(QPalette::HighlightedText, t["onaccent"]);
		p.setColor(QPalette::PlaceholderText, t["muted"]);
		p.setColor(QPalette::ToolTipBase, t["surface"]);
		p.setColor(QPalette::ToolTipText, t["ink"]);
		p.setColor(QPalette::Disabled, QPalette::WindowText, t["muted"]);
		p.setColor(QPalette::Disabled, QPalette::Text, t["muted"]);
		p.setColor(QPalette::Disabled, QPalette::ButtonText, t["muted"]);
		app.setPalette(p);

		QString sheet = QString::fromLatin1(kSheet);
		for (auto it = t.constBegin(); it != t.constEnd(); ++it)
			sheet.replace("@" + it.key() + "@", it.value());
		app.setStyleSheet(sheet);
	}
}

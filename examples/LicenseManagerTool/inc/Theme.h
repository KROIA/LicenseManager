#pragma once
// Colour and type tokens of the tool (from the design mockup), light and dark.

#include <QColor>
#include <QString>

class QApplication;

namespace Theme
{
	// Applies Fusion style, palette and style sheet built from the token table.
	void apply(QApplication& app, bool dark);
	// One token of the table (bg, surface, ink, muted, line, accent, good, warn, crit) for the custom-painted charts.
	QColor color(const QString& token, bool dark);
}

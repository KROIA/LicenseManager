#pragma once
// Colour and type tokens of the tool (from the design mockup), light and dark.

class QApplication;

namespace Theme
{
	// Applies Fusion style, palette and style sheet built from the token table.
	void apply(QApplication& app, bool dark);
}

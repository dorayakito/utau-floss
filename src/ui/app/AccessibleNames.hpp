// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Names for screen readers (VoiceOver, Narrator, Orca). A button that shows only a sign or a letter
// ("M", "S", "FX", "↻") and a slider or spin box with no name of their own are named after the first
// line of their tooltip, and follow it when it changes. A name given in the code is left alone.

#include <QString>

class QApplication;
class QWidget;

namespace utau::ui {

void installAccessibleNames(QApplication& app);

/// The name `w` gets from its tooltip, or empty when it keeps the one it has.
QString accessibleNameFromToolTip(const QWidget* w);

} // namespace utau::ui

// SPDX-License-Identifier: GPL-3.0-or-later
// The windows of the desktop, laid out again for a phone: one column as wide as the screen, tabs as a
// list of sections, controls the size of a finger, and the buttons always at the bottom.
#pragma once

#include <QSize>

class QDialog;

namespace utau::ui {

/// Lays `dialog` out for a screen of this size, once, before it is shown. A short one becomes a card (it
/// keeps the height it needs); the others take the whole screen. False when it has no layout to change.
bool layOutForPhone(QDialog* dialog, const QSize& screen);

/// The Back key inside a dialog: from a section to the list of them. False when there is nothing to go
/// back to but the end of the dialog.
bool phoneDialogBack(QDialog* dialog);

/// Whether layOutForPhone made it take the whole screen.
bool fillsPhoneScreen(const QDialog* dialog);

} // namespace utau::ui

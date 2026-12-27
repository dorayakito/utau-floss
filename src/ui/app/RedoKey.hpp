// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Ctrl+Y and Ctrl+Shift+Z both redo, on every system. Qt gives each system only its own: on macOS
// Cmd+Shift+Z alone, so Cmd+Y did nothing there.

#include <QKeySequence>
#include <QList>

class QApplication;

namespace utau::ui {

/// The system's own redo keys first (the one menus show), then those of the two it lacks.
QList<QKeySequence> redoShortcuts();

/// Whatever has the focus (a text box, the .frq table) takes Ctrl+Y as the system's redo key.
void installRedoKey(QApplication& app);

} // namespace utau::ui

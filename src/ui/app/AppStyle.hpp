// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Look of the window: fonts, controls, and the colors that the current theme gives them.

#include <QColor>
#include <QFont>
#include <QPixmap>
#include <QString>

class QApplication;

namespace utau::core { struct ColorTheme; }

namespace utau::ui {

struct Look {
    QColor window, toolbar, panel, control, field; ///< Surfaces
    QColor ink, dim;                               ///< Text
    QColor toolbarInk;                             ///< Secondary text over the toolbar
    QColor accent, onAccent;                       ///< Highlight, and text over it
    QColor tint, onTint;                           ///< Surface of what is checked, and text over it
    QColor hover, border, edge, line;              ///< From the strongest line to the faintest
    QColor left, right;                            ///< The two sides of a junction, in charts
    bool dark = false;
};

/// The current one. Read it when painting: it changes with the theme.
const Look& look();

/// Colors the whole window. An automatic theme follows the light or dark mode of the system, title
/// bar included; a chosen one sets its own.
void applyLook(QApplication& app, const core::ColorTheme& theme, bool automatic);

/// Whether the system (not the theme) is in dark mode.
bool systemIsDark();

/// A voicebank's picture as a rounded square of `size` logical pixels, cropped to fill it; null when
/// the file cannot be read. Kept in QPixmapCache.
QPixmap bankPicture(const QString& path, int size, double devicePixelRatio);

/// Interface font. `pixels` may be fractional; `strong` is semibold.
QFont uiFont(double pixels, bool strong = false);

/// Sets style and font, once; applyLook() does the colors. Widgets take their look from the object
/// name: "primary", "toggle" (tinted when checked), "segment", "segmentLeft", "segmentRight", "dim"
/// and "toolbarText" (secondary text), "separator".
void applyAppStyle(QApplication& app);

} // namespace utau::ui

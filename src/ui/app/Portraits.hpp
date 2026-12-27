// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QImage>
#include <QPixmap>
#include <QString>

namespace utau::ui {

/// Makes the flat background of a picture without transparency (a BMP) transparent: the pixels of
/// the top left corner's color that reach the border. Inside the figure that color stays.
QImage cutBackground(const QImage& picture);

/// `now` over `old` in the size of `now`, whatever the pixel ratio of each. `amount`: 0 (all `old`) to 1 (`now` alone).
QPixmap fadePicture(const QPixmap& old, const QPixmap& now, double amount);

} // namespace utau::ui

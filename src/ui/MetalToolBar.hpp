// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QLinearGradient>
#include <QPainter>
#include <QToolBar>

namespace utau::ui {

/// Tool bar with the brushed metal look of the classic UTAU: light at the top, a darker band at the
/// bottom. On a dark desktop the metal is dark too, so that the texts stay readable.
class MetalToolBar : public QToolBar {
public:
    using QToolBar::QToolBar;

protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        const bool dark = palette().color(QPalette::Window).lightnessF() < 0.5;
        const auto gray = [dark](int light, int night) {
            const int v = dark ? night : light;
            return QColor(v, v, dark ? v + 3 : v);
        };
        QLinearGradient metal(0, 0, 0, height());
        metal.setColorAt(0.00, gray(252, 96));
        metal.setColorAt(0.10, gray(238, 80));
        metal.setColorAt(0.45, gray(224, 66));
        metal.setColorAt(0.52, gray(212, 58));
        metal.setColorAt(0.92, gray(188, 44));
        metal.setColorAt(1.00, gray(172, 36));
        QPainter p(this);
        p.fillRect(rect(), metal);
        // Edges: light catches the top, and the bottom casts a shadow over the piano roll.
        p.fillRect(QRect(0, 0, width(), 1), gray(255, 122));
        p.fillRect(QRect(0, height() - 2, width(), 1), gray(214, 58));
        p.fillRect(QRect(0, height() - 1, width(), 1), gray(130, 18));
    }
};

} // namespace utau::ui

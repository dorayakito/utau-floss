// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "ui/app/AppStyle.hpp"

#include <QLinearGradient>
#include <QPainter>
#include <QWidget>

#include <algorithm>
#include <utility>

namespace utau::ui {

/// The strip of tools, with the brushed metal look of the classic UTAU: light at the top, a darker
/// band at the bottom.
class MetalToolBar : public QWidget {
public:
    using QWidget::QWidget;

protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        // Lighter at the top and darker at the bottom than the theme's color, less so on dark ones.
        const QColor base = look().toolbar;
        const double depth = look().dark ? 0.45 : 1.0;
        const auto shade = [&](int by) {
            const auto channel = [&](int v) { return std::clamp(v + static_cast<int>(by * depth), 0, 255); };
            return QColor(channel(base.red()), channel(base.green()), channel(base.blue()));
        };
        QLinearGradient metal(0, 0, 0, height());
        for (const auto& [at, by] : {std::pair(0.0, 28), {0.1, 14}, {0.45, 0}, {0.52, -12}, {0.92, -36}, {1.0, -52}}) {
            metal.setColorAt(at, shade(by));
        }
        QPainter p(this);
        p.fillRect(rect(), metal);
        p.fillRect(QRect(0, height() - 1, width(), 1), shade(-94));
    }
};

} // namespace utau::ui

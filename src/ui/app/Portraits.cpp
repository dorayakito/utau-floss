// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/app/Portraits.hpp"

#include <cstdlib>
#include <utility>
#include <vector>

namespace utau::ui {

QImage cutBackground(const QImage& picture) {
    if (picture.isNull() || picture.hasAlphaChannel()) return picture;
    QImage out = picture.convertToFormat(QImage::Format_ARGB32);
    const int w = out.width(), h = out.height();
    const QRgb back = out.pixel(0, 0);
    const auto close = [back](QRgb c) {
        return qAlpha(c) != 0 && std::abs(qRed(c) - qRed(back)) <= 12 && std::abs(qGreen(c) - qGreen(back)) <= 12 &&
               std::abs(qBlue(c) - qBlue(back)) <= 12;
    };
    std::vector<std::pair<int, int>> todo;
    const auto clear = [&](int x, int y) {
        if (x < 0 || y < 0 || x >= w || y >= h) return;
        QRgb& pixel = reinterpret_cast<QRgb*>(out.scanLine(y))[x];
        if (!close(pixel)) return;
        pixel = 0;
        todo.emplace_back(x, y);
    };
    for (int x = 0; x < w; ++x) { clear(x, 0); clear(x, h - 1); }
    for (int y = 0; y < h; ++y) { clear(0, y); clear(w - 1, y); }
    while (!todo.empty()) {
        const auto [x, y] = todo.back();
        todo.pop_back();
        clear(x + 1, y);
        clear(x - 1, y);
        clear(x, y + 1);
        clear(x, y - 1);
    }
    return out;
}

} // namespace utau::ui

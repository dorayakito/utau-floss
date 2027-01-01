// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/app/Portraits.hpp"

#include <QPainter>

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

QPixmap fadePicture(const QPixmap& old, const QPixmap& now, double amount) {
    if (amount >= 1.0) return now; // nothing of the old one stays, not even behind a see-through part
    if (now.isNull()) return now; // a picture that did not load: nothing to paint on
    QPixmap mixed(now.size());
    mixed.setDevicePixelRatio(now.devicePixelRatio());
    mixed.fill(Qt::transparent);
    const QRectF whole(QPointF(0, 0), now.deviceIndependentSize());
    QPainter p(&mixed);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.drawPixmap(whole, old, QRectF(old.rect())); // whole underneath, so the face never turns see-through
    p.setOpacity(amount);
    p.drawPixmap(whole, now, QRectF(now.rect()));
    return mixed;
}

} // namespace utau::ui

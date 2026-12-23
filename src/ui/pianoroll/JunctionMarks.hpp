// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Colors and icons of the junctions, shared by the piano roll and the Junctions panel.

#include "audio/analysis/JunctionAnalysis.hpp"

#include <QColor>
#include <QPainter>
#include <QPainterPath>

namespace utau::ui {

struct MarkColors { QColor review, missing, good, sign; };

/// Brighter over a dark background.
inline MarkColors markColors(bool dark) {
    if (dark) return {QColor(0xF0, 0xA0, 0x4B), QColor(0xFF, 0x7A, 0x6B), QColor(0x7C, 0xC4, 0x96), QColor(0x1C, 0x14, 0x0C)};
    return {QColor(0xA8, 0x54, 0x00), QColor(0xC2, 0x2A, 0x1C), QColor(0x3F, 0x73, 0x50), Qt::white};
}

inline QColor markColor(audio::JunctionKind kind, bool dark) {
    const MarkColors c = markColors(dark);
    return kind == audio::JunctionKind::Good ? c.good : kind == audio::JunctionKind::Missing ? c.missing : c.review;
}

/// An 18 px badge: a diamond with a sign of the problem, or a red cross for a missing sample.
inline void drawJunctionIcon(QPainter& p, const QPointF& c, audio::JunctionKind kind, bool dark) {
    using Kind = audio::JunctionKind;
    if (kind == Kind::Good) return;
    const MarkColors colors = markColors(dark);
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.translate(c);
    p.setPen(Qt::NoPen);
    if (kind == Kind::Missing) {
        p.setBrush(colors.missing);
        p.drawEllipse(QPointF(0, 0), 8.0, 8.0);
        p.setPen(QPen(colors.sign, 1.8));
        p.drawLine(QPointF(-3, -3), QPointF(3, 3));
        p.drawLine(QPointF(3, -3), QPointF(-3, 3));
        p.restore();
        return;
    }
    p.setBrush(colors.review);
    p.drawPolygon(QPolygonF({{0, -9}, {9, 0}, {0, 9}, {-9, 0}}));
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(colors.sign, kind == Kind::Volume ? 1.6 : 1.5));
    if (kind == Kind::Volume) {
        p.drawLine(QPointF(-3, 3), QPointF(-3, 0));
        p.drawLine(QPointF(0, 3), QPointF(0, -2));
        p.drawLine(QPointF(3, 3), QPointF(3, -4));
    } else if (kind == Kind::Pitch) {
        p.drawPolyline(QPolygonF({{-4, 2.5}, {-0.5, 2.5}, {-0.5, -2.5}, {4, -2.5}}));
    } else {
        QPainterPath wave(QPointF(-4, 0));
        wave.quadTo(-2, -5, 0, 0);
        wave.quadTo(2, 5, 4, 0);
        p.drawPath(wave);
    }
    p.restore();
}

} // namespace utau::ui

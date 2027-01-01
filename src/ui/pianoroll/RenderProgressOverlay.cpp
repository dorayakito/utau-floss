// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/pianoroll/RenderProgressOverlay.hpp"

#include "ui/app/AppStyle.hpp"
#include "ui/app/Translator.hpp"

#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>
#include <utility>

using utau::ui::look;
using utau::ui::T;
using utau::ui::uiFont;

namespace {

constexpr int kWidth = 300;
constexpr int kHeight = 66;
constexpr int kPad = 10;
constexpr int kBarTop = 26;
constexpr int kBarHeight = 14;

/// `base` moved by `by` on each channel, less on dark themes, like the toolbar's metal.
QColor shade(const QColor& base, int by) {
    const double depth = look().dark ? 0.45 : 1.0;
    const auto channel = [&](int v) { return std::clamp(v + static_cast<int>(by * depth), 0, 255); };
    return QColor(channel(base.red()), channel(base.green()), channel(base.blue()));
}

/// Brushed metal from top to bottom over `rect`, in the stops of MetalToolBar.
QLinearGradient metal(const QRectF& rect, const QColor& base) {
    QLinearGradient g(rect.topLeft(), rect.bottomLeft());
    for (const auto& [at, by] : {std::pair(0.0, 28), {0.1, 14}, {0.45, 0}, {0.52, -12}, {0.92, -36}, {1.0, -52}}) {
        g.setColorAt(at, shade(base, by));
    }
    return g;
}

} // namespace

RenderProgressOverlay::RenderProgressOverlay(QWidget* parent) : QWidget(parent) {
    setFixedSize(kWidth, kHeight);
    setAttribute(Qt::WA_TranslucentBackground);
    setMouseTracking(true);
    m_sheen.setInterval(33);
    connect(&m_sheen, &QTimer::timeout, this, [this]() {
        m_sheenAt += 0.025;
        if (m_sheenAt > 1.6) m_sheenAt = -0.6;
        update();
    });
}

void RenderProgressOverlay::setProgress(const QString& alias, int done, int total) {
    // A new render: the count went back or the total changed.
    if (total != m_total || done < m_done || !m_clock.isValid()) {
        m_clock.start();
        m_startDone = done;
    }
    m_alias = alias;
    m_done = done;
    m_total = total;
    const bool working = m_done < m_total;
    if (working && isVisible() && !m_sheen.isActive()) m_sheen.start();
    if (!working) m_sheen.stop();
    update();
}

void RenderProgressOverlay::setWaiting(bool waiting) {
    if (waiting == m_waiting) return;
    m_waiting = waiting;
    if (m_waiting && isVisible()) m_sheen.start();
    m_clock.invalidate(); // the time left counts the notes alone
    update();
}

void RenderProgressOverlay::placeAtTopCenter(QWidget* host, const QRect& area) {
    const QPoint topLeft = host->mapTo(parentWidget(), area.topLeft());
    move(topLeft.x() + (area.width() - width()) / 2, topLeft.y() + 10);
}

QRect RenderProgressOverlay::closeRect() const { return QRect(width() - kPad - 14, 5, 18, 18); }

QString RenderProgressOverlay::remainingText() const {
    const int counted = m_done - m_startDone;
    const qint64 ms = m_clock.isValid() ? m_clock.elapsed() : 0;
    if (counted < 2 || ms < 600) return {};
    const double seconds = ms / 1000.0 / counted * (m_total - m_done);
    if (seconds < 1.0) return T("less than a second");
    if (seconds < 60.0) return T("about %1 s left").arg(static_cast<int>(std::ceil(seconds)));
    return T("about %1 min left").arg(static_cast<int>(std::ceil(seconds / 60.0)));
}

void RenderProgressOverlay::paintEvent(QPaintEvent* /*event*/) {
    const auto& lk = look();
    QPainter p(this);
    if (!p.isActive()) return;
    p.setRenderHint(QPainter::Antialiasing);

    // The plate: brushed metal, a dark rim and a light line along the top edge.
    const QRectF plate = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    QPainterPath platePath;
    platePath.addRoundedRect(plate, 6, 6);
    p.fillPath(platePath, metal(plate, lk.toolbar));
    p.setPen(QPen(shade(lk.toolbar, -94), 1));
    p.drawPath(platePath);
    p.setPen(QPen(QColor(255, 255, 255, lk.dark ? 30 : 110), 1));
    p.drawLine(QPointF(plate.left() + 6, plate.top() + 1), QPointF(plate.right() - 6, plate.top() + 1));

    const bool working = m_waiting || m_done < m_total;
    const double share = m_total > 0 ? std::clamp(double(m_done) / m_total, 0.0, 1.0) : 0.0;

    // Top line: what is happening, and the share done.
    p.setFont(uiFont(12, true));
    p.setPen(lk.ink);
    const QRect head(kPad, 5, width() - 2 * kPad - 22, 18);
    p.drawText(head, Qt::AlignLeft | Qt::AlignVCenter, m_waiting ? T("Opening Wine...") : working ? T("Rendering...") : T("Ready"));
    if (!m_waiting) p.drawText(head, Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("%1%").arg(qRound(share * 100)));

    // Close mark.
    const QRect cr = closeRect();
    if (m_closeHover) {
        QPainterPath hover;
        hover.addRoundedRect(QRectF(cr), 4, 4);
        p.fillPath(hover, QColor(0, 0, 0, lk.dark ? 70 : 30));
    }
    p.setPen(QPen(m_closeHover ? lk.ink : lk.toolbarInk, 1.4, Qt::SolidLine, Qt::RoundCap));
    const QRectF x = QRectF(cr).adjusted(5.5, 5.5, -5.5, -5.5);
    p.drawLine(x.topLeft(), x.bottomRight());
    p.drawLine(x.topRight(), x.bottomLeft());

    // The groove the bar runs in: sunk into the plate, darker at the top.
    const QRectF groove(kPad, kBarTop, width() - 2 * kPad, kBarHeight);
    QPainterPath groovePath;
    groovePath.addRoundedRect(groove, kBarHeight / 2.0, kBarHeight / 2.0);
    QLinearGradient sunk(groove.topLeft(), groove.bottomLeft());
    sunk.setColorAt(0.0, shade(lk.toolbar, -70));
    sunk.setColorAt(0.35, shade(lk.toolbar, -45));
    sunk.setColorAt(1.0, shade(lk.toolbar, -25));
    p.fillPath(groovePath, sunk);
    p.setPen(QPen(shade(lk.toolbar, -100), 1));
    p.drawPath(groovePath);
    p.setPen(QPen(QColor(255, 255, 255, lk.dark ? 25 : 90), 1));
    p.drawLine(QPointF(groove.left() + 6, groove.bottom() + 1), QPointF(groove.right() - 6, groove.bottom() + 1));

    // The bar: polished accent, a gloss over its top half and a shine running along it.
    if (m_waiting || share > 0.0) {
        const QRectF fill = groove.adjusted(1.5, 1.5, -1.5, -1.5);
        const double w = m_waiting ? fill.width() * 0.35 : std::max(fill.height(), fill.width() * share);
        // Waiting, it goes from side to side.
        const double at = m_waiting ? 0.5 - 0.5 * std::cos((m_sheenAt + 0.6) / 2.2 * 2.0 * 3.14159265358979) : 0.0;
        const QRectF bar(fill.left() + at * (fill.width() - w), fill.top(), w, fill.height());
        QPainterPath barPath;
        barPath.addRoundedRect(bar, bar.height() / 2.0, bar.height() / 2.0);
        QLinearGradient polish(bar.topLeft(), bar.bottomLeft());
        polish.setColorAt(0.0, lk.accent.lighter(150));
        polish.setColorAt(0.45, lk.accent.lighter(112));
        polish.setColorAt(0.55, lk.accent);
        polish.setColorAt(1.0, lk.accent.darker(135));
        p.fillPath(barPath, polish);

        p.save();
        p.setClipPath(barPath);
        QLinearGradient gloss(bar.topLeft(), QPointF(bar.left(), bar.center().y()));
        gloss.setColorAt(0.0, QColor(255, 255, 255, 140));
        gloss.setColorAt(1.0, QColor(255, 255, 255, 20));
        p.fillRect(QRectF(bar.left(), bar.top(), bar.width(), bar.height() / 2.0), gloss);
        if (working) {
            const double cx = fill.left() + m_sheenAt * fill.width();
            QLinearGradient shine(QPointF(cx - 40, 0), QPointF(cx + 40, 0));
            shine.setColorAt(0.0, QColor(255, 255, 255, 0));
            shine.setColorAt(0.5, QColor(255, 255, 255, 110));
            shine.setColorAt(1.0, QColor(255, 255, 255, 0));
            p.fillRect(bar, shine);
        }
        p.restore();
        p.setPen(QPen(lk.accent.darker(160), 1));
        p.drawPath(barPath);
    }

    // Bottom line: the note being rendered, then how many are done and the time left.
    p.setFont(uiFont(11));
    p.setPen(lk.toolbarInk);
    const QRect foot(kPad, kBarTop + kBarHeight + 4, width() - 2 * kPad, 18);
    if (m_waiting) {
        p.drawText(foot, Qt::AlignLeft | Qt::AlignVCenter, T("The first time can take a minute"));
        return;
    }
    QString right = T("%1 of %2 notes").arg(m_done).arg(m_total);
    if (working) {
        if (const QString left = remainingText(); !left.isEmpty()) right += QStringLiteral(" \u00B7 ") + left;
    }
    p.drawText(foot, Qt::AlignRight | Qt::AlignVCenter, right);
    const int rightWidth = p.fontMetrics().horizontalAdvance(right);
    if (working && !m_alias.isEmpty()) {
        const QRect aliasRect = foot.adjusted(0, 0, -rightWidth - 10, 0);
        p.setPen(lk.ink);
        p.drawText(aliasRect, Qt::AlignLeft | Qt::AlignVCenter,
                   p.fontMetrics().elidedText(QStringLiteral("\u266A ") + m_alias, Qt::ElideRight, aliasRect.width()));
    }
}

void RenderProgressOverlay::mousePressEvent(QMouseEvent* event) {
    if (closeRect().contains(event->position().toPoint())) hide();
}

void RenderProgressOverlay::mouseMoveEvent(QMouseEvent* event) {
    const bool over = closeRect().contains(event->position().toPoint());
    if (over != m_closeHover) {
        m_closeHover = over;
        setCursor(over ? Qt::PointingHandCursor : Qt::ArrowCursor);
        update();
    }
}

void RenderProgressOverlay::leaveEvent(QEvent* /*event*/) {
    if (m_closeHover) {
        m_closeHover = false;
        update();
    }
}

void RenderProgressOverlay::showEvent(QShowEvent* /*event*/) {
    if (m_waiting || m_done < m_total) m_sheen.start();
}

void RenderProgressOverlay::hideEvent(QHideEvent* /*event*/) {
    m_sheen.stop();
    m_clock.invalidate();
}

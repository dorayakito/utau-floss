// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/pianoroll/MinimapWidget.hpp"
#include "ui/app/AppStyle.hpp"
#include "ui/pianoroll/PianoRollWidget.hpp"
#include "ui/app/Translator.hpp"
#include "ui/widgets/PhoneMenu.hpp"

#include <QContextMenuEvent>
#include <QGuiApplication>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace utau::ui {

namespace {
constexpr double kEdgeGrabPx = 5.0;
constexpr double kMinPitchSpan = 12.0;
constexpr double kLeftPx = 68.0; ///< Starts where the piano roll does, after the keyboard
constexpr double kRightPx = 3.0, kPadPx = 5.0;
constexpr double kVerticalSlop = 6.0; ///< Sideways drags do not change the pitch until this much
} // namespace

MinimapWidget::MinimapWidget(PianoRollWidget* roll, QWidget* parent)
    : QWidget(parent), m_roll(roll) {
    setAccessibleName(T("Overview of the song"));
    setMapHeight(34);
    setMouseTracking(true);
    setProperty("utauHoldMenu", true);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setToolTip(T("Click or drag to move through the song, drag the sides of the box to zoom"));
    connect(m_roll, &PianoRollWidget::viewPainted, this, &MinimapWidget::syncWithRoll);
}

MinimapWidget::State MinimapWidget::readState() const {
    const auto view = m_roll->viewRange();
    State s;
    s.content = m_roll->overviewRevision();
    s.playhead = m_roll->playheadTick();
    s.start = view.startTick;
    s.end = view.endTick;
    s.top = view.topPitch;
    s.bottom = view.bottomPitch;
    s.extent = m_drag != Drag::None
        ? m_dragExtent
        : std::max({1.0, static_cast<double>(m_roll->contentEndTick()), view.endTick, static_cast<double>(s.playhead)});
    return s;
}

MinimapWidget::Look MinimapWidget::lookOf(const State& s) const {
    const QRectF box = viewBox(s);
    Look look{s.content, s.extent, {}};
    const double marks[] = {box.left(), box.right(), box.top(), box.bottom(), xOf(s.playhead, s.extent)};
    std::transform(std::begin(marks), std::end(marks), look.marks.begin(),
                   [](double v) { return static_cast<int>(std::lround(v * 2.0)); });
    return look;
}

void MinimapWidget::syncWithRoll() {
    if (!isVisible()) return;
    const Look look = lookOf(readState());
    if (look == m_look) return;
    m_look = look;
    update();
}

double MinimapWidget::xOf(double tick, double extent) const { return kLeftPx + tick / extent * (width() - kLeftPx - kRightPx); }
double MinimapWidget::tickAt(double x, double extent) const { return (x - kLeftPx) / std::max(1.0, width() - kLeftPx - kRightPx) * extent; }

double MinimapWidget::yOf(double pitch) const {
    return kPadPx + (m_highPitch - pitch) / (m_highPitch - m_lowPitch) * (height() - 2.0 * kPadPx);
}

double MinimapWidget::pitchAt(double y) const {
    return m_highPitch - (y - kPadPx) / (height() - 2.0 * kPadPx) * (m_highPitch - m_lowPitch);
}

QRectF MinimapWidget::viewBox(const State& s) const {
    const double x1 = xOf(s.start, s.extent);
    const double x2 = std::max(x1 + 4.0, xOf(s.end, s.extent));
    return QRectF(QPointF(x1, 1.0), QPointF(std::min<double>(x2, width() - 1.0), height() - 1.0));
}

bool MinimapWidget::fitPitchRange(const State& s) {
    double low = 1e9, high = -1e9;
    const auto measure = [&](const std::vector<core::Note>& notes) {
        for (const auto& n : notes) {
            if (n.lyric == "R" || n.lyric == "r") continue;
            low = std::min(low, n.noteNum - 1.5);
            high = std::max(high, n.noteNum + 1.5);
        }
    };
    measure(m_roll->notes());
    for (const auto& g : m_roll->ghostTracks()) measure(g.notes);
    if (high < low) low = high = (s.top + s.bottom) / 2.0;
    const double extra = std::max(0.0, kMinPitchSpan - (high - low)) / 2.0;
    low -= extra;
    high += extra;
    if (low == m_lowPitch && high == m_highPitch) return false;
    m_lowPitch = low;
    m_highPitch = high;
    return true;
}

void MinimapWidget::renderContent(const State& s) {
    const qreal dpr = devicePixelRatioF();
    const auto style = m_roll->overviewStyle();
    const double noteH = std::clamp(yOf(0.0) - yOf(1.0), 2.0, 3.5);
    // Twice: what the view shows is lit, the rest is faint.
    for (const bool lit : {false, true}) {
        QPixmap& map = lit ? m_lit : m_content;
        map = QPixmap(size() * dpr);
        map.setDevicePixelRatio(dpr);
        map.fill(!lit ? style.background : style.dark ? style.background.lighter(150) : look().field);
        QPainter p(&map);
        const auto draw = [&](const std::vector<core::Note>& notes, QColor color) {
            color.setAlphaF(color.alphaF() * (lit ? 1.0f : 0.47f));
            for (const auto& n : notes) {
                if (n.lyric == "R" || n.lyric == "r") continue;
                const double x = xOf(n.startTick, s.extent);
                // A width is a difference of positions: xOf() alone includes the margin.
                const double w = std::max(1.0 / dpr, xOf(n.startTick + n.lengthTicks, s.extent) - x - 0.8);
                p.fillRect(QRectF(x, yOf(n.noteNum) - noteH / 2.0, w, noteH), color);
            }
        };
        for (const auto& g : m_roll->ghostTracks()) {
            QColor c = g.color;
            c.setAlphaF(static_cast<float>(0.45 * std::clamp(g.opacity, 0.1, 1.0)));
            draw(g.notes, c);
        }
        draw(m_roll->notes(), style.note);
    }
    m_contentState = s;
}

void MinimapWidget::paintEvent(QPaintEvent* /*event*/) {
    const State s = readState();
    const bool refit = m_drag == Drag::None && fitPitchRange(s);
    if (refit || m_content.isNull() || m_content.size() != size() * devicePixelRatioF() ||
        m_contentState.content != s.content || m_contentState.extent != s.extent) {
        renderContent(s);
    }
    m_look = lookOf(s);

    const auto style = m_roll->overviewStyle();
    QPainter p(this);
    if (!p.isActive()) return;
    p.drawPixmap(0, 0, m_content);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF box = viewBox(s);
    QPainterPath inside;
    inside.addRoundedRect(box, 2, 2);
    p.save();
    p.setClipPath(inside);
    p.drawPixmap(0, 0, m_lit);
    p.restore();
    p.setPen(QPen(look().accent, 1.4));
    p.setBrush(Qt::NoBrush);
    p.drawPath(inside);

    if (s.playhead <= 0) return;
    const double px = std::clamp(xOf(s.playhead, s.extent), 0.5, width() - 0.5);
    p.setPen(QPen(style.playhead, 1.5));
    p.drawLine(QPointF(px, 0), QPointF(px, height()));
}

MinimapWidget::Drag MinimapWidget::hitTest(const QPointF& pos, const State& s) const {
    const QRectF box = viewBox(s);
    // The sides work at any height, and leave room to grab the middle of a small box.
    const double inner = std::min(kEdgeGrabPx, box.width() / 4.0);
    if (pos.x() >= box.left() - kEdgeGrabPx && pos.x() <= box.left() + inner) return Drag::LeftEdge;
    if (pos.x() >= box.right() - inner && pos.x() <= box.right() + kEdgeGrabPx) return Drag::RightEdge;
    return Drag::Move;
}

void MinimapWidget::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) return;
    State s = readState();
    const QPointF pos = event->position();
    m_dragExtent = s.extent;
    m_drag = hitTest(pos, s);
    m_pressPos = pos;
    m_dragVertical = false;
    if (m_drag == Drag::Move) {
        if (!viewBox(s).contains(pos)) {
            // Outside the box: bring the view here first, then keep dragging it.
            m_roll->scrollViewTo(tickAt(pos.x(), s.extent) - (s.end - s.start) / 2.0);
            m_roll->scrollViewToPitch(pitchAt(pos.y()) + (s.top - s.bottom) / 2.0);
            s = readState();
        }
        m_dragTick = tickAt(pos.x(), s.extent) - s.start;
        m_dragPitch = pitchAt(pos.y()) - s.top;
        setCursor(Qt::ClosedHandCursor);
    }
    update();
    event->accept();
}

void MinimapWidget::mouseMoveEvent(QMouseEvent* event) {
    const QPointF pos = event->position();
    // A release can get lost (a menu or another window took it): without the button down, the drag is over.
    if (m_drag != Drag::None && !(QGuiApplication::mouseButtons() & Qt::LeftButton)) {
        m_drag = Drag::None;
    }
    const State s = readState();
    // The cursor may leave the map while the button is down: the view stops at the map's ends, not beyond the song.
    const double tick = std::clamp(tickAt(pos.x(), s.extent), 0.0, s.extent);
    switch (m_drag) {
    case Drag::None: {
        const Drag over = hitTest(pos, s);
        setCursor(over == Drag::Move ? (viewBox(s).contains(pos) ? Qt::OpenHandCursor : Qt::PointingHandCursor)
                                     : Qt::SizeHorCursor);
        return;
    }
    case Drag::Move:
        m_roll->scrollViewTo(tick - m_dragTick);
        if (std::abs(pos.y() - m_pressPos.y()) > kVerticalSlop) m_dragVertical = true;
        if (m_dragVertical) m_roll->scrollViewToPitch(pitchAt(pos.y()) - m_dragPitch);
        break;
    case Drag::LeftEdge:
        m_roll->zoomViewTo(std::min(tick, s.end - 1.0), s.end, true);
        break;
    case Drag::RightEdge:
        m_roll->zoomViewTo(s.start, std::max(tick, s.start + 1.0), false);
        break;
    }
    update();
}

void MinimapWidget::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton || m_drag == Drag::None) return;
    m_drag = Drag::None;
    mouseMoveEvent(event); // cursor for what is under the mouse now
    update();
}

void MinimapWidget::setMapHeight(int height) {
    setFixedHeight(height);
}

void MinimapWidget::contextMenuEvent(QContextMenuEvent* event) {
    QMenu menu(this);
    const std::pair<QString, int> sizes[] = {{T("Small"), 34}, {T("Medium"), 64}, {T("Large"), 110}};
    for (const auto& [name, h] : sizes) {
        auto* act = menu.addAction(name, this, [this, h = h]() {
            setMapHeight(h);
            emit heightChosen(h);
        });
        act->setCheckable(true);
        act->setChecked(height() == h);
    }
    menu.addSeparator();
    menu.addAction(T("Hide Minimap"), this, &MinimapWidget::hideRequested);
    execMenu(menu, event->globalPos(), this, T("Minimap"));
}

void MinimapWidget::wheelEvent(QWheelEvent* event) {
    const State s = readState();
    const QPoint d = event->pixelDelta().isNull() ? event->angleDelta() / 8 : event->pixelDelta();
    const double delta = d.y() != 0 ? d.y() : d.x();
    if (delta == 0.0) {
        event->ignore();
        return;
    }
    const double span = s.end - s.start;
    if (event->modifiers() & Qt::ControlModifier) {
        const double newSpan = span * std::pow(1.15, -delta / 15.0);
        const double middle = (s.start + s.end) / 2.0;
        m_roll->zoomViewTo(std::max(0.0, middle - newSpan / 2.0), std::max(0.0, middle - newSpan / 2.0) + newSpan, false);
    } else {
        m_roll->scrollViewTo(s.start - delta / 15.0 * span / 8.0);
    }
    update();
    event->accept();
}

} // namespace utau::ui

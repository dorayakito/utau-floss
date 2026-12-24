// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/pianoroll/ArrangementWidget.hpp"
#include "ui/app/AppStyle.hpp"
#include "ui/pianoroll/PianoRollWidget.hpp"
#include "ui/app/Translator.hpp"

#include <QContextMenuEvent>
#include <QGuiApplication>
#include <QHelpEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QToolTip>
#include <QWheelEvent>

#include <algorithm>
#include <bit>
#include <cmath>

namespace utau::ui {

namespace {
constexpr int kRowPx = 32;
constexpr int kMaxRows = 5;        ///< More layers than this scroll
constexpr double kHeaderPx = 208.0;
constexpr double kRightPx = 6.0;
constexpr double kClipGapTicks = core::kTicksPerBeat * 4.0; ///< A longer silence splits the block
constexpr double kMinPitchSpan = 10.0;

QColor mixed(const QColor& a, const QColor& b, double amount) {
    const auto m = [&](int x, int y) { return static_cast<int>(std::lround(x * amount + y * (1.0 - amount))); };
    return QColor(m(a.red(), b.red()), m(a.green(), b.green()), m(a.blue(), b.blue()));
}
} // namespace

ArrangementWidget::ArrangementWidget(PianoRollWidget* roll, QWidget* parent) : QWidget(parent), m_roll(roll) {
    setAccessibleName(T("Layers over time"));
    setMouseTracking(true);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setFocusPolicy(Qt::NoFocus);
    setFixedHeight(kRowPx);
    connect(m_roll, &PianoRollWidget::viewPainted, this, &ArrangementWidget::syncWithRoll);
}

void ArrangementWidget::setLayers(std::vector<Layer> layers, int active) {
    const bool moved = active != m_active || layers.size() != m_layers.size();
    m_layers = std::move(layers);
    m_active = active;
    ++m_revision;
    applyHeight();
    clampScroll();
    if (moved) showActiveRow();
    update();
}

void ArrangementWidget::setUserHeight(int px) {
    m_userHeight = std::max(0, px);
    applyHeight();
}

void ArrangementWidget::applyHeight() {
    const int rows = std::max(1, static_cast<int>(m_layers.size()));
    // Never taller than all the rows; at least one row.
    const int all = rows * kRowPx + 1;
    const int h = m_userHeight > 0 ? std::clamp(m_userHeight, kRowPx + 1, std::max(kRowPx + 1, all))
                                   : std::min(rows, kMaxRows) * kRowPx + 1;
    setFixedHeight(h);
    clampScroll();
}

void ArrangementWidget::clampScroll() {
    m_scroll = std::clamp(m_scroll, 0, std::max(0, static_cast<int>(m_layers.size()) * kRowPx - (height() - 1)));
}

void ArrangementWidget::showActiveRow() {
    const int top = m_active * kRowPx;
    m_scroll = std::clamp(m_scroll, top + kRowPx - (height() - 1), top);
    clampScroll();
}

double ArrangementWidget::extent() const {
    if (m_dragging) return m_dragExtent;
    // Hidden layers are not in the piano roll, but they are in the song.
    double end = std::max<double>(m_roll->contentEndTick(), m_roll->viewRange().endTick);
    for (const Layer& l : m_layers) {
        if (!l.notes.empty()) end = std::max<double>(end, l.notes.back().start + l.notes.back().length);
    }
    return std::max({1.0, end, static_cast<double>(m_roll->playheadTick())});
}

double ArrangementWidget::xOf(double tick, double extent) const {
    return kHeaderPx + tick / extent * (width() - kHeaderPx - kRightPx);
}

double ArrangementWidget::tickAt(double x, double extent) const {
    return (x - kHeaderPx) / std::max(1.0, width() - kHeaderPx - kRightPx) * extent;
}

QRectF ArrangementWidget::rowRect(int row) const { return QRectF(0, row * kRowPx - m_scroll, width(), kRowPx); }

QRectF ArrangementWidget::buttonRect(int row, Part part) const {
    const QRectF r = rowRect(row);
    const double right = part == Part::Fx ? 88.0 : part == Part::Mute ? 60.0 : 32.0;
    return QRectF(kHeaderPx - right, r.top() + 6.0, 24.0, kRowPx - 12.0);
}

ArrangementWidget::Hit ArrangementWidget::hitTest(const QPointF& pos) const {
    if (pos.y() < 0 || pos.y() >= height() - 1) return {};
    const int row = static_cast<int>(pos.y() + m_scroll) / kRowPx;
    if (row < 0 || row >= static_cast<int>(m_layers.size())) return {};
    if (pos.x() >= kHeaderPx) return {row, Part::Notes};
    if (buttonRect(row, Part::Fx).contains(pos)) return {row, Part::Fx};
    if (buttonRect(row, Part::Mute).contains(pos)) return {row, Part::Mute};
    if (buttonRect(row, Part::Solo).contains(pos)) return {row, Part::Solo};
    return {row, Part::Name};
}

std::uint64_t ArrangementWidget::contentRevision() const {
    std::uint64_t h = m_roll->overviewRevision();
    for (std::uint64_t v : {m_revision, std::bit_cast<std::uint64_t>(extent()), static_cast<std::uint64_t>(m_scroll),
                            static_cast<std::uint64_t>(m_hover.row + 1) * 8 + static_cast<std::uint64_t>(m_hover.part),
                            static_cast<std::uint64_t>(look().window.rgba()), static_cast<std::uint64_t>(look().accent.rgba())}) {
        h = (h ^ v) * 1099511628211ULL;
    }
    return h;
}

ArrangementWidget::Look2 ArrangementWidget::currentLook() const {
    const auto view = m_roll->viewRange();
    const double e = extent();
    // Half pixels: a long song moves less than that per frame.
    const auto half = [](double x) { return static_cast<int>(std::lround(x * 2.0)); };
    return {contentRevision(), half(xOf(view.startTick, e)), half(xOf(view.endTick, e)), half(xOf(m_roll->playheadTick(), e))};
}

void ArrangementWidget::syncWithRoll() {
    if (!isVisible() || currentLook() == m_look) return;
    update();
}

void ArrangementWidget::drawRow(QPainter& p, int row, double e) const {
    const Layer& layer = m_layers[static_cast<size_t>(row)];
    const Look& c = look();
    const bool active = row == m_active;
    const bool anySolo = std::any_of(m_layers.begin(), m_layers.end(), [](const Layer& l) { return l.solo; });
    const bool heard = anySolo ? layer.solo : !layer.muted;
    const QRectF r = rowRect(row);
    const QColor field = m_roll->overviewStyle().background;
    const QColor color = layer.color.isValid() ? layer.color : QColor(0, 165, 225);

    // Header
    QColor head = active ? c.tint : c.panel;
    if (!active && m_hover.row == row && m_hover.part != Part::Notes) head = c.hover;
    p.fillRect(QRectF(0, r.top(), kHeaderPx, kRowPx), head);
    p.fillRect(QRectF(0, r.top(), active ? 6.0 : 4.0, kRowPx), color);
    const QColor ink = active ? c.onTint : c.ink;
    p.setFont(uiFont(12.5, active));
    p.setPen(heard ? ink : mixed(ink, head, 0.6));
    // The singer's face, then the layer's name with the singer's name under it.
    double textLeft = 14.0;
    if (!layer.face.isNull()) {
        const QRectF faceRect(12.0, r.top() + (kRowPx - 24.0) / 2.0, 24.0, 24.0);
        p.drawPixmap(faceRect.toRect(), layer.face);
        textLeft = faceRect.right() + 6.0;
    }
    const double textWidth = kHeaderPx - textLeft - 94.0;
    if (layer.singer.isEmpty()) {
        const QRectF nameRect(textLeft, r.top(), textWidth, kRowPx);
        p.drawText(nameRect, Qt::AlignVCenter | Qt::AlignLeft,
                   p.fontMetrics().elidedText(layer.name, Qt::ElideRight, static_cast<int>(nameRect.width())));
    } else {
        p.setFont(uiFont(11.5, active));
        const QRectF nameRect(textLeft, r.top() + 1.0, textWidth, kRowPx / 2.0);
        p.drawText(nameRect, Qt::AlignBottom | Qt::AlignLeft,
                   p.fontMetrics().elidedText(layer.name, Qt::ElideRight, static_cast<int>(nameRect.width())));
        p.setFont(uiFont(9.5, false));
        p.setPen(mixed(heard ? ink : mixed(ink, head, 0.6), head, 0.35));
        const QRectF singerRect(textLeft, r.top() + kRowPx / 2.0, textWidth, kRowPx / 2.0 - 1.0);
        p.drawText(singerRect, Qt::AlignTop | Qt::AlignLeft,
                   p.fontMetrics().elidedText(layer.singer, Qt::ElideRight, static_cast<int>(singerRect.width())));
    }
    const auto button = [&](Part part, const QString& text, bool on, const QColor& onFill, const QColor& onInk) {
        const QRectF b = buttonRect(row, part).adjusted(0.5, 0.5, -0.5, -0.5);
        const bool hot = m_hover == Hit{row, part};
        p.setPen(QPen(on ? onFill.darker(120) : hot ? c.accent : c.border, 1.0));
        p.setBrush(on ? onFill : c.control);
        p.drawRoundedRect(b, 4, 4);
        p.setPen(on ? onInk : c.ink);
        p.setFont(uiFont(11.5, true));
        p.drawText(b, Qt::AlignCenter, text);
    };
    button(Part::Fx, QStringLiteral("FX"), layer.effects > 0, c.accent, c.onAccent);
    button(Part::Mute, T("M"), layer.muted, QColor(0xF2, 0xB2, 0x4B), QColor(0x33, 0x22, 0x00));
    button(Part::Solo, T("S"), layer.solo, c.accent, c.onAccent);

    // Notes: a block for each stretch that is sung, with its notes inside.
    p.save();
    p.setClipRect(QRectF(kHeaderPx, r.top(), width() - kHeaderPx, kRowPx));
    p.fillRect(QRectF(kHeaderPx, r.top(), width() - kHeaderPx, kRowPx), active ? mixed(color, field, 0.10) : field);
    std::vector<Span> own;
    if (active) {
        for (const auto& n : m_roll->notes()) {
            if (n.lyric != "R" && n.lyric != "r") own.push_back({n.startTick, n.lengthTicks, n.noteNum});
        }
        std::sort(own.begin(), own.end(), [](const Span& a, const Span& b) { return a.start < b.start; });
    }
    const std::vector<Span>& notes = active ? own : layer.notes;
    if (!notes.empty()) {
        double low = 1e9, high = -1e9;
        for (const Span& n : notes) {
            low = std::min<double>(low, n.pitch);
            high = std::max<double>(high, n.pitch);
        }
        const double extra = std::max(0.0, kMinPitchSpan - (high - low)) / 2.0;
        low -= extra;
        high += extra;
        const double strength = heard ? 1.0 : 0.35;
        const double top = r.top() + 4.0, bottom = r.bottom() - 5.0;
        p.setPen(QPen(mixed(color, field, 0.55 * strength), 1.0));
        p.setBrush(mixed(color, field, (active ? 0.34 : 0.20) * strength));
        double from = notes.front().start, to = from;
        const auto block = [&]() {
            const double x = xOf(from, e);
            p.drawRoundedRect(QRectF(x, top, std::max(3.0, xOf(to, e) - x), bottom - top).adjusted(0.5, 0.5, -0.5, 0.5), 3, 3);
        };
        for (const Span& n : notes) {
            if (n.start - to > kClipGapTicks) {
                block();
                from = to = n.start;
            }
            to = std::max<double>(to, n.start + n.length);
        }
        block();
        const QColor dark = c.dark ? color.lighter(125) : color.darker(125);
        const QColor noteColor = mixed(active ? dark : color, field, strength);
        for (const Span& n : notes) {
            const double x = xOf(n.start, e);
            const double y = top + 3.0 + (high - n.pitch) / (high - low) * (bottom - top - 7.5);
            p.fillRect(QRectF(x, y, std::max(1.0, xOf(n.start + n.length, e) - x - 0.8), 2.6), noteColor);
        }
    }
    p.restore();
    p.setPen(QPen(c.line, 1.0));
    p.drawLine(QPointF(0, r.bottom() - 0.5), QPointF(width(), r.bottom() - 0.5));
}

void ArrangementWidget::renderContent() {
    const qreal dpr = devicePixelRatioF();
    m_content = QPixmap(size() * dpr);
    m_content.setDevicePixelRatio(dpr);
    m_content.fill(look().panel);
    QPainter p(&m_content);
    p.setRenderHint(QPainter::Antialiasing);
    const double e = extent();
    for (int row = m_scroll / kRowPx; row < static_cast<int>(m_layers.size()) && rowRect(row).top() < height(); ++row) {
        drawRow(p, row, e);
    }
    const Look& c = look();
    p.fillRect(QRectF(kHeaderPx - 1.0, 0, 1.0, height()), c.border);
    p.fillRect(QRectF(0, height() - 1.0, width(), 1.0), c.border);
    if (const double all = static_cast<double>(m_layers.size()) * kRowPx; all > height()) {
        const double view = height() - 1.0;
        p.setPen(Qt::NoPen);
        p.setBrush(c.dim);
        p.drawRoundedRect(QRectF(width() - 5.0, m_scroll / all * view + 1.0, 3.5, view * view / all - 2.0), 1.7, 1.7);
    }
}

void ArrangementWidget::paintEvent(QPaintEvent* /*event*/) {
    const Look2 now = currentLook();
    if (m_content.isNull() || m_content.size() != size() * devicePixelRatioF() || m_contentRevision != now.content) {
        renderContent();
        m_contentRevision = now.content;
    }
    m_look = now;
    QPainter p(this);
    p.drawPixmap(0, 0, m_content);
    p.setRenderHint(QPainter::Antialiasing);
    // What the piano roll shows
    QColor wash = look().accent;
    const QRectF box(QPointF(now.left / 2.0 + 0.5, 1.0), QPointF(std::min(now.right / 2.0, width() - 1.0), height() - 2.0));
    wash.setAlphaF(0.07f);
    p.setPen(QPen(look().accent, 1.4));
    p.setBrush(wash);
    p.drawRoundedRect(box, 2, 2);
    if (now.playhead / 2.0 > kHeaderPx) {
        p.setPen(QPen(m_roll->overviewStyle().playhead, 1.5));
        p.drawLine(QPointF(now.playhead / 2.0, 0), QPointF(now.playhead / 2.0, height() - 1.0));
    }
    {
        // The bottom edge can be dragged: a small handle in the middle says so.
        QColor grip = look().dim;
        grip.setAlphaF(m_resizing ? 0.9f : 0.45f);
        p.setPen(Qt::NoPen);
        p.setBrush(grip);
        p.drawRoundedRect(QRectF(width() / 2.0 - 14.0, height() - 4.0, 28.0, 2.5), 1.2, 1.2);
    }
    if (m_reordering && m_pressRow >= 0) {
        // The row being moved follows the mouse; a line shows where it will land.
        const int to = dropRow(m_reorderY);
        const QRectF target = rowRect(to);
        const double lineY = to > m_pressRow ? target.bottom() - 1.0 : target.top() + 1.0;
        p.setPen(QPen(look().accent, 2.0));
        p.drawLine(QPointF(0, lineY), QPointF(width(), lineY));
        const QRectF from = rowRect(m_pressRow);
        const QRectF ghost(0, std::clamp(m_reorderY - kRowPx / 2.0, 0.0, height() - 1.0 - kRowPx), kHeaderPx, kRowPx);
        p.setOpacity(0.85);
        const double dpr = m_content.devicePixelRatio(); // the source is in the pixmap's own pixels
        p.drawPixmap(ghost, m_content, QRectF(from.left() * dpr, from.top() * dpr, kHeaderPx * dpr, kRowPx * dpr));
        p.setOpacity(1.0);
        p.setPen(QPen(look().accent, 1.2));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(ghost.adjusted(0.5, 0.5, -0.5, -0.5), 3, 3);
    }
}

void ArrangementWidget::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) return;
    if (onGrip(event->position())) {
        m_resizing = true;
        m_resizeFromY = event->globalPosition().y();
        m_resizeFromHeight = height();
        event->accept();
        return;
    }
    const Hit hit = hitTest(event->position());
    event->accept();
    switch (hit.part) {
    case Part::None: return;
    case Part::Fx: emit fxClicked(hit.row); return;
    case Part::Mute: emit muteClicked(hit.row); return;
    case Part::Solo: emit soloClicked(hit.row); return;
    case Part::Name:
        m_pressRow = hit.row;
        m_pressY = event->position().y();
        emit layerPicked(hit.row);
        return;
    case Part::Notes: break;
    }
    const double e = extent(), tick = tickAt(event->position().x(), e);
    auto view = m_roll->viewRange();
    if (tick < view.startTick || tick > view.endTick) {
        m_roll->scrollViewTo(tick - (view.endTick - view.startTick) / 2.0);
        view = m_roll->viewRange();
    }
    emit layerPicked(hit.row); // after the view moved: it shows the notes that are there
    m_dragExtent = e;
    m_dragTick = tick - view.startTick;
    m_dragging = true;
    setCursor(Qt::ClosedHandCursor);
}

void ArrangementWidget::mouseMoveEvent(QMouseEvent* event) {
    if (m_resizing && !(QGuiApplication::mouseButtons() & Qt::LeftButton)) m_resizing = false;
    if (m_resizing) {
        m_userHeight = std::max(kRowPx + 1, m_resizeFromHeight + static_cast<int>(event->globalPosition().y() - m_resizeFromY));
        applyHeight();
        update();
        return;
    }
    if (!m_dragging && m_pressRow < 0 && onGrip(event->position())) {
        setCursor(Qt::SizeVerCursor);
        return;
    }
    // A release can get lost (a menu or another window took it): without the button down, the drag is over.
    if (m_dragging && !(QGuiApplication::mouseButtons() & Qt::LeftButton)) m_dragging = false;
    if (m_pressRow >= 0 && !(QGuiApplication::mouseButtons() & Qt::LeftButton)) m_pressRow = -1, m_reordering = false;
    if (m_pressRow >= 0) {
        if (!m_reordering && std::abs(event->position().y() - m_pressY) >= 4.0 && m_layers.size() > 1) m_reordering = true;
        if (m_reordering) {
            m_reorderY = event->position().y();
            // Near the top or bottom edge, the rows scroll to show where it goes.
            if (m_reorderY < 6.0) m_scroll -= 6;
            else if (m_reorderY > height() - 7.0) m_scroll += 6;
            clampScroll();
            setCursor(Qt::ClosedHandCursor);
            update();
        }
        return;
    }
    if (m_dragging) {
        m_roll->scrollViewTo(std::clamp(tickAt(event->position().x(), m_dragExtent), 0.0, m_dragExtent) - m_dragTick);
        update();
        return;
    }
    const Hit hit = hitTest(event->position());
    setCursor(hit.part == Part::None ? Qt::ArrowCursor : Qt::PointingHandCursor);
    if (hit == m_hover) return;
    m_hover = hit;
    update();
}

int ArrangementWidget::dropRow(double y) const {
    const int n = static_cast<int>(m_layers.size());
    return std::clamp(static_cast<int>(std::floor((y + m_scroll) / kRowPx)), 0, n - 1);
}

void ArrangementWidget::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && m_resizing) {
        m_resizing = false;
        // Dragged down to all the rows: back to fitting them, so new layers show too.
        if (m_userHeight >= static_cast<int>(m_layers.size()) * kRowPx + 1) m_userHeight = 0;
        applyHeight();
        emit userHeightChanged(m_userHeight);
        return;
    }
    if (event->button() == Qt::LeftButton && m_pressRow >= 0) {
        const int from = m_pressRow;
        const bool moved = m_reordering;
        m_pressRow = -1;
        m_reordering = false;
        setCursor(Qt::PointingHandCursor);
        update();
        if (moved) {
            const int to = dropRow(event->position().y());
            if (to != from) emit layerMoved(from, to);
        }
        return;
    }
    if (event->button() != Qt::LeftButton || !m_dragging) return;
    m_dragging = false;
    setCursor(Qt::PointingHandCursor);
    update();
}

void ArrangementWidget::mouseDoubleClickEvent(QMouseEvent* event) {
    const Hit hit = hitTest(event->position());
    if (event->button() == Qt::LeftButton && onGrip(event->position())) {
        m_userHeight = 0; // double-click on the edge: fit the rows again
        applyHeight();
        emit userHeightChanged(0);
        return;
    }
    if (event->button() == Qt::LeftButton && hit.part == Part::Name) {
        emit renameRequested(hit.row);
        return;
    }
    mousePressEvent(event); // two quick clicks on mute are two clicks
}

void ArrangementWidget::leaveEvent(QEvent* event) {
    m_hover = {};
    update();
    QWidget::leaveEvent(event);
}

void ArrangementWidget::resizeEvent(QResizeEvent* event) {
    clampScroll();
    QWidget::resizeEvent(event);
}

void ArrangementWidget::contextMenuEvent(QContextMenuEvent* event) {
    const Hit hit = hitTest(event->pos());
    if (hit.row >= 0) emit menuRequested(hit.row, event->globalPos());
    else emit emptyMenuRequested(event->globalPos());
}

void ArrangementWidget::wheelEvent(QWheelEvent* event) {
    const QPoint d = event->pixelDelta().isNull() ? event->angleDelta() / 4 : event->pixelDelta();
    const auto view = m_roll->viewRange();
    const double span = view.endTick - view.startTick;
    if (event->modifiers() & Qt::ControlModifier) {
        const double newSpan = span * std::pow(1.15, -d.y() / 30.0);
        const double start = std::max(0.0, (view.startTick + view.endTick - newSpan) / 2.0);
        m_roll->zoomViewTo(start, start + newSpan, false);
    } else if (d.y() != 0 && !(event->modifiers() & Qt::ShiftModifier) &&
               static_cast<int>(m_layers.size()) * kRowPx > height()) {
        m_scroll -= d.y();
        clampScroll();
    } else {
        m_roll->scrollViewTo(view.startTick - (d.x() != 0 ? d.x() : d.y()) / 30.0 * span / 8.0);
    }
    update();
    event->accept();
}

bool ArrangementWidget::event(QEvent* event) {
    if (event->type() == QEvent::ToolTip) {
        const auto* help = static_cast<QHelpEvent*>(event);
        const Hit hit = hitTest(help->pos());
        QString text;
        if (hit.part == Part::Fx) {
            const int fx = m_layers[static_cast<size_t>(hit.row)].effects;
            text = fx > 0 ? T("Effects (%1)...").arg(fx) : T("Effects...");
        }
        if (hit.part == Part::Mute) text = T("Toggle Mute");
        if (hit.part == Part::Solo) text = T("Toggle Solo");
        if (hit.part == Part::Name || hit.part == Part::Notes) {
            const Layer& layer = m_layers[static_cast<size_t>(hit.row)];
            text = layer.name + QStringLiteral("\n") + (layer.voice.isEmpty() ? QString() : layer.voice + QStringLiteral("\n")) +
                   (hit.row == m_active ? T("This is the layer on the piano roll") : T("Click to edit this layer (Alt+Up / Alt+Down)")) +
                   (hit.part == Part::Name ? QStringLiteral("\n") + T("Drag by the name to change the order") : QString());
        }
        if (text.isEmpty()) QToolTip::hideText();
        else QToolTip::showText(help->globalPos(), text, this);
        return true;
    }
    return QWidget::event(event);
}

} // namespace utau::ui

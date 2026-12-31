// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// Showcase window: the preview and the timeline of layers.
#include "ui/showcase/ShowcaseDialog.hpp"

#include "audio/playback/AudioPlayer.hpp"
#include "core/tools/Showcase.hpp"
#include "core/system/TempFiles.hpp"
#include "core/formats/WavFile.hpp"
#include "ui/app/RedoKey.hpp"
#include "ui/app/PhoneSupport.hpp"
#include "ui/app/Translator.hpp"

#include "ui/app/FileDialogs.hpp"
#include <QMouseEvent>
#include <QPainter>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <utility>
#include "ui/showcase/ShowcaseDialogShared.hpp"

namespace utau::ui {

using namespace utau::ui::dialog;

namespace {

constexpr int kNameWidth = 150; ///< Of the timeline's names, with the dot that shows the layer

} // namespace

ShowcasePreview::ShowcasePreview(ShowcaseScene& scene, QWidget* parent) : QWidget(parent), m_scene(scene) {
    setMinimumSize(240, 240);
    setMouseTracking(true); // the cursor tells what can be dragged
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void ShowcasePreview::setTime(double seconds) {
    m_time = seconds;
    update();
}

void ShowcasePreview::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), Qt::black);
    const QSizeF frame = m_scene.style().frameSize();
    const double scale = std::min(width() / frame.width(), height() / frame.height());
    const QSizeF size(frame.width() * scale, frame.height() * scale);
    const QPointF at((width() - size.width()) / 2, (height() - size.height()) / 2);
    m_origin = at;
    m_scale = scale;
    p.translate(at);
    p.setClipRect(QRectF(QPointF(0, 0), size));
    m_scene.paint(p, size, m_time);

    const auto& layers = m_scene.style().layers;
    if (m_selected < 0 || m_selected >= static_cast<int>(layers.size()) || !layers[static_cast<size_t>(m_selected)].activeAt(m_time)) return;
    const QRectF place = m_scene.hitRect(m_selected, size);
    if (place.isEmpty()) return;
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(0, 0, 0, 160), 3.0));
    p.drawRect(place);
    p.setPen(QPen(Qt::white, 1.0, layers[static_cast<size_t>(m_selected)].locked ? Qt::DotLine : Qt::DashLine));
    p.drawRect(place);
}

void ShowcasePreview::setSelected(int index) {
    m_selected = index;
    update();
}

QPointF ShowcasePreview::toFrame(const QPointF& widget) const { return (widget - m_origin) / std::max(m_scale, 1e-6); }

int ShowcasePreview::layerAt(const QPointF& frame) const {
    const ShowcaseStyle& style = m_scene.style();
    const QSizeF size(style.frameSize());
    for (int i = static_cast<int>(style.layers.size()) - 1; i >= 0; --i) {
        const ShowcaseLayer& layer = style.layers[static_cast<size_t>(i)];
        if (layer.activeAt(m_time) && m_scene.hitRect(i, size).contains(frame)) return i;
    }
    return -1;
}

void ShowcasePreview::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) return;
    const QPointF frame = toFrame(event->position());
    const int hit = layerAt(frame);
    if (hit < 0) return;
    emit layerPicked(hit);
    const ShowcaseLayer& layer = m_scene.style().layers[static_cast<size_t>(hit)];
    if (layer.locked) return;
    m_drag = hit;
    m_grab = frame;
    m_grabStart = QPointF(layer.offsetX, layer.offsetY);
    setCursor(Qt::ClosedHandCursor);
}

void ShowcasePreview::mouseMoveEvent(QMouseEvent* event) {
    const QPointF frame = toFrame(event->position());
    if (m_drag < 0) {
        const int hit = layerAt(frame);
        const bool movable = hit >= 0 && !m_scene.style().layers[static_cast<size_t>(hit)].locked;
        setCursor(movable ? Qt::OpenHandCursor : Qt::ArrowCursor);
        return;
    }
    const QSizeF size(m_scene.style().frameSize());
    const QPointF moved = frame - m_grab;
    const auto tenth = [](double v) { return std::round(v * 10.0) / 10.0; };
    emit layerMoved(m_drag, tenth(m_grabStart.x() + moved.x() * 100.0 / size.width()),
                    tenth(m_grabStart.y() + moved.y() * 100.0 / size.height()));
}

void ShowcasePreview::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) return;
    m_drag = -1;
    setCursor(Qt::ArrowCursor);
}

ShowcaseTimeline::ShowcaseTimeline(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setFixedHeight(kRuler + rowHeight());
}

void ShowcaseTimeline::setLayers(const std::vector<ShowcaseLayer>& layers, double duration, int selected) {
    m_layers = layers;
    m_duration = std::max(1.0, duration);
    m_selected = selected;
    setFixedHeight(kRuler + rowHeight() * std::max(1, static_cast<int>(m_layers.size())));
    update();
}

void ShowcaseTimeline::setTime(double seconds) {
    if (seconds == m_time) return;
    m_time = seconds;
    update();
}

double ShowcaseTimeline::xAt(double seconds) const {
    const double x0 = kNameWidth + 6.0, x1 = std::max(x0 + 1.0, width() - 12.0);
    return x0 + (x1 - x0) * seconds / m_duration;
}

double ShowcaseTimeline::secondsAt(double x) const {
    const double x0 = kNameWidth + 6.0, x1 = std::max(x0 + 1.0, width() - 12.0);
    return std::clamp((x - x0) / (x1 - x0), 0.0, 1.0) * m_duration;
}

int ShowcaseTimeline::stackIndexAt(double y) const {
    if (y < kRuler) return -1;
    const int row = static_cast<int>((y - kRuler) / rowHeight());
    const int count = static_cast<int>(m_layers.size());
    return row < count ? count - 1 - row : -1; // the front one is the first row
}

QRectF ShowcaseTimeline::barOf(const ShowcaseLayer& layer, int row) const {
    const double end = layer.end > layer.start ? std::min(layer.end, m_duration) : m_duration;
    const double left = xAt(layer.start), right = std::max(left + 3.0, xAt(end));
    return QRectF(left, kRuler + row * rowHeight() + 5.0, right - left, rowHeight() - 10.0);
}

void ShowcaseTimeline::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QPalette& pal = palette();
    const QColor accent = pal.color(QPalette::Highlight), muted = pal.color(QPalette::Mid), text = pal.color(QPalette::Text);
    p.fillRect(rect(), pal.color(QPalette::Base));

    // The ruler: a tick every step that gives about ten of them.
    double step = 300.0;
    for (double candidate : {1.0, 2.0, 5.0, 10.0, 15.0, 30.0, 60.0, 120.0}) {
        if (m_duration / candidate <= 10.0) {
            step = candidate;
            break;
        }
    }
    p.setPen(pal.color(QPalette::PlaceholderText));
    double free = 0.0; // where the last label ends
    for (double sec = 0.0; sec <= m_duration; sec += step) {
        const double x = xAt(sec);
        p.drawLine(QPointF(x, kRuler - 6), QPointF(x, kRuler));
        const QString label = timeText(sec);
        const double end = x + 3 + p.fontMetrics().horizontalAdvance(label);
        if (x < free || end > width()) continue;
        p.drawText(QPointF(x + 3, kRuler - 7), label);
        free = end + 4.0;
    }

    const int count = static_cast<int>(m_layers.size());
    for (int row = 0; row < count; ++row) {
        const int index = count - 1 - row;
        const ShowcaseLayer& layer = m_layers[static_cast<size_t>(index)];
        const QRectF line(0, kRuler + row * rowHeight(), width(), rowHeight());
        if (index == m_selected) {
            QColor c = accent;
            c.setAlphaF(0.14);
            p.fillRect(line, c);
        }
        // The dot: filled when the layer shows.
        const QPointF dot(11.0, line.center().y());
        p.setPen(QPen(layer.visible ? accent : muted, 1.5));
        p.setBrush(layer.visible ? accent : Qt::NoBrush);
        p.drawEllipse(dot, 4.0, 4.0);
        p.setBrush(Qt::NoBrush);
        p.setPen(layer.visible ? text : muted);
        p.drawText(QRectF(22, line.top(), kNameWidth - 26, rowHeight()), Qt::AlignVCenter,
                   p.fontMetrics().elidedText(layerLabel(layer), Qt::ElideRight, kNameWidth - 30));

        // The bar: where the layer shows. Dashed when locked, outlined when selected.
        QColor fill = layer.visible ? accent : muted;
        fill.setAlphaF(layer.visible ? 0.7 : 0.3);
        QPen edge(Qt::NoPen);
        if (index == m_selected) edge = QPen(text, 1.5);
        if (layer.locked) edge = QPen(text, 1.0, Qt::DashLine);
        p.setPen(edge);
        p.setBrush(fill);
        p.drawRoundedRect(barOf(layer, row), 4, 4);
    }
    p.setPen(QPen(QColor(255, 80, 80), 1.5));
    p.drawLine(QPointF(xAt(m_time), kRuler), QPointF(xAt(m_time), height()));
}

void ShowcaseTimeline::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) return;
    const QPointF pos = event->position();
    if (pos.y() < kRuler) {
        emit seekRequested(secondsAt(pos.x()));
        return;
    }
    const int index = stackIndexAt(pos.y());
    if (index < 0) return;
    if (pos.x() < 22) {
        emit shownToggled(index);
        return;
    }
    emit selected(index);
    if (pos.x() < kNameWidth) return;

    const ShowcaseLayer& layer = m_layers[static_cast<size_t>(index)];
    const QRectF bar = barOf(layer, static_cast<int>(m_layers.size()) - 1 - index);
    constexpr double edge = 6.0;
    if (std::abs(pos.x() - bar.left()) <= edge) m_drag = Drag::Start;
    else if (std::abs(pos.x() - bar.right()) <= edge) m_drag = Drag::End;
    else if (bar.contains(pos)) m_drag = Drag::Move;
    else {
        emit seekRequested(secondsAt(pos.x()));
        return;
    }
    if (layer.locked) {
        m_drag = Drag::None;
        return;
    }
    m_dragIndex = index;
    m_grabSeconds = secondsAt(pos.x());
    m_origStart = layer.start;
    m_origEnd = layer.end;
}

void ShowcaseTimeline::mouseMoveEvent(QMouseEvent* event) {
    const QPointF pos = event->position();
    if (m_drag == Drag::None) {
        Qt::CursorShape shape = Qt::ArrowCursor;
        const int index = stackIndexAt(pos.y());
        if (index >= 0 && pos.x() >= kNameWidth && !m_layers[static_cast<size_t>(index)].locked) {
            const QRectF bar = barOf(m_layers[static_cast<size_t>(index)], static_cast<int>(m_layers.size()) - 1 - index);
            if (std::abs(pos.x() - bar.left()) <= 6.0 || std::abs(pos.x() - bar.right()) <= 6.0) shape = Qt::SizeHorCursor;
            else if (bar.contains(pos)) shape = Qt::SizeAllCursor;
        }
        setCursor(shape);
        return;
    }
    // Every step is worked out from where the drag began, so that it never drifts.
    const double now = secondsAt(pos.x());
    const bool unbounded = m_origEnd <= m_origStart;
    switch (m_drag) {
    case Drag::Move: {
        if (unbounded) {
            emit timingChanged(m_dragIndex, std::clamp(m_origStart + now - m_grabSeconds, 0.0, m_duration), 0.0);
        } else {
            const double len = m_origEnd - m_origStart;
            const double start = std::clamp(m_origStart + now - m_grabSeconds, 0.0, std::max(0.0, m_duration - len));
            emit timingChanged(m_dragIndex, start, start + len);
        }
        break;
    }
    case Drag::Start: {
        const double end = unbounded ? m_duration : m_origEnd;
        emit timingChanged(m_dragIndex, std::clamp(now, 0.0, std::max(0.0, end - 0.1)), m_origEnd);
        break;
    }
    case Drag::End:
        emit timingChanged(m_dragIndex, m_origStart, std::max(m_origStart + 0.1, std::min(now, m_duration)));
        break;
    case Drag::None: break;
    }
}

void ShowcaseTimeline::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) return;
    m_drag = Drag::None;
    m_dragIndex = -1;
}

} // namespace utau::ui

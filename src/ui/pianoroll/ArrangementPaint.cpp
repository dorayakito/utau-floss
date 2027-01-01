// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// ArrangementWidget: painting.
#include "ui/pianoroll/ArrangementWidget.hpp"
#include "audio/playback/BackingAudio.hpp"
#include "ui/app/AppStyle.hpp"
#include "ui/pianoroll/ArrangementMetrics.hpp"
#include "ui/pianoroll/PianoRollWidget.hpp"
#include "ui/app/Translator.hpp"

#include <QFileInfo>
#include <QPainter>

#include <algorithm>
#include <cmath>

namespace utau::ui {

using namespace arrangement;

namespace {
constexpr double kMinPitchSpan = 10.0;

QColor mixed(const QColor& a, const QColor& b, double amount) {
    const auto m = [&](int x, int y) { return static_cast<int>(std::lround(x * amount + y * (1.0 - amount))); };
    return QColor(m(a.red(), b.red()), m(a.green(), b.green()), m(a.blue(), b.blue()));
}

QString elided(const QPainter& p, const QString& text, double width) {
    return p.fontMetrics().elidedText(text, Qt::ElideRight, static_cast<int>(width));
}

void drawButton(QPainter& p, const QRectF& r, const QString& text, bool on, const QColor& onFill, const QColor& onInk, bool hot) {
    const Look& c = look();
    const QRectF b = r.adjusted(0.5, 0.5, -0.5, -0.5);
    p.setPen(QPen(on ? onFill.darker(120) : hot ? c.accent : c.border, 1.0));
    p.setBrush(on ? onFill : c.control);
    p.drawRoundedRect(b, 4, 4);
    p.setPen(on ? onInk : c.ink);
    p.setFont(uiFont(11.5, true));
    p.drawText(b, Qt::AlignCenter, text);
}
} // namespace

void ArrangementWidget::drawSlider(QPainter& p, const QRectF& r, double filled, bool centered, const QString& text) const {
    const Look& c = look();
    const QRectF b = r.adjusted(0.5, 0.5, -0.5, -0.5);
    p.setPen(Qt::NoPen);
    p.setBrush(c.control);
    p.drawRoundedRect(b, 4, 4);
    QColor fill = c.accent;
    fill.setAlphaF(0.35f);
    p.setBrush(fill);
    const double from = centered ? b.center().x() : b.left();
    const double to = b.left() + std::clamp(filled, 0.0, 1.0) * b.width();
    if (std::abs(to - from) >= 1.0) p.drawRect(QRectF(std::min(from, to), b.top() + 1.0, std::abs(to - from), b.height() - 2.0));
    p.setPen(QPen(c.border, 1.0));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(b, 4, 4);
    p.setPen(c.ink);
    p.setFont(uiFont(10, false));
    p.drawText(b, Qt::AlignCenter, text);
}

void ArrangementWidget::drawRuler(QPainter& p) const {
    const Look& c = look();
    const double left = headerWidth();
    p.fillRect(QRectF(0, 0, width(), kRulerPx), c.panel);
    p.save();
    p.setClipRect(QRectF(left, 0, width() - left, kRulerPx));
    if (m_roll->loopTo() > m_roll->loopFrom()) {
        QColor loop = m_roll->loopOn() ? c.accent : c.dim;
        loop.setAlphaF(0.35f);
        p.fillRect(QRectF(xOf(m_roll->loopFrom()), 0, xOf(m_roll->loopTo()) - xOf(m_roll->loopFrom()), kRulerPx), loop);
    }
    constexpr int kBar = core::kTicksPerBeat * 4;
    const double barPx = xOf(viewFrom() + kBar) - xOf(viewFrom());
    int every = 1; // bars between two numbers, so that they do not run into each other
    while (barPx * every < 30.0 && every < 4096) every *= 2;
    p.setFont(uiFont(10, false));
    for (int bar = static_cast<int>(viewFrom() / kBar) / every * every; bar * static_cast<double>(kBar) <= viewFrom() + viewSpan(); bar += every) {
        const double x = xOf(bar * static_cast<double>(kBar));
        p.fillRect(QRectF(x, 4, 1, kRulerPx - 4), c.border);
        p.setPen(c.dim);
        p.drawText(QPointF(x + 3, kRulerPx - 5), QString::number(bar));
    }
    p.restore();
    p.fillRect(QRectF(0, kRulerPx - 1.0, width(), 1.0), c.line);
}

void ArrangementWidget::drawHeader(QPainter& p, int row) const {
    const Layer& layer = m_layers[static_cast<size_t>(row)];
    const Look& c = look();
    const bool active = row == m_active;
    const bool anySolo = std::any_of(m_layers.begin(), m_layers.end(), [](const Layer& l) { return l.solo; });
    const bool heard = anySolo ? layer.solo : !layer.muted;
    const QRectF r = rowRect(row);
    const QColor color = layer.color.isValid() ? layer.color : QColor(0, 165, 225);
    const auto hot = [&](Part part) { return m_hover == Hit{row, part}; };

    QColor head = active ? c.tint : c.panel;
    if (!active && m_hover.row == row && m_hover.part != Part::Notes) head = c.hover;
    p.fillRect(QRectF(0, r.top(), headerWidth(), rowPx()), head);
    p.fillRect(QRectF(0, r.top(), active ? 6.0 : 4.0, rowPx()), color);
    const QColor ink = active ? c.onTint : c.ink;
    const QColor nameInk = heard ? ink : mixed(ink, head, 0.6);
    const double face = tall() ? 30.0 : 22.0;
    if (!layer.face.isNull()) p.drawPixmap(QRectF(10.0, r.top() + (rowPx() - face) / 2.0, face, face).toRect(), layer.face);
    p.setFont(uiFont(12.5, active));
    p.setPen(nameInk);
    const double nameLeft = tall() ? 46.0 : 38.0;
    const double nameEnd = !tall() && wide() ? 122.0 : headerWidth() - 92.0; // one line: the singer follows
    const QRectF nameRect(nameLeft, partRect(row, Part::Fx).top(), nameEnd - nameLeft, 18.0);
    p.drawText(nameRect, Qt::AlignVCenter | Qt::AlignLeft, elided(p, layer.name, nameRect.width()));

    // Singer and phonemizer open their menus: a frame shows under the pointer.
    const auto choice = [&](Part part, const QString& text) {
        const QRectF b = partRect(row, part);
        if (b.isEmpty()) return;
        if (hot(part)) {
            p.setPen(QPen(c.accent, 1.0));
            p.setBrush(c.control);
            p.drawRoundedRect(b.adjusted(0.5, 0.5, -0.5, -0.5), 4, 4);
        }
        p.setFont(uiFont(10, false));
        p.setPen(mixed(nameInk, head, 0.7));
        p.drawText(b.adjusted(2, 0, -2, 0), Qt::AlignVCenter | Qt::AlignLeft, elided(p, text, b.width() - 4));
    };
    choice(Part::Singer, layer.singer.isEmpty() ? T("No voicebank") : layer.singer);
    choice(Part::Phonemizer, layer.phonemizer);
    if (wide() && tall()) {
        const int volume = static_cast<int>(std::lround(layer.volume * 100.0));
        const int pan = static_cast<int>(std::lround(layer.pan * 100.0));
        drawSlider(p, partRect(row, Part::Volume), layer.volume / 2.0, false, QStringLiteral("%1%").arg(volume));
        drawSlider(p, partRect(row, Part::Pan), (layer.pan + 1.0) / 2.0, true,
                   pan == 0 ? QStringLiteral("C") : (pan < 0 ? T("L") : T("R")) + QString::number(std::abs(pan)));
    }
    drawButton(p, partRect(row, Part::Fx), QStringLiteral("FX"), layer.effects > 0, c.accent, c.onAccent, hot(Part::Fx));
    drawButton(p, partRect(row, Part::Mute), T("M"), layer.muted, QColor(0xF2, 0xB2, 0x4B), QColor(0x33, 0x22, 0x00), hot(Part::Mute));
    drawButton(p, partRect(row, Part::Solo), T("S"), layer.solo, c.accent, c.onAccent, hot(Part::Solo));
}

void ArrangementWidget::drawNotes(QPainter& p, int row) const {
    const Layer& layer = m_layers[static_cast<size_t>(row)];
    const Look& c = look();
    const bool active = row == m_active;
    const bool anySolo = std::any_of(m_layers.begin(), m_layers.end(), [](const Layer& l) { return l.solo; });
    const bool heard = anySolo ? layer.solo : !layer.muted;
    const QRectF r = rowRect(row);
    const QColor field = m_roll->overviewStyle().background;
    const QColor color = layer.color.isValid() ? layer.color : QColor(0, 165, 225);
    const double left = headerWidth();

    p.save();
    p.setClipRect(QRectF(left, std::max<double>(r.top(), kRulerPx), width() - left, rowPx()), Qt::IntersectClip);
    p.fillRect(QRectF(left, r.top(), width() - left, rowPx()), active ? mixed(color, field, 0.10) : field);
    const std::vector<Span> notes = spansOf(row);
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
        for (const Block& b : blocksOf(row)) {
            const bool selected = m_selected.count({row, b.ids.front()}) > 0;
            const double x = xOf(b.from);
            p.setPen(selected ? QPen(c.accent, 2.0) : QPen(mixed(color, field, 0.55 * strength), 1.0));
            p.setBrush(mixed(color, field, (selected ? 0.5 : active ? 0.34 : 0.20) * strength));
            p.drawRoundedRect(QRectF(x, top, std::max(3.0, xOf(b.to) - x), bottom - top).adjusted(0.5, 0.5, -0.5, 0.5), 3, 3);
        }
        const QColor dark = c.dark ? color.lighter(125) : color.darker(125);
        const QColor noteColor = mixed(active ? dark : color, field, strength);
        for (const Span& n : notes) {
            const double x = xOf(n.start);
            const double y = top + 3.0 + (high - n.pitch) / (high - low) * (bottom - top - 7.5);
            p.fillRect(QRectF(x, y, std::max(1.0, xOf(n.start + n.length) - x - 0.8), 2.6), noteColor);
        }
    }
    p.restore();
}

void ArrangementWidget::drawBackingRow(QPainter& p, int row) const {
    const int index = row - layerCount();
    const auto& backing = m_roll->backings()[static_cast<size_t>(index)];
    const Look& c = look();
    const QRectF r = rowRect(row);
    const double left = headerWidth();
    p.fillRect(QRectF(0, r.top(), left, rowPx()), m_hover.row == row && m_hover.part != Part::BackingWave ? c.hover : c.panel);
    p.setFont(uiFont(11.5, false));
    const bool silent = backing.muted || std::any_of(m_layers.begin(), m_layers.end(), [](const Layer& l) { return l.solo; });
    p.setPen(silent ? c.dim : c.ink);
    const QRectF nameRect(12.0, partRect(row, Part::BackingMute).top(), tall() ? left - 108.0 : left - (wide() ? 176.0 : 108.0), 18.0);
    p.drawText(nameRect, Qt::AlignVCenter | Qt::AlignLeft,
               elided(p, QFileInfo(QString::fromStdString(backing.path)).fileName(), nameRect.width()));
    drawButton(p, partRect(row, Part::BackingFx), QStringLiteral("FX"), backing.effects > 0, c.accent, c.onAccent,
               m_hover == Hit{row, Part::BackingFx});
    drawButton(p, partRect(row, Part::BackingMute), T("M"), backing.muted, QColor(0xF2, 0xB2, 0x4B), QColor(0x33, 0x22, 0x00),
               m_hover == Hit{row, Part::BackingMute});
    if (const QRectF volume = partRect(row, Part::BackingVolume); !volume.isEmpty()) drawSlider(p, volume,
               (backing.gainDb - core::kMinBackingGainDb) / (core::kMaxBackingGainDb - core::kMinBackingGainDb), false,
               QStringLiteral("%1 dB").arg(std::lround(backing.gainDb)));

    p.save();
    p.setClipRect(QRectF(left, std::max<double>(r.top(), kRulerPx), width() - left, rowPx()), Qt::IntersectClip);
    p.fillRect(QRectF(left, r.top(), width() - left, rowPx()), m_roll->overviewStyle().background);
    if (!backing.audio) {
        p.setFont(uiFont(10.5, false));
        p.setPen(c.dim);
        p.drawText(QRectF(left + 8, r.top(), width() - left - 8, rowPx()), Qt::AlignVCenter | Qt::AlignLeft, backing.status);
    } else {
        QColor wave = silent ? c.dim : c.accent;
        wave.setAlphaF(0.75f);
        const double middle = r.top() + rowPx() / 2.0, half = rowPx() / 2.0 - 4.0;
        const auto frameAt = [&](double x) {
            return (m_roll->msOfTick(tickAt(x)) - backing.offsetMs) / 1000.0 * audio::BackingAudio::kRate;
        };
        double from = frameAt(left);
        for (double x = left; x < width() - kRightPx; x += 1.0) {
            const double to = frameAt(x + 1.0);
            float low = 0.0f, high = 0.0f;
            backing.audio->range(from, to, low, high);
            if (high > low) p.fillRect(QRectF(x, middle - high * half, 1.0, std::max(1.0, (high - low) * half)), wave);
            from = to;
        }
    }
    p.restore();
}

void ArrangementWidget::drawRow(QPainter& p, int row) const {
    if (row < layerCount()) {
        drawHeader(p, row);
        drawNotes(p, row);
    } else {
        drawBackingRow(p, row);
    }
    const QRectF r = rowRect(row);
    p.setPen(QPen(look().line, 1.0));
    p.drawLine(QPointF(0, r.bottom() - 0.5), QPointF(width(), r.bottom() - 0.5));
}

void ArrangementWidget::renderContent() {
    const qreal dpr = devicePixelRatioF();
    m_content = QPixmap(size() * dpr);
    m_content.setDevicePixelRatio(dpr);
    m_content.fill(look().panel);
    QPainter p(&m_content);
    p.setRenderHint(QPainter::Antialiasing);
    p.save();
    p.setClipRect(QRectF(0, kRulerPx, width(), height() - kRulerPx));
    for (int row = m_scroll / rowPx(); row < rowCount() && rowRect(row).top() < height(); ++row) drawRow(p, row);
    p.restore();
    drawRuler(p);
    const Look& c = look();
    p.fillRect(QRectF(headerWidth() - 1.0, 0, 1.0, height()), c.border);
    p.fillRect(QRectF(0, height() - 1.0, width(), 1.0), c.border);
    const double view = height() - 1.0 - kRulerPx;
    if (const double all = static_cast<double>(rowCount()) * rowPx(); all > view) {
        p.setPen(Qt::NoPen);
        p.setBrush(c.dim);
        p.drawRoundedRect(QRectF(width() - 5.0, kRulerPx + m_scroll / all * view + 1.0, 3.5, view * view / all - 2.0), 1.7, 1.7);
    }
}

void ArrangementWidget::drawDropPreview(QPainter& p) const {
    if (m_drag != Drag::Block || !m_moved) return;
    const QColor color = m_dropFits ? look().accent : QColor(0xD6, 0x45, 0x45);
    QColor fill = color;
    fill.setAlphaF(0.25f);
    p.save();
    p.setClipRect(QRectF(headerWidth(), kRulerPx, width() - headerWidth(), height() - kRulerPx));
    p.setPen(QPen(color, 1.6, m_dropCopy ? Qt::DashLine : Qt::SolidLine));
    p.setBrush(fill);
    for (int layer = 0; layer < layerCount(); ++layer) {
        for (const Block& b : blocksOf(layer)) {
            if (!m_selected.count({layer, b.ids.front()})) continue;
            const QRectF row = rowRect(layer + m_dropLayers);
            const double x = xOf(b.from + m_dropTicks);
            p.drawRoundedRect(QRectF(x, row.top() + 4.0, std::max(3.0, xOf(b.to + m_dropTicks) - x), rowPx() - 9.0), 3, 3);
        }
    }
    p.restore();
}

void ArrangementWidget::paintEvent(QPaintEvent* /*event*/) {
    const Look2 now = currentLook();
    if (m_content.isNull() || m_content.size() != size() * devicePixelRatioF() || m_contentRevision != now.content) {
        renderContent();
        m_contentRevision = now.content;
    }
    m_look = now;
    QPainter p(this);
    if (!p.isActive()) return;
    p.drawPixmap(0, 0, m_content);
    p.setRenderHint(QPainter::Antialiasing);
    // What the piano roll shows
    p.save();
    p.setClipRect(QRectF(headerWidth(), 0, width() - headerWidth(), height()));
    QColor wash = look().accent;
    const QRectF box(QPointF(now.left / 2.0 + 0.5, 1.0), QPointF(std::min(now.right / 2.0, width() - 1.0), height() - 2.0));
    wash.setAlphaF(0.07f);
    p.setPen(QPen(look().accent, 1.4));
    p.setBrush(wash);
    p.drawRoundedRect(box, 2, 2);
    if (now.playhead / 2.0 > headerWidth()) {
        p.setPen(QPen(m_roll->overviewStyle().playhead, 1.5));
        p.drawLine(QPointF(now.playhead / 2.0, 0), QPointF(now.playhead / 2.0, height() - 1.0));
    }
    p.restore();
    drawDropPreview(p);
    // The bottom edge can be dragged: a small handle in the middle says so.
    QColor grip = look().dim;
    grip.setAlphaF(m_drag == Drag::Height ? 0.9f : 0.45f);
    p.setPen(Qt::NoPen);
    p.setBrush(grip);
    p.drawRoundedRect(QRectF(width() / 2.0 - 14.0, height() - 4.0, 28.0, 2.5), 1.2, 1.2);
    if (m_drag == Drag::Reorder && m_moved) {
        // The row being moved follows the mouse; a line shows where it will land.
        const int to = rowAt(m_reorderY);
        const QRectF target = rowRect(to);
        const double lineY = to > m_press.row ? target.bottom() - 1.0 : target.top() + 1.0;
        p.setPen(QPen(look().accent, 2.0));
        p.drawLine(QPointF(0, lineY), QPointF(width(), lineY));
        const QRectF from = rowRect(m_press.row);
        const QRectF ghost(0, std::clamp(m_reorderY - rowPx() / 2.0, 0.0, std::max(0.0, height() - 1.0 - rowPx())), headerWidth(), rowPx());
        p.setOpacity(0.85);
        const double dpr = m_content.devicePixelRatio(); // the source is in the pixmap's own pixels
        p.drawPixmap(ghost, m_content, QRectF(from.left() * dpr, from.top() * dpr, headerWidth() * dpr, rowPx() * dpr));
        p.setOpacity(1.0);
        p.setPen(QPen(look().accent, 1.2));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(ghost.adjusted(0.5, 0.5, -0.5, -0.5), 3, 3);
    }
}

} // namespace utau::ui

// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// ArrangementWidget: rows, geometry, zoom and what can be asked of it. Painting and input are apart.
#include "ui/pianoroll/ArrangementWidget.hpp"
#include "ui/app/AppStyle.hpp"
#include "ui/pianoroll/ArrangementMetrics.hpp"
#include "ui/pianoroll/PianoRollWidget.hpp"
#include "ui/app/Translator.hpp"

#include <algorithm>
#include <bit>
#include <cmath>

namespace utau::ui {

using namespace arrangement;

ArrangementWidget::ArrangementWidget(PianoRollWidget* roll, QWidget* parent) : QWidget(parent), m_roll(roll) {
    setAccessibleName(T("Layers over time"));
    setMouseTracking(true);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setFocusPolicy(Qt::ClickFocus); // for Delete, copy and paste of blocks
    setFixedHeight(kRulerPx + kRowPx);
    connect(m_roll, &PianoRollWidget::viewPainted, this, &ArrangementWidget::syncWithRoll);
}

void ArrangementWidget::setLayers(std::vector<Layer> layers, int active) {
    const bool moved = active != m_active || layers.size() != m_layers.size();
    m_layers = std::move(layers);
    m_active = active;
    ++m_revision;
    applyHeight();
    if (moved) showActiveRow();
    update();
}

int ArrangementWidget::rowPx() const {
    // Tall once the height asked for fits the rows that way.
    const int rows = std::clamp(rowCount(), 1, kMaxRows);
    return m_userHeight >= kRulerPx + rows * kTallRowPx + 1 ? kTallRowPx : kRowPx;
}

int ArrangementWidget::rowCount() const { return layerCount() + static_cast<int>(m_roll->backings().size()); }

void ArrangementWidget::setUserHeight(int px) {
    m_userHeight = std::max(0, px);
    applyHeight();
}

void ArrangementWidget::applyHeight() {
    const int rows = std::max(1, rowCount());
    // Never taller than all the rows; at least one row.
    const int least = kRulerPx + kRowPx + 1, all = kRulerPx + rows * kTallRowPx + 1;
    const int h = m_userHeight > 0 ? std::clamp(m_userHeight, least, all) : kRulerPx + std::min(rows, kMaxRows) * kRowPx + 1;
    if (h != height() || maximumHeight() != h) setFixedHeight(h);
    clampScroll();
}

void ArrangementWidget::clampScroll() {
    m_scroll = std::clamp(m_scroll, 0, std::max(0, rowCount() * rowPx() - (height() - 1 - kRulerPx)));
}

void ArrangementWidget::showActiveRow() {
    const int top = m_active * rowPx();
    m_scroll = std::clamp(m_scroll, std::min(top, top + rowPx() - (height() - 1 - kRulerPx)), top);
    clampScroll();
}

bool ArrangementWidget::tall() const { return rowPx() == kTallRowPx; }
bool ArrangementWidget::wide() const { return width() >= 720; }
double ArrangementWidget::headerWidth() const { return wide() ? kWideHeaderPx : kNarrowHeaderPx; }

double ArrangementWidget::extent() const {
    if (m_heldExtent > 0.0) return m_heldExtent;
    // Hidden layers are not in the piano roll, but they are in the song.
    double end = std::max<double>(m_roll->contentEndTick(), m_roll->viewRange().endTick);
    for (const Layer& l : m_layers) {
        if (!l.notes.empty()) end = std::max<double>(end, l.notes.back().start + l.notes.back().length);
    }
    return std::max({1.0, end, static_cast<double>(m_roll->playheadTick())});
}

double ArrangementWidget::viewFrom() const { return m_span > 0.0 ? m_from : 0.0; }
double ArrangementWidget::viewSpan() const { return m_span > 0.0 ? m_span : extent(); }

double ArrangementWidget::xOf(double tick) const {
    return headerWidth() + (tick - viewFrom()) / viewSpan() * (width() - headerWidth() - kRightPx);
}

double ArrangementWidget::tickAt(double x) const {
    return viewFrom() + (x - headerWidth()) / std::max(1.0, width() - headerWidth() - kRightPx) * viewSpan();
}

void ArrangementWidget::zoomTo(double from, double span) {
    const double whole = extent();
    m_span = span >= whole ? 0.0 : std::max<double>(span, core::kTicksPerBeat * 8);
    m_from = m_span > 0.0 ? std::clamp(from, 0.0, std::max(0.0, whole - m_span)) : 0.0;
    update();
}

QRectF ArrangementWidget::rowRect(int row) const { return QRectF(0, kRulerPx + row * rowPx() - m_scroll, width(), rowPx()); }

QRectF ArrangementWidget::partRect(int row, Part part) const {
    const QRectF r = rowRect(row);
    const double w = headerWidth(), top = r.top() + (tall() ? 4.0 : 5.0), low = r.top() + 24.0;
    if (!tall()) {
        switch (part) {
        case Part::Singer: return wide() ? QRectF(126.0, top, 80.0, 18.0) : QRectF();
        case Part::Phonemizer:
        case Part::Volume:
        case Part::Pan: return QRectF();
        case Part::BackingVolume: return wide() ? QRectF(w - 156.0, top + 1.0, 62.0, 16.0) : QRectF();
        default: break;
        }
    }
    switch (part) {
    case Part::BackingFx:
    case Part::Fx: return QRectF(w - 88.0, top, 24.0, 18.0);
    case Part::Mute:
    case Part::BackingMute: return QRectF(w - 60.0, top, 24.0, 18.0);
    case Part::Solo: return QRectF(w - 32.0, top, 24.0, 18.0);
    case Part::Singer: return QRectF(44.0, low, wide() ? 84.0 : w - 52.0, 17.0);
    case Part::Phonemizer: return wide() ? QRectF(132.0, low, 68.0, 17.0) : QRectF();
    case Part::Volume: return wide() ? QRectF(204.0, low + 1.0, 52.0, 15.0) : QRectF();
    case Part::Pan: return wide() ? QRectF(260.0, low + 1.0, 34.0, 15.0) : QRectF();
    case Part::BackingVolume: return QRectF(12.0, low + 1.0, w - 24.0, 15.0);
    default: return QRectF();
    }
}

int ArrangementWidget::rowAt(double y) const {
    return std::clamp(static_cast<int>(std::floor((y - kRulerPx + m_scroll) / rowPx())), 0, std::max(0, layerCount() - 1));
}

ArrangementWidget::Hit ArrangementWidget::hitTest(const QPointF& pos) const {
    if (pos.y() < 0 || pos.y() >= height() - 1) return {};
    if (pos.y() < kRulerPx) return pos.x() >= headerWidth() ? Hit{-1, Part::Ruler} : Hit{};
    const int row = static_cast<int>(pos.y() - kRulerPx + m_scroll) / rowPx();
    if (row < 0 || row >= rowCount()) return {};
    const bool backing = row >= layerCount();
    if (pos.x() >= headerWidth()) return {row, backing ? Part::BackingWave : Part::Notes};
    if (backing) {
        for (Part part : {Part::BackingFx, Part::BackingMute, Part::BackingVolume}) {
            if (partRect(row, part).contains(pos)) return {row, part};
        }
        return {row, Part::BackingName};
    }
    for (Part part : {Part::Fx, Part::Mute, Part::Solo, Part::Singer, Part::Phonemizer, Part::Volume, Part::Pan}) {
        if (partRect(row, part).contains(pos)) return {row, part};
    }
    return {row, Part::Name};
}

std::vector<ArrangementWidget::Span> ArrangementWidget::spansOf(int layer) const {
    if (layer != m_active) return m_layers[static_cast<size_t>(layer)].notes;
    std::vector<Span> own;
    for (const auto& n : m_roll->notes()) {
        if (n.lyric != "R" && n.lyric != "r") own.push_back({n.startTick, n.lengthTicks, n.noteNum, n.id});
    }
    std::sort(own.begin(), own.end(), [](const Span& a, const Span& b) { return a.start < b.start; });
    return own;
}

std::vector<ArrangementWidget::Block> ArrangementWidget::blocksOf(int layer) const {
    std::vector<Block> blocks;
    for (const Span& n : spansOf(layer)) {
        if (blocks.empty() || n.start - blocks.back().to > core::kPhraseGapTicks) blocks.push_back({n.start, n.start, {}});
        blocks.back().to = std::max(blocks.back().to, n.start + n.length);
        blocks.back().ids.push_back(n.id);
    }
    return blocks;
}

int ArrangementWidget::blockAt(int layer, double x) const {
    const std::vector<Block> blocks = blocksOf(layer);
    for (int i = 0; i < static_cast<int>(blocks.size()); ++i) {
        const double left = xOf(blocks[static_cast<size_t>(i)].from);
        if (x >= left && x <= std::max(left + 3.0, xOf(blocks[static_cast<size_t>(i)].to))) return i;
    }
    return -1;
}

std::vector<core::NoteGroup> ArrangementWidget::selection() const {
    std::vector<core::NoteGroup> out;
    for (int layer = 0; layer < layerCount(); ++layer) {
        core::NoteGroup group{layer, {}};
        for (const Block& b : blocksOf(layer)) {
            if (m_selected.count({layer, b.ids.front()})) group.ids.insert(group.ids.end(), b.ids.begin(), b.ids.end());
        }
        if (!group.ids.empty()) out.push_back(std::move(group));
    }
    return out;
}

void ArrangementWidget::selectNotes(const std::vector<core::NoteGroup>& groups) {
    m_selected.clear();
    for (const core::NoteGroup& g : groups) {
        if (g.layer < 0 || g.layer >= layerCount()) continue;
        const std::set<int> ids(g.ids.begin(), g.ids.end());
        for (const Block& b : blocksOf(g.layer)) {
            if (std::any_of(b.ids.begin(), b.ids.end(), [&](int id) { return ids.count(id) > 0; })) {
                m_selected.insert({g.layer, b.ids.front()});
            }
        }
    }
    ++m_revision;
    update();
}

std::uint64_t ArrangementWidget::contentRevision() const {
    std::uint64_t h = m_roll->overviewRevision();
    const auto add = [&h](std::uint64_t v) { h = (h ^ v) * 1099511628211ULL; };
    for (std::uint64_t v : {m_revision, std::bit_cast<std::uint64_t>(viewFrom()), std::bit_cast<std::uint64_t>(viewSpan()),
                            static_cast<std::uint64_t>(m_scroll),
                            static_cast<std::uint64_t>(m_hover.row + 1) * 32 + static_cast<std::uint64_t>(m_hover.part),
                            static_cast<std::uint64_t>(look().window.rgba()), static_cast<std::uint64_t>(look().accent.rgba())}) {
        add(v);
    }
    for (const auto& b : m_roll->backings()) {
        add(std::bit_cast<std::uint64_t>(b.offsetMs));
        add(std::bit_cast<std::uint64_t>(b.gainDb));
        add(static_cast<std::uint64_t>(b.muted) + 2 * static_cast<std::uint64_t>(b.audio != nullptr));
        add(static_cast<std::uint64_t>(qHash(b.status)));
    }
    add(static_cast<std::uint64_t>(m_roll->loopFrom()));
    add(static_cast<std::uint64_t>(m_roll->loopTo()) * 2 + static_cast<std::uint64_t>(m_roll->loopOn()));
    return h;
}

ArrangementWidget::Look2 ArrangementWidget::currentLook() const {
    const auto view = m_roll->viewRange();
    // Half pixels: a long song moves less than that per frame.
    const auto half = [](double x) { return static_cast<int>(std::lround(x * 2.0)); };
    return {contentRevision(), half(xOf(view.startTick)), half(xOf(view.endTick)), half(xOf(m_roll->playheadTick()))};
}

void ArrangementWidget::syncWithRoll() {
    if (!isVisible()) return;
    if (rowCount() * rowPx() + kRulerPx + 1 != height()) applyHeight(); // an instrumental came or went
    // Zoomed in, the stretch shown turns the page with the playhead.
    const int playhead = m_roll->playheadTick();
    if (m_span > 0.0 && m_drag == Drag::None && playhead != m_lastPlayhead && (playhead < m_from || playhead > m_from + m_span)) {
        zoomTo(playhead, m_span);
    }
    m_lastPlayhead = playhead;
    if (currentLook() == m_look) return;
    update();
}

} // namespace utau::ui

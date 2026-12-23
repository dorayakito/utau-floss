// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// PianoRollWidget: crossfades and envelope editing.
#include "ui/pianoroll/PianoRollWidget.hpp"
#include "ui/app/AppStyle.hpp"
#include "ui/pianoroll/JunctionMarks.hpp"
#include "ui/app/Translator.hpp"
#include "core/model/PitchCurve.hpp"

#include <QPainter>

#include <algorithm>
#include <cmath>

namespace utau::ui {

// ---------------------------------------------------------------------------
// Crossfades & envelope editing
// ---------------------------------------------------------------------------

namespace {
constexpr int kHandleRadius = 5;
constexpr int kAdjacencyTicks = 10; ///< Notes this close are treated as connected
} // namespace

void PianoRollWidget::setCrossfades(std::vector<Crossfade> crossfades) {
    if (m_dragMode == DragMode::Crossfade) return; // keep the live drag preview
    m_crossfades = std::move(crossfades);
    update();
}

double PianoRollWidget::tickToXF(double tick) const {
    const double pxPerTick = m_pixelsPerBeat / static_cast<double>(core::kTicksPerBeat);
    return kKeyWidth + tick * pxPerTick - m_scrollX;
}

double PianoRollWidget::xToTickF(double x) const {
    const double pxPerTick = m_pixelsPerBeat / static_cast<double>(core::kTicksPerBeat);
    return (x - kKeyWidth + m_scrollX) / pxPerTick;
}

double PianoRollWidget::noteDurMs(const core::Note& note) const {
    return std::max(1.0, spanMs(note.startTick, note.startTick + note.lengthTicks));
}

QRect PianoRollWidget::paramLaneRect() const { return laneRect(m_laneIdx); }

// Lane mapping shared by drawing and editing: 0..150% spans the lane height.
PianoRollWidget::Ties PianoRollWidget::findTies() const {
    Ties ties;
    if (std::none_of(m_notes.begin(), m_notes.end(),
                     [](const core::Note& n) { return core::isContinuationLyric(n.lyric); })) return ties;
    std::vector<core::Note> sorted = m_notes;
    std::stable_sort(sorted.begin(), sorted.end(), [](const core::Note& a, const core::Note& b) {
        return a.startTick < b.startTick;
    });
    for (size_t i = 1; i < sorted.size(); ++i) {
        if (!core::isTiedToPrevious(sorted, i, m_tempo)) continue;
        ties.toPrevious.insert(sorted[i].id);
        ties.toNext.insert(sorted[i - 1].id);
    }
    return ties;
}

core::Envelope PianoRollWidget::Ties::audible(const core::Note& note) const {
    core::Envelope env = note.envelope;
    const bool prev = toPrevious.count(note.id) > 0;
    const bool next = toNext.count(note.id) > 0;
    if (prev) {
        env.p1 = env.p2 = env.p5 = 0.0;
        env.v1 = env.v2 = env.v5 = next ? 100.0 : env.v3;
    }
    if (next) {
        env.p3 = env.p4 = 0.0;
        env.v3 = env.v4 = env.v5;
    }
    return env;
}

QPointF PianoRollWidget::envelopeHandlePos(const core::Note& note, int pointIdx) const {
    const QRect area = paramLaneRect();
    const double durMs = noteDurMs(note);
    const auto pts = core::envelopePoints(note.envelope, durMs);
    const auto& pt = pts[static_cast<size_t>(std::clamp(pointIdx, 0, 6))];
    const double x1 = tickToXF(note.startTick);
    const double x2 = tickToXF(note.startTick + note.lengthTicks);
    const double frac = std::clamp(pt.timeMs / durMs, 0.0, 1.0);
    const double y = area.bottom() - 4 - (std::clamp(pt.value, 0.0, 1.5) / 1.5) * (area.height() - 10);
    return QPointF(x1 + frac * (x2 - x1), y);
}

bool PianoRollWidget::hitTestEnvelopePoint(const QPoint& pos, int& outNoteId, int& outPointIdx) const {
    double best = kHandleRadius + 2.0;
    outNoteId = -1;
    outPointIdx = -1;
    const Ties ties = findTies();
    for (const auto& n : m_notes) {
        if (n.lyric == "R" || n.lyric == "r") continue;
        for (int idx = 1; idx <= 5; ++idx) {
            if (ties.hidesPoint(n.id, idx)) continue;
            const QPointF hp = envelopeHandlePos(n, idx);
            const double d = std::hypot(hp.x() - pos.x(), hp.y() - pos.y());
            if (d < best) {
                best = d;
                outNoteId = n.id;
                outPointIdx = idx;
            }
        }
    }
    return outNoteId >= 0;
}

PianoRollWidget::CrossfadeSpan PianoRollWidget::crossfadeSpan(const Crossfade& xf) const {
    // Real crossfades are a few pixels wide at most zooms, so they are widened to be seen and grabbed.
    const double ms = spanMs(xf.startTick, xf.endTick);
    const core::Note* prev = noteById(xf.prevNoteId);
    const core::Note* next = noteById(xf.nextNoteId);
    CrossfadeSpan span;
    if (!prev || !next) return span;
    const double pxPerTick = m_pixelsPerBeat / static_cast<double>(core::kTicksPerBeat);
    const double room = 0.8 * pxPerTick * std::min(prev->lengthTicks, next->lengthTicks);
    span.pxPerMs = std::max(0.84, pxPerTick / std::max(1e-9, spanMs(xf.startTick, xf.startTick + 1.0)));
    if (ms * span.pxPerMs > room) span.pxPerMs = room / std::max(1.0, ms);
    const double center = tickToXF(next->startTick), half = std::max(3.0, ms * span.pxPerMs / 2.0);
    span.left = center - half;
    span.right = center + half;
    return span;
}

int PianoRollWidget::hitTestCrossfadeHandle(const QPoint& pos) const {
    if (m_paramMode != ParamMode::Crossfade || !paramLaneRect().contains(pos)) return -1;
    int best = -1;
    double nearest = kHandleRadius + 3.5;
    for (size_t i = 0; i < m_crossfades.size(); ++i) {
        const CrossfadeSpan span = crossfadeSpan(m_crossfades[i]);
        const double d = std::min(std::abs(span.left - pos.x()), std::abs(span.right - pos.x()));
        if (d < nearest) {
            nearest = d;
            best = static_cast<int>(i);
        }
    }
    return best;
}

core::Note* PianoRollWidget::adjacentNote(const core::Note& note, bool next) {
    core::Note* best = nullptr;
    for (auto& n : m_notes) {
        if (n.id == note.id || n.lyric == "R" || n.lyric == "r") continue;
        const int gap = next ? n.startTick - (note.startTick + note.lengthTicks)
                             : note.startTick - (n.startTick + n.lengthTicks);
        if (std::abs(gap) <= kAdjacencyTicks) {
            if (!best || (next ? n.startTick < best->startTick : n.startTick > best->startTick)) best = &n;
        }
    }
    return best;
}

void PianoRollWidget::setEnvelopePointFromPos(core::Note& note, int pointIdx, const QPoint& pos) {
    const QRect area = paramLaneRect();
    const double durMs = noteDurMs(note);
    const double x1 = tickToXF(note.startTick);
    const double x2 = tickToXF(note.startTick + note.lengthTicks);
    const double tMs = std::clamp((pos.x() - x1) / std::max(1.0, x2 - x1), 0.0, 1.0) * durMs;
    const double pct = std::clamp((area.bottom() - 4.0 - pos.y()) / std::max(1, area.height() - 10) * 150.0,
                                  0.0, 150.0);
    auto& e = note.envelope;
    switch (pointIdx) {
    case 1: e.p1 = tMs; e.v1 = pct; break;
    case 2: e.p2 = std::max(0.0, tMs - e.p1); e.v2 = pct; break;
    case 3: e.p5 = std::max(0.0, tMs - e.p1 - e.p2); e.v5 = pct; break;
    case 4: e.p3 = std::max(0.0, (durMs - e.p4) - tMs); e.v3 = pct; break;
    case 5: e.p4 = std::max(0.0, durMs - tMs); e.v4 = pct; break;
    default: break;
    }
}

// Link: a note's fade-out (points 4/5) and the next note's fade-in (points 2/1) mirror
// each other, so both sides of the junction form one continuous crossfade.
void PianoRollWidget::linkEnvelopeNeighbors(const core::Note& edited, int pointIdx) {
    if (!m_envelopeLink) return;
    if (pointIdx == 4 || pointIdx == 5) {
        if (auto* nxt = adjacentNote(edited, true)) {
            nxt->envelope.p1 = edited.envelope.p4;
            nxt->envelope.v1 = edited.envelope.v4;
            nxt->envelope.p2 = edited.envelope.p3;
            nxt->envelope.v2 = edited.envelope.v3;
        }
    } else if (pointIdx == 1 || pointIdx == 2) {
        if (auto* prv = adjacentNote(edited, false)) {
            prv->envelope.p4 = edited.envelope.p1;
            prv->envelope.v4 = edited.envelope.v1;
            prv->envelope.p3 = edited.envelope.p2;
            prv->envelope.v3 = edited.envelope.v2;
        }
    }
}

void PianoRollWidget::setCrossfadeLength(int crossfadeIdx, double lengthMs) {
    if (crossfadeIdx < 0 || crossfadeIdx >= static_cast<int>(m_crossfades.size())) return;
    auto& xf = m_crossfades[static_cast<size_t>(crossfadeIdx)];
    auto* next = findNoteById(xf.nextNoteId);
    if (!next) return;
    const double ms = std::clamp(lengthMs, 0.0, noteDurMs(*next) * 0.75);
    next->voiceOverlapOverrideMs = ms;
    xf.explicitLength = true;
    xf.endTick = tickAfterMs(xf.startTick, ms);
    if (m_envelopeLink) {
        next->envelope.p1 = 0.0;
        next->envelope.p2 = ms;
        if (auto* prev = findNoteById(xf.prevNoteId)) {
            prev->envelope.p4 = 0.0;
            prev->envelope.p3 = ms;
        }
    }
}

void PianoRollWidget::drawCrossfadeLane(QPainter& p, const QRect& area) {
    // Each transition is an X: the outgoing note fades out while the incoming one fades in.
    const double top = area.top() + 22.0, bottom = area.bottom() - 23.0;
    const double labelY = area.bottom() - 7.0;
    // The kind of each junction, by note, built once for the lane.
    std::unordered_map<int, audio::JunctionKind> kinds;
    for (const auto& j : m_junctions) kinds.emplace(j.noteId, j.kind);
    const auto kindOf = [&](int noteId) {
        const auto it = kinds.find(noteId);
        return it == kinds.end() ? audio::JunctionKind::Good : it->second;
    };
    for (size_t i = 0; i < m_crossfades.size(); ++i) {
        const auto& xf = m_crossfades[i];
        if (xf.endTick <= xf.startTick || !noteById(xf.prevNoteId) || !noteById(xf.nextNoteId)) continue;
        const CrossfadeSpan span = crossfadeSpan(xf);
        if (span.right < area.left() - 40 || span.left > area.right() + 40) continue;
        const audio::JunctionKind kind = kindOf(xf.nextNoteId);
        const bool review = kind != audio::JunctionKind::Good && kind != audio::JunctionKind::Missing;
        const QColor color = review ? markColors(m_palette.dark).review : m_palette.crossfade;
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(color, static_cast<int>(i) == m_dragCrossfadeIdx ? 2.6 : 1.8));
        p.drawPolyline(QPolygonF({QPointF(span.left - 12, top), QPointF(span.left, top), QPointF(span.right, bottom)}));
        p.drawPolyline(QPolygonF({QPointF(span.left, bottom), QPointF(span.right, top), QPointF(span.right + 12, top)}));
        // Filled once the length is set by hand.
        p.setPen(QPen(color, 1.4));
        p.setBrush(xf.explicitLength ? color : QColor(Qt::white));
        for (double x : {span.left, span.right}) p.drawRect(QRectF(x - 3, top - 3, 6, 6));
        p.setFont(uiFont(11, review));
        p.setPen(color);
        const QString text = T("%1 ms").arg(std::lround(spanMs(xf.startTick, xf.endTick)));
        p.drawText(QPointF((span.left + span.right - p.fontMetrics().horizontalAdvance(text)) / 2.0, labelY), text);
    }
    p.setFont(uiFont(11));
    p.setPen(markColors(m_palette.dark).missing);
    for (const auto& n : m_notes) {
        const NoteAlias* alias = noteAlias(n.id);
        if (!alias || !alias->missing) continue;
        const QRectF box(tickToXF(n.startTick), area.top(), n.lengthTicks * m_pixelsPerBeat / core::kTicksPerBeat, area.height());
        const QString text = T("no data");
        if (p.fontMetrics().horizontalAdvance(text) < box.width()) p.drawText(box.translated(0, 1), Qt::AlignCenter, text);
    }
}

} // namespace utau::ui

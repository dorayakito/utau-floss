// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// PianoRollWidget: painting of pitch curves, vibrato and the balloons of a drag.
#include "ui/pianoroll/PianoRollWidget.hpp"
#include "core/tools/ColorTheme.hpp"
#include "ui/app/AppStyle.hpp"
#include "ui/pianoroll/JunctionMarks.hpp"
#include "ui/app/Translator.hpp"
#include "core/model/Vibrato.hpp"
#include "core/model/PitchCurve.hpp"

#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include "ui/pianoroll/PianoRollPaintShared.hpp"

namespace utau::ui {

using namespace utau::ui::paint;

void PianoRollWidget::drawPitchCurves(QPainter& p, const QRect& area) {
    if (m_notes.empty()) return;
    if (m_pixelsPerBeat < 36.0 && m_tool != EditTool::DrawPitch) return;

    auto byStart = [](const core::Note& a, const core::Note& b) {
        return a.startTick < b.startTick;
    };
    std::vector<core::Note> sortedFallback;
    const std::vector<core::Note>* sortedPtr = &m_notes;
    if (!std::is_sorted(m_notes.begin(), m_notes.end(), byStart)) {
        sortedFallback = m_notes;
        std::stable_sort(sortedFallback.begin(), sortedFallback.end(), byStart);
        sortedPtr = &sortedFallback;
    }
    const std::vector<core::Note>& sorted = *sortedPtr;

    p.save();
    p.setClipRect(area);
    p.setRenderHint(QPainter::Antialiasing, true);

    for (size_t idx = 0; idx < sorted.size(); ++idx) {
        const auto& note = sorted[idx];
        if (note.lyric == "R" || note.lyric == "r") continue;

        // Draw the span where this note owns the pitch: from its takeover (before the note start)
        // to the next note's, where that note's curve goes on from the same point.
        double minMs = 0.0;
        double maxMs = 0.0;
        core::pitchSpanMs(sorted, idx, m_tempo, m_mode2, minMs, maxMs);
        auto xAtMs = [&](double ms) {
            return tickToXF(tickAfterMs(note.startTick, ms));
        };
        const double xStart = xAtMs(minMs);
        const double xEnd = xAtMs(maxMs);
        if (xEnd < area.left() || xStart > area.right()) continue;

        const double step = 1.0 / std::max(1.0, devicePixelRatioF());
        const double clampedStart = firstSample(xStart, area.left(), step);
        const double clampedEnd = std::min<double>(area.right(), xEnd);
        if (clampedEnd <= clampedStart) continue;

        // Same curve the synth renders: bends and portamento plus the note's own vibrato.
        auto pitchAt = [&](double timeSec) {
            return core::evaluatePitchAtTime(sorted, idx, timeSec, m_tempo, m_mode2) +
                   core::vibratoCentsAtTime(note, timeSec, m_tempo) / 100.0;
        };
        // One sample per device pixel with fractional coordinates: rounding to whole ticks and
        // pixels every 3 px drew steep bends as visible stairs.
        const double pxPerTick = m_pixelsPerBeat / static_cast<double>(core::kTicksPerBeat);
        auto pointAt = [&](double x) {
            const double tick = (x - kKeyWidth + m_scrollX) / pxPerTick;
            const double timeSec = m_tempo.secondsAt(tick);
            return QPointF(x, pitchToYF(pitchAt(timeSec)));
        };
        QPainterPath path(pointAt(clampedStart));
        for (double x = clampedStart + step; x < clampedEnd; x += step) path.lineTo(pointAt(x));
        path.lineTo(pointAt(clampedEnd));
        p.setBrush(Qt::NoBrush);
        const bool noteSelected = m_selectedIds.count(note.id) > 0 || note.id == m_selectedNoteId;
        const double curveWidth = m_pixelsPerBeat < 120.0 ? 1.15 : 1.6;
        p.setPen(QPen(noteSelected ? m_palette.pitchSel : m_palette.pitch, curveWidth,
                      Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin)); // COLOR_PTCH_*
        p.drawPath(path);

        // Draw Mode2 draggable control points (Near zoom, or when selected)
        if (m_mode2 && m_showPitchPoints && !note.pitchPoints.empty() &&
            (noteSelected || noteWidthPx(note) >= kLodNearPx)) {
            auto drawDot = [&](int tick, double pitchVal, bool isStart) {
                const QPointF c(tickToX(tick), pitchToYF(pitchVal));
                p.setBrush(isStart ? QColor(255, 236, 160) : QColor(255, 255, 255));
                p.setPen(QPen(QColor(190, 90, 60), 1.0));
                p.drawEllipse(c, 3.0, 3.0);
            };

            const int pbsTick = static_cast<int>(std::round(tickAfterMs(note.startTick, note.pbsTimeMs)));
            drawDot(pbsTick, note.noteNum + note.pbsPitchSemis, true);

            double curMs = note.pbsTimeMs;
            for (const auto& pt : note.pitchPoints) {
                curMs += pt.widthMs;
                const int ptTick = static_cast<int>(std::round(tickAfterMs(note.startTick, curMs)));
                drawDot(ptTick, note.noteNum + pt.pitchOffsetSemis, false);
            }
        }
    }

    p.restore();
}

void PianoRollWidget::drawVibratoBox(QPainter& p, const QRect& area) {
    // In the pitch screen, the vibrato of the selected note is a dashed box over its tail, with
    // handles and its depth and period, as in the mockup.
    if (!m_pitchScreen || m_selectedNoteId < 0) return;
    const core::Note* note = nullptr;
    for (const auto& n : m_notes) {
        if (n.id == m_selectedNoteId) note = &n;
    }
    if (!note || !note->vibratoCurve.empty() || note->vibratoLengthPct <= 0.0) return;

    const double tailTicks = note->lengthTicks * std::clamp(note->vibratoLengthPct, 0.0, 100.0) / 100.0;
    const int x1 = tickToX(static_cast<int>(std::lround(note->startTick + note->lengthTicks - tailTicks)));
    const int x2 = tickToX(note->startTick + note->lengthTicks);
    if (x2 < area.left() || x1 > area.right()) return;
    const double center = pitchToYF(note->noteNum);
    const double half = std::abs(center - pitchToYF(note->noteNum + note->vibratoDepthCents / 100.0));
    const QRectF box(x1, center - half, std::max(1, x2 - x1), std::max(2.0 * half, 2.0));
    const QColor accent(176, 40, 150);

    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(accent, 1.0, Qt::DashLine));
    p.setBrush(QColor(accent.red(), accent.green(), accent.blue(), 36));
    p.drawRect(box);
    // Handles: the three at the top and the one at the bottom middle.
    p.setPen(QPen(accent, 1.0));
    p.setBrush(m_palette.panel);
    const QPointF top[] = {box.topLeft(), QPointF(box.center().x(), box.top()), box.topRight(), QPointF(box.center().x(), box.bottom())};
    for (const QPointF& h : top) p.drawRect(QRectF(h.x() - 3.5, h.y() - 3.5, 7, 7));

    p.setFont(uiFont(12, true));
    p.setPen(accent);
    const QString label = T("%1 ct, %2 ms").arg(QString::number(note->vibratoDepthCents, 'f', 0)).arg(QString::number(note->vibratoPeriodMs, 'f', 0));
    const int w = QFontMetrics(p.font()).horizontalAdvance(label);
    p.drawText(QPointF(box.center().x() - w / 2.0, box.top() - 8), label);
    p.restore();
}

void PianoRollWidget::drawPitchLegend(QPainter& p, const QRect& area) {
    if (!m_pitchScreen) return;
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setFont(uiFont(12));
    const QString label = T("Your curve");
    const QRectF box(area.left() + 12, area.top() + 12, 14 + 34 + 8 + QFontMetrics(p.font()).horizontalAdvance(label) + 14, 30);
    p.setPen(QPen(m_palette.laneLine, 1.0));
    p.setBrush(m_palette.panel);
    p.drawRoundedRect(box, 6, 6);
    p.setPen(QPen(QColor(220, 60, 50), 2.0));
    p.drawLine(QPointF(box.left() + 14, box.center().y()), QPointF(box.left() + 42, box.center().y()));
    p.setPen(m_palette.text);
    p.drawText(QPointF(box.left() + 50, box.center().y() + 4), label);
    p.restore();
}

/// A length as a note value ("1/4", "1/8.", "1/4T", "3 × 1/1"), or empty when it is none of them.
QString noteValueName(int ticks) {
    static constexpr std::pair<int, const char*> kValues[] = {
        {1920, "1/1"}, {1440, "1/2."}, {960, "1/2"}, {720, "1/4."}, {640, "1/2T"}, {480, "1/4"}, {360, "1/8."}, {320, "1/4T"},
        {240, "1/8"}, {180, "1/16."}, {160, "1/8T"}, {120, "1/16"}, {90, "1/32."}, {80, "1/16T"}, {60, "1/32"}, {40, "1/32T"}, {30, "1/64"}};
    for (const auto& [t, name] : kValues) {
        if (ticks == t) return QString::fromLatin1(name);
    }
    if (ticks > 1920 && ticks % 1920 == 0) return QStringLiteral("%1 × 1/1").arg(ticks / 1920);
    return {};
}

void PianoRollWidget::drawNoteDragBalloon(QPainter& p, const QRect& area) {
    // While a note is drawn, moved or resized: its length, so the Note tab need not be open to see it.
    const bool moving = m_dragMode == DragMode::Move;
    if (!moving && m_dragMode != DragMode::ResizeLeft && m_dragMode != DragMode::ResizeRight && m_dragMode != DragMode::DrawNewNote) return;
    const core::Note* note = findNoteById(m_dragNoteId);
    if (!note) return;
    const int end = note->startTick + note->lengthTicks;
    const QString value = noteValueName(note->lengthTicks);
    const QString lengthText = value.isEmpty() ? T("%1 ticks").arg(note->lengthTicks)
                                               : QStringLiteral("%1 · %2").arg(value, T("%1 ticks").arg(note->lengthTicks));
    // Bars of four beats counted from 0, as the ruler numbers them; beats from 1.
    const int bar = note->startTick / (core::kTicksPerBeat * 4);
    const int beat = note->startTick % (core::kTicksPerBeat * 4) / core::kTicksPerBeat + 1;
    const int rest = note->startTick % core::kTicksPerBeat;
    const QString place = rest ? QStringLiteral("%1.%2.%3").arg(bar).arg(beat).arg(rest) : QStringLiteral("%1.%2").arg(bar).arg(beat);
    const QString ms = QStringLiteral("%1 ms").arg(QString::number(spanMs(note->startTick, end), 'f', 0));
    const QString detailText = moving ? QStringLiteral("%1 · %2 · %3").arg(noteName(note->noteNum), T("bar %1").arg(place), ms) : ms;

    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    const QFont bold = uiFont(12, true), plain = uiFont(12);
    const int w = std::max(QFontMetrics(bold).horizontalAdvance(lengthText), QFontMetrics(plain).horizontalAdvance(detailText)) + 24;
    // Above the edge being dragged (the end, or the start for the left edge), kept inside the grid.
    const int anchorX = m_dragMode == DragMode::ResizeLeft ? tickToX(note->startTick) : tickToX(end);
    const int top = noteToY(note->noteNum);
    QRectF box(anchorX + 8, top - 50, w, 44);
    if (box.right() > area.right() - 4) box.moveRight(anchorX - 8);
    if (box.left() < area.left() + 4) box.moveLeft(area.left() + 4);
    if (box.top() < area.top() + 4) box.moveTop(top + m_rowHeight + 6);
    p.setPen(QPen(m_palette.laneLine, 1.0));
    p.setBrush(m_palette.panel);
    p.drawRoundedRect(box, 6, 6);
    p.setPen(m_palette.text);
    p.setFont(bold);
    p.drawText(QPointF(box.left() + 12, box.top() + 18), lengthText);
    p.setFont(plain);
    p.drawText(QPointF(box.left() + 12, box.top() + 36), detailText);
    p.restore();
}

void PianoRollWidget::drawPointBalloon(QPainter& p, const QRect& area) {
    // While a Mode2 point is dragged: a balloon with its time and pitch, as in the pitch screen.
    // The point being dragged, else the one under the pointer.
    int noteId = -1, pointIdx = -1;
    if (m_dragMode == DragMode::PitchPoint && m_dragPointIdx >= 0) {
        noteId = m_dragNoteId;
        pointIdx = m_dragPointIdx;
    } else if (m_hoverPitchIdx >= 0) {
        noteId = m_hoverPitchNoteId;
        pointIdx = m_hoverPitchIdx;
    } else {
        return;
    }
    const core::Note* note = nullptr;
    for (const auto& n : m_notes) {
        if (n.id == noteId) note = &n;
    }
    if (!note || pointIdx >= static_cast<int>(note->pitchPoints.size())) return;

    double curMs = note->pbsTimeMs;
    for (int i = 0; i <= pointIdx; ++i) curMs += note->pitchPoints[static_cast<size_t>(i)].widthMs;
    const auto& pt = note->pitchPoints[static_cast<size_t>(pointIdx)];
    const int tick = static_cast<int>(std::round(tickAfterMs(note->startTick, curMs)));
    const QPointF anchor(tickToX(tick), pitchToYF(note->noteNum + pt.pitchOffsetSemis));
    if (!area.contains(anchor.toPoint())) return;

    // Time from the note start, as the pitch screen of the mockup reads it.
    const QString timeText = QStringLiteral("%1 ms").arg(QString::number(curMs, 'f', 0));
    const int cents = static_cast<int>(std::lround(pt.pitchOffsetSemis * 100.0));
    const QString curve = pt.curveType == core::PitchCurveType::Linear ? T("linear") : pt.curveType == core::PitchCurveType::R ? QStringLiteral("R") : QStringLiteral("S");
    const QString pitchText = T("%1 ct, %2 curve").arg(QStringLiteral("%1%2").arg(cents > 0 ? "+" : "").arg(cents)).arg(curve);

    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setFont(uiFont(12, true));
    const int w = std::max(QFontMetrics(p.font()).horizontalAdvance(timeText), QFontMetrics(uiFont(12)).horizontalAdvance(pitchText)) + 24;
    const QRectF box(anchor.x() + 14, anchor.y() - 52, w, 44);
    p.setPen(QPen(m_palette.laneLine, 1.0));
    p.setBrush(m_palette.panel);
    p.drawLine(QPointF(anchor.x(), anchor.y()), QPointF(box.left(), box.bottom() - 8));
    p.drawRoundedRect(box, 6, 6);
    p.setPen(m_palette.text);
    p.drawText(QPointF(box.left() + 12, box.top() + 18), timeText);
    p.setFont(uiFont(12));
    p.drawText(QPointF(box.left() + 12, box.top() + 36), pitchText);
    p.restore();
}

} // namespace utau::ui

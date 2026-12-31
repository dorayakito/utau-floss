// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// PianoRollWidget: painting of the parameter lanes.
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

void PianoRollWidget::drawEnvelopeLane(QPainter& p, const QRect& area) {
    const Ties ties = findTies();
    for (const auto& note : m_notes) {
        const int x1 = tickToX(note.startTick);
        const int x2 = tickToX(note.startTick + note.lengthTicks);
        if (x2 < area.left() || x1 > area.right()) continue;

        const double durSec = m_tempo.secondsBetween(note.startTick, note.lengthTicks);
        const core::Envelope envelope = ties.audible(note);
        QPainterPath envPath;
        bool first = true;
        for (int x = static_cast<int>(firstSample(x1, area.left(), 3.0)); x <= std::min(area.right(), x2); x += 3) {
            const double frac = static_cast<double>(x - x1) / std::max(1, x2 - x1);
            const double val = core::evaluateEnvelopeAtTime(envelope, frac * durSec, durSec);
            const int y = area.bottom() - 4 - static_cast<int>((val / 1.5) * (area.height() - 10));
            if (first) {
                envPath.moveTo(x, y);
                first = false;
            } else {
                envPath.lineTo(x, y);
            }
        }
        const bool selected = (m_selectedIds.count(note.id) > 0 || note.id == m_selectedNoteId);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(selected ? m_palette.waveSel : m_palette.laneValue, 2.0));
        p.drawPath(envPath);

        // Draggable envelope points (p1, p2, p5, p3, p4)
        if (x2 - x1 >= 24 && note.lyric != "R" && note.lyric != "r") {
            p.setPen(QPen(m_palette.laneValue, 1.0));
            for (int idx = 1; idx <= 5; ++idx) {
                if (ties.hidesPoint(note.id, idx)) continue;
                const QPointF hp = envelopeHandlePos(note, idx);
                const bool active = (m_dragMode == DragMode::EnvelopePoint && m_dragNoteId == note.id &&
                                     m_dragPointIdx == idx);
                p.setBrush(active ? m_palette.noteSel
                                  : (selected ? m_palette.laneValue : QColor(255, 255, 255)));
                p.drawRect(QRectF(hp.x() - 3, hp.y() - 3, 6, 6));
            }
        }
    }
}

void PianoRollWidget::drawPitchBendLane(QPainter& p, const QRect& area) {
    const int midY = area.top() + area.height() / 2;
    p.setRenderHint(QPainter::Antialiasing, true);

    std::vector<core::Note> sorted = m_notes;
    std::stable_sort(sorted.begin(), sorted.end(), [](const core::Note& a, const core::Note& b) {
        return a.startTick < b.startTick;
    });
    for (size_t idx = 0; idx < sorted.size(); ++idx) {
        const core::Note& note = sorted[idx];
        if (note.lyric == "R" || note.lyric == "r") continue;
        double minMs = 0.0, maxMs = 0.0;
        core::pitchSpanMs(sorted, idx, m_tempo, m_mode2, minMs, maxMs);
        auto bendAt = [&](double ms) { return core::effectiveBendCents(sorted, idx, ms, m_tempo, m_mode2); };
        // Nothing to show on a note without a bend, unless the previous one's carries into it.
        const bool carried = std::abs(bendAt(minMs)) > 0.05;
        if (note.pitchBend.empty() && !carried) continue;
        double from = minMs, to = maxMs;
        if (!carried) from = std::max(from, note.pbStartMs);
        if (!note.pitchBend.empty()) {
            to = std::min(to, std::max(note.pbStartMs + 5.0 * static_cast<double>(note.pitchBend.size() - 1),
                                       carried ? minMs + 200.0 : from));
        } else {
            to = std::min(to, minMs + 200.0); // the longest a carried bend lasts
        }
        auto xAt = [&](double ms) { return tickToXF(tickAfterMs(note.startTick, ms)); };
        if (to <= from || xAt(to) < area.left() || xAt(from) > area.right()) continue;

        auto pointAt = [&](double ms) {
            const double norm = std::clamp(bendAt(ms) / kPitchBendCentsPerHalfLane, -1.0, 1.0);
            return QPointF(xAt(ms), midY - norm * (area.height() * 0.44));
        };
        QPainterPath pbPath(pointAt(from));
        for (double ms = from + 5.0; ms < to; ms += 5.0) pbPath.lineTo(pointAt(ms));
        pbPath.lineTo(pointAt(to));

        QPainterPath fillPath = pbPath;
        fillPath.lineTo(xAt(to), midY);
        fillPath.lineTo(xAt(from), midY);
        fillPath.closeSubpath();
        p.fillPath(fillPath, laneFill(m_palette.pitch));
        p.setPen(QPen(m_palette.pitch, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(pbPath);
    }
}

void PianoRollWidget::drawVoiceLane(QPainter& p, const QRect& area) {
    const QFont font = uiFont(11);
    const QFont strong = uiFont(11, true);
    const QFontMetrics fm(font);
    const double lineH = fm.height();
    for (const auto& note : m_notes) {
        if (note.lyric == "R" || note.lyric == "r") continue;
        const double x1 = tickToX(note.startTick) + 2.0;
        const double x2 = std::max(x1 + 4.0, tickToX(note.startTick + note.lengthTicks) - 2.0);
        if (x2 < area.left() || x1 > area.right()) continue;
        const bool chosen = !note.voiceColor.empty() || note.toneNote >= 0;
        const bool selected = m_selectedIds.count(note.id) > 0;
        const QRectF box(x1, area.top() + 4.0, x2 - x1, area.height() - 8.0);
        p.setPen(selected ? QPen(look().accent, 1.4) : QPen(look().edge, 1.0));
        p.setBrush(chosen ? laneFill(m_palette.note) : QBrush(Qt::NoBrush));
        p.drawRoundedRect(box, 4, 4);
        // The voice color above, the tone below; what is automatic is dim.
        const QString color = note.voiceColor.empty() ? T("Default") : QString::fromStdString(note.voiceColor);
        QString tone = note.toneNote < 0 ? T("by pitch") : (m_toneLabel ? m_toneLabel(note) : QString());
        if (tone.isEmpty()) tone = noteName(note.toneNote);
        const double w = box.width() - 8.0;
        if (w < 12.0) continue;
        p.setFont(note.voiceColor.empty() ? font : strong);
        p.setPen(note.voiceColor.empty() ? look().dim : m_palette.laneText);
        double y = box.top() + 4.0 + fm.ascent();
        p.drawText(QPointF(box.left() + 4.0, y), QFontMetrics(p.font()).elidedText(color, Qt::ElideRight, static_cast<int>(w)));
        if (box.height() < lineH * 2 + 8) continue;
        y += lineH + 1.0;
        p.setFont(note.toneNote < 0 ? font : strong);
        p.setPen(note.toneNote < 0 ? look().dim : m_palette.laneText);
        p.drawText(QPointF(box.left() + 4.0, y), QFontMetrics(p.font()).elidedText(tone, Qt::ElideRight, static_cast<int>(w)));
    }
}

void PianoRollWidget::drawFlagLane(QPainter& p, const QRect& area) {
    const double zeroY = laneValueToY(std::max(0, m_flagMin), m_flagMin, m_flagMax);
    QPen dotted(look().edge, 1.0);
    dotted.setDashPattern({2, 3});
    p.setPen(dotted);
    // The dots move with the notes: five pixels from one to the next.
    p.drawLine(QPointF(area.left() - (area.left() + m_scrollX) % 5, zeroY), QPointF(area.right(), zeroY));
    p.setFont(uiFont(11));
    for (const auto& note : m_notes) {
        if (note.lyric == "R" || note.lyric == "r") continue;
        const double x1 = tickToX(note.startTick) + 4.0;
        const double x2 = std::max(x1 + 2.0, tickToX(note.startTick + note.lengthTicks) - 4.0);
        if (x2 < area.left() || x1 > area.right()) continue;
        const double value = core::getFlagValue(note.flags, m_flagKey, m_flagAbsent);
        if (const auto* curve = core::flagCurve(note, m_flagKey); curve && !curve->empty()) {
            // Drawn as a curve (Tainah's tension, nasality, growl): the line through the note.
            const double nx1 = tickToX(note.startTick), nx2 = tickToX(note.startTick + note.lengthTicks);
            const auto valueAt = [&](double ms) {
                const auto& pts = *curve;
                if (ms <= pts.front().offsetMs) return pts.front().value;
                if (ms >= pts.back().offsetMs) return pts.back().value;
                for (size_t i = 1; i < pts.size(); ++i) {
                    if (ms > pts[i].offsetMs) continue;
                    const double f = (ms - pts[i-1].offsetMs) / std::max(1e-6, pts[i].offsetMs - pts[i-1].offsetMs);
                    return pts[i-1].value + (pts[i].value - pts[i-1].value) * f;
                }
                return pts.back().value;
            };
            QPolygonF line, fill;
            const double begin = firstSample(nx1, area.left() - 2, 2.0);
            fill << QPointF(begin, zeroY);
            for (double x = begin; x <= std::min<double>(nx2, area.right() + 2) + 0.01; x += 2.0) {
                const double ms = spanMs(note.startTick, xToTickF(x));
                const QPointF pt(x, laneValueToY(valueAt(ms), m_flagMin, m_flagMax));
                line << pt;
                fill << pt;
            }
            if (line.size() < 2) continue;
            fill << QPointF(line.back().x(), zeroY);
            p.save();
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setPen(Qt::NoPen);
            p.setBrush(laneFill(m_palette.note));
            p.drawPolygon(fill);
            p.setPen(QPen(m_palette.laneValue, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.setBrush(Qt::NoBrush);
            p.drawPolyline(line);
            p.restore();
            continue;
        }
        const double y = laneValueToY(value, m_flagMin, m_flagMax);
        p.fillRect(QRectF(QPointF(x1, std::min(y, zeroY)), QPointF(x2, std::max(y, zeroY))), laneFill(m_palette.note));
        p.setPen(QPen(m_palette.laneValue, 2.2, Qt::SolidLine, Qt::FlatCap));
        p.drawLine(QPointF(x1, y), QPointF(x2, y));
        const int shown = static_cast<int>(std::lround(value));
        const QString text = shown < 0 ? QStringLiteral("−%1").arg(-shown) : QString::number(shown);
        const double w = p.fontMetrics().horizontalAdvance(text);
        if (w > x2 - x1 + 6) continue;
        p.setPen(m_palette.laneText);
        p.drawText(QPointF((x1 + x2 - w) / 2.0, y <= zeroY ? y - 5 : y + 14), text);
    }
}

void PianoRollWidget::drawCurveLane(QPainter& p, const QRect& area) {
    // One line along the whole song, as OpenUtau's dynamics: the default where nothing sings or was drawn.
    const bool vibrato = m_paramMode == ParamMode::Vibrato;
    const bool intensity = m_paramMode == ParamMode::Intensity;
    const double top = vibrato ? 100.0 : 200.0;
    const double normal = vibrato ? 0.0 : intensity ? core::Note{}.intensity : core::Note{}.modulation;
    std::vector<const core::Note*> sung;
    for (const auto& note : m_notes) {
        if (note.lyric != "R" && note.lyric != "r") sung.push_back(&note);
    }
    std::stable_sort(sung.begin(), sung.end(), [](const core::Note* a, const core::Note* b) { return a->startTick < b->startTick; });

    // What `note` holds at `tick`; false outside it, where it has nothing drawn.
    const auto holds = [&](const core::Note& note, double tick, double& value) {
        const bool inside = tick >= note.startTick && tick < note.startTick + note.lengthTicks;
        const double ms = spanMs(note.startTick, tick);
        const auto& points = vibrato ? note.vibratoCurve : intensity ? note.intensityCurve : note.modulationCurve;
        if (!inside && (points.empty() || ms < points.front().offsetMs || ms > points.back().offsetMs)) return false;
        if (points.empty()) {
            value = vibrato ? core::vibratoDepthAt(note, ms / 1000.0, noteDurMs(note) / 1000.0)
                            : intensity ? note.intensity : note.modulation;
            return true;
        }
        const auto next = std::upper_bound(points.begin(), points.end(), ms,
                                           [](double at, const core::ValuePoint& pt) { return at < pt.offsetMs; });
        if (next == points.begin()) value = points.front().value;
        else if (next == points.end()) value = points.back().value;
        else value = (next - 1)->value + (next->value - (next - 1)->value) * (ms - (next - 1)->offsetMs) / std::max(1e-6, next->offsetMs - (next - 1)->offsetMs);
        return true;
    };

    QPolygonF line;
    size_t after = 0; // the first note that has not ended
    for (double x = firstSample(tickToX(0), area.left() - 2.0, 2.0); x <= area.right() + 2.0; x += 2.0) {
        const double tick = xToTickF(x);
        while (after < sung.size() && sung[after]->startTick + sung[after]->lengthTicks <= tick) ++after;
        double value = normal;
        if (after >= sung.size() || !holds(*sung[after], tick, value)) {
            if (after > 0) holds(*sung[after - 1], tick, value);
        }
        line << QPointF(x, laneValueToY(value, 0.0, top));
    }
    if (line.size() < 2) return;

    const double normalY = laneValueToY(normal, 0.0, top);
    QPolygonF fill = line;
    fill << QPointF(line.back().x(), normalY) << QPointF(line.front().x(), normalY);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(Qt::NoPen);
    p.setBrush(laneFill(m_palette.note));
    p.drawPolygon(fill);
    QPen dash(look().dim, 1.0);
    dash.setDashPattern({5, 4});
    dash.setDashOffset(std::fmod(line.front().x() + m_scrollX, 9.0)); // the dashes move with the notes
    p.setPen(dash);
    p.drawLine(QPointF(line.front().x(), normalY), QPointF(line.back().x(), normalY));
    p.setPen(QPen(m_palette.laneValue, 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    p.drawPolyline(line);
}

void PianoRollWidget::drawAutomationLane(QPainter& p, const QRect& area) {
    if (m_paramMode != ParamMode::Velocity) {
        drawCurveLane(p, area);
        return;
    }
    // Velocity is a single value per note: a handle and the number at each note start.
    auto yOf = [&](double v) { return laneValueToY(v, 0.0, 200.0); };
    std::vector<const core::Note*> ordered;
    for (const auto& note : m_notes) {
        if (note.lyric == "R" || note.lyric == "r") continue;
        ordered.push_back(&note);
    }
    std::sort(ordered.begin(), ordered.end(), [](const core::Note* a, const core::Note* b) {
        return a->startTick < b->startTick;
    });
    auto valueAt = [](const core::Note& n, double) { return static_cast<double>(n.velocity); };
    if (!ordered.empty()) {
        p.setRenderHint(QPainter::Antialiasing, true);
        QPainterPath curve;
        QPainterPath fill;
        // Only the visible stretch: Qt cannot draw a path wider than 32767 px, and a whole song is.
        // The line that enters or leaves the lane is cut at its edge.
        const double left = area.left() - 8.0, right = area.right() + 8.0;
        bool started = false, finished = false, hasLast = false;
        double lastX = 0.0, lastY = 0.0, firstX = 0.0;
        auto addPoint = [&](double x, double y) {
            if (finished || (hasLast && x < lastX)) return;
            auto cutAt = [&](double edge) { return lastY + (y - lastY) * (edge - lastX) / (x - lastX); };
            if (x >= left) {
                if (!started) {
                    const bool cut = hasLast && lastX < left;
                    firstX = cut ? left : x;
                    curve.moveTo(firstX, cut ? cutAt(left) : y);
                    started = true;
                }
                if (x > right) {
                    if (hasLast && lastX < right) curve.lineTo(right, cutAt(right));
                    finished = true;
                    x = right;
                } else {
                    curve.lineTo(x, y);
                }
            }
            lastX = x;
            lastY = y;
            hasLast = true;
        };
        for (const core::Note* np : ordered) {
            if (finished) break;
            const core::Note& n = *np;
            const double x0 = tickToX(n.startTick);
            const double x1 = tickToX(n.startTick + n.lengthTicks);
            const double noteStartMs = timeMs(n.startTick);
            const double noteLenMs = timeMs(n.startTick + n.lengthTicks) - noteStartMs;
            const int samples = std::max(2, static_cast<int>((x1 - x0) / 3.0));
            auto sampleAt = [&](double x) {
                return static_cast<int>(std::clamp((x - x0) / std::max(1.0, x1 - x0), 0.0, 1.0) * samples);
            };
            const int lastSample = std::min(samples, sampleAt(right) + 1);
            for (int k = sampleAt(left); k <= lastSample; ++k) {
                const double f = static_cast<double>(k) / samples;
                addPoint(x0 + (x1 - x0) * f, yOf(valueAt(n, noteLenMs * f)));
            }
        }
        fill = curve;
        fill.lineTo(lastX, area.bottom());
        fill.lineTo(firstX, area.bottom());
        fill.closeSubpath();
        p.fillPath(fill, laneFill(m_palette.note));
        p.setPen(QPen(m_palette.laneValue, 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawPath(curve);

        double written = -1e9; // where the last number ends
        for (const core::Note* np : ordered) {
            const core::Note& n = *np;
            const bool selected = (m_selectedIds.count(n.id) > 0 || n.id == m_selectedNoteId);
            const double x1 = tickToX(n.startTick);
            if (x1 < area.left() - 50 || x1 > area.right() + 8) continue; // room for the number
            const double y = yOf(valueAt(n, 0.0));
            p.setPen(QPen(m_palette.laneValue, 1.4));
            p.setBrush(selected ? m_palette.laneValue : QColor(Qt::white));
            p.drawEllipse(QPointF(x1, y), 3.2, 3.2);
            p.setFont(uiFont(11));
            p.setPen(m_palette.laneText);
            const QString number = QString::number(static_cast<int>(std::lround(valueAt(n, 0.0))));
            if (x1 + 6 < written + 4) continue; // it would run into the one before
            p.drawText(QPointF(x1 + 6, y - 5), number);
            written = x1 + 6 + p.fontMetrics().horizontalAdvance(number);
        }
    }
}

} // namespace utau::ui

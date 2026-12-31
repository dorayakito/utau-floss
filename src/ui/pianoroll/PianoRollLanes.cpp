// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// PianoRollWidget: the stack of parameter lanes, the waveforms and the junction marks.
#include "ui/app/AppStyle.hpp"
#include "ui/pianoroll/JunctionMarks.hpp"
#include "ui/pianoroll/PianoRollWidget.hpp"
#include "ui/app/Translator.hpp"

#include <QPainter>
#include <QScrollBar>

#include <algorithm>
#include <cmath>

namespace utau::ui {

namespace {

constexpr int kMinGridHeight = 120;
constexpr double kWaveOffset = 19.0; ///< Middle of the wave, under the note
constexpr double kMarkOffset = 36.0; ///< Middle of a mark, over the higher of its two notes

} // namespace

QPen dashedPen(const QColor& color, double width, double dash, double gap) {
    QPen pen(color, width);
    pen.setDashPattern({dash / width, gap / width});
    pen.setCapStyle(Qt::FlatCap);
    return pen;
}

void PianoRollWidget::setLanes(std::vector<Lane> lanes) {
    if (m_dragMode != DragMode::None) return;
    m_lanes = std::move(lanes);
    m_laneIdx = m_hoverLane = -1;
    updateScrollBars();
    update();
}

bool PianoRollWidget::hasLane(ParamMode mode) const {
    return std::any_of(m_lanes.begin(), m_lanes.end(), [mode](const Lane& l) { return l.mode == mode; });
}

QRect PianoRollWidget::laneRect(int index) const {
    int total = 0;
    for (const Lane& l : m_lanes) total += l.height;
    if (index < 0 || index >= static_cast<int>(m_lanes.size())) {
        return QRect(kKeyWidth, viewportHeight(), viewportWidth() - kKeyWidth, 0);
    }
    // The lanes shrink together so that the notes keep half of the room. Lanes whose edge was dragged take
    // what was asked, down to the least a grid can be.
    const int room = viewportHeight() - headerHeight();
    const int grid = m_lanesByHand ? kMinGridHeight : std::max(kMinGridHeight, room / 2);
    const double scale = std::min(1.0, std::max(1, room - grid) / static_cast<double>(total));
    int above = 0;
    for (int i = 0; i < index; ++i) above += m_lanes[static_cast<size_t>(i)].height;
    const int bottom = viewportHeight();
    const int top = bottom - static_cast<int>(std::lround((total - above) * scale));
    const int end = bottom - static_cast<int>(std::lround((total - above - m_lanes[static_cast<size_t>(index)].height) * scale));
    return QRect(kKeyWidth, top, viewportWidth() - kKeyWidth, end - top);
}

int PianoRollWidget::gridBottom() const { return m_lanes.empty() ? viewportHeight() : laneRect(0).top(); }

int PianoRollWidget::laneAt(int y) const {
    for (int i = 0; i < static_cast<int>(m_lanes.size()); ++i) {
        const QRect r = laneRect(i);
        if (y >= r.top() && y <= r.bottom()) return i;
    }
    return -1;
}

void PianoRollWidget::useLane(int index) {
    m_laneIdx = index;
    if (index < 0 || index >= static_cast<int>(m_lanes.size())) return;
    const Lane& lane = m_lanes[static_cast<size_t>(index)];
    m_paramMode = lane.mode;
    if (lane.mode != ParamMode::Flag) return;
    m_flagKey = lane.flagKey;
    m_flagMin = lane.flagMin;
    m_flagMax = std::max(lane.flagMin + 1, lane.flagMax);
    m_flagAbsent = lane.flagAbsent;
}

double PianoRollWidget::laneValueToY(double value, double low, double high) const {
    const QRect r = paramLaneRect();
    return r.top() + 15.0 + (high - std::clamp(value, low, high)) / (high - low) * std::max(1.0, r.height() - 30.0);
}

double PianoRollWidget::laneYToValue(double y, double low, double high) const {
    const QRect r = paramLaneRect();
    return std::clamp(high - (y - r.top() - 15.0) / std::max(1.0, r.height() - 30.0) * (high - low), low, high);
}

int PianoRollWidget::laneGripAt(const QPoint& pos) const {
    if (pos.x() < kKeyWidth) return -1;
    for (int i = 0; i < static_cast<int>(m_lanes.size()); ++i) {
        const QRect r = laneRect(i);
        if (std::abs(pos.y() - r.top()) <= (m_fingerInput ? 10 : 3) && std::abs(pos.x() - r.center().x()) <= (m_fingerInput ? 40 : 24)) return i;
    }
    return -1;
}

bool PianoRollWidget::pressLaneHeader(const QPoint& pos, int lane) {
    if (pos.y() < laneRect(lane).bottom() - 22) return false;
    const QString tag = m_lanes[static_cast<size_t>(lane)].tag; // a copy: the answer replaces the lanes
    if (pos.x() < 30) emit laneFavoriteClicked(tag);
    else if (pos.x() >= 42 && pos.x() < 62) emit laneClosed(tag);
    else return false;
    return true;
}

void PianoRollWidget::drawLaneHeader(QPainter& p, int index) {
    const Lane& lane = m_lanes[static_cast<size_t>(index)];
    const QRect r = laneRect(index);
    p.fillRect(QRect(0, r.top(), kKeyWidth, r.height()), m_palette.panel);
    p.setPen(m_palette.laneText);
    p.setFont(uiFont(11, true));
    // A name that does not fit goes on two lines, broken at a space ("Phonemes" / "(VC)"); a long word is
    // written smaller before it is cut.
    const int room = kKeyWidth - 10;
    QString first = lane.label, second;
    if (p.fontMetrics().horizontalAdvance(first) > room) {
        for (qsizetype at = first.lastIndexOf(' '); at > 0; at = first.lastIndexOf(' ', at - 1)) {
            if (p.fontMetrics().horizontalAdvance(first.left(at)) <= room) {
                second = first.mid(at + 1);
                first = first.left(at);
                break;
            }
        }
    }
    if (r.height() < 64) { // no room for a second line: cut it as before
        first = lane.label;
        second.clear();
    }
    for (double size = 10.5; size >= 8.5 && p.fontMetrics().horizontalAdvance(first) > room; size -= 0.5) {
        p.setFont(uiFont(size, true));
    }
    p.drawText(QPointF(8, r.top() + 18), p.fontMetrics().elidedText(first, Qt::ElideRight, room));
    if (!second.isEmpty()) p.drawText(QPointF(8, r.top() + 31), p.fontMetrics().elidedText(second, Qt::ElideRight, room));
    const double rangeTop = second.isEmpty() ? 33.0 : 46.0;
    const QColor dim = look().dim;
    p.setFont(uiFont(11));
    p.setPen(dim);
    p.drawText(QPointF(8, r.top() + rangeTop), p.fontMetrics().elidedText(lane.range, Qt::ElideRight, room));

    const QPointF star(14, r.bottom() + 1 - 11.6);
    QPolygonF points;
    for (int i = 0; i < 10; ++i) {
        const double radius = i % 2 ? 2.7 : 6.4, angle = -M_PI / 2.0 + i * M_PI / 5.0;
        points << star + QPointF(radius * std::cos(angle), radius * std::sin(angle));
    }
    p.setPen(QPen(lane.favorite ? QColor(0xA8, 0x6C, 0x0A) : dim, 1.0));
    p.setBrush(lane.favorite ? QBrush(QColor(0xD9, 0x92, 0x1A)) : QBrush(Qt::NoBrush));
    p.drawPolygon(points);
    p.setPen(QPen(dim, 1.4));
    const QPointF cross(51.5, r.bottom() + 1 - 12.5);
    p.drawLine(cross + QPointF(-3.5, -3.5), cross + QPointF(3.5, 3.5));
    p.drawLine(cross + QPointF(3.5, -3.5), cross + QPointF(-3.5, 3.5));
}

void PianoRollWidget::drawLanes(QPainter& p) {
    const int inUse = m_laneIdx;
    QColor bar = m_palette.barLine;
    bar.setAlphaF(0.55f);
    for (int i = 0; i < static_cast<int>(m_lanes.size()); ++i) {
        useLane(i);
        const QRect area = columnsOf(paramLaneRect());
        p.save();
        p.fillRect(area, m_palette.laneBack);
        p.setClipRect(area);
        const int step = core::kTicksPerBeat;
        const int endTick = xToTick(area.right()) + step;
        for (int tick = std::max(0, xToTick(area.left()) / step * step); tick <= endTick; tick += step) {
            const int x = tickToX(tick);
            p.fillRect(x, area.top() + 1, 1, area.height(), tick % (step * 4) == 0 ? bar : m_palette.laneLine);
        }
        p.setRenderHint(QPainter::Antialiasing, true);
        switch (m_paramMode) {
        case ParamMode::Envelope: drawEnvelopeLane(p, area); break;
        case ParamMode::PitchBend: drawPitchBendLane(p, area); break;
        case ParamMode::Flag: drawFlagLane(p, area); break;
        case ParamMode::Crossfade: drawCrossfadeLane(p, area); break;
        case ParamMode::Phonemes:
        case ParamMode::PhonemesVc: drawPhonemeLane(p, area); break;
        case ParamMode::Voice: drawVoiceLane(p, area); break;
        default: drawAutomationLane(p, area); break;
        }
        if (m_paramMode == ParamMode::Phonemes || m_paramMode == ParamMode::PhonemesVc || m_paramMode == ParamMode::Crossfade) {
            drawJunctionBand(p, area);
        }
        p.restore();
        if (m_dirtyRect.left() >= kKeyWidth) continue;
        p.save();
        p.setRenderHint(QPainter::Antialiasing, true);
        drawLaneHeader(p, i);
        p.restore();
    }
    const QColor edge = look().edge;
    p.save();
    for (int i = 0; i < static_cast<int>(m_lanes.size()); ++i) {
        const QRect r = laneRect(i);
        p.setRenderHint(QPainter::Antialiasing, false);
        p.fillRect(0, r.top(), width(), 1, edge); // its handle: drawFixed
    }
    p.restore();
    m_laneIdx = -1;
    useLane(inUse);
    if (m_dragMode == DragMode::ParamEdit && !m_eraseStroke) drawStrokeValue(p);
}

void PianoRollWidget::drawStrokeValue(QPainter& p) {
    const QRect lane = paramLaneRect();
    double value = 0.0;
    if (m_paramMode == ParamMode::PitchBend) { // cents, on the scale the stroke is drawn with
        const int midY = lane.top() + lane.height() / 2;
        value = std::clamp((midY - m_strokePos.y()) / (lane.height() * 0.44), -4.0, 4.0) * kPitchBendCentsPerHalfLane;
    } else if (m_paramMode == ParamMode::Flag) {
        value = laneYToValue(m_strokePos.y(), m_flagMin, m_flagMax);
    } else {
        value = laneYToValue(m_strokePos.y(), 0.0, m_paramMode == ParamMode::Vibrato ? 100.0 : 200.0);
    }
    const QString text = QString::number(static_cast<int>(std::lround(value)));
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setFont(uiFont(11, true));
    const double w = p.fontMetrics().horizontalAdvance(text) + 12.0, h = p.fontMetrics().height() + 4.0;
    // Beside the pointer, on its other side at the right edge, and never out of the lane.
    double x = m_strokePos.x() + 14.0;
    if (x + w > lane.right()) x = m_strokePos.x() - 14.0 - w;
    const double y = std::clamp(m_strokePos.y() - h - 4.0, lane.top() + 2.0, std::max(lane.top() + 2.0, lane.bottom() - h - 2.0));
    const QRectF box(x, y, w, h);
    p.setPen(QPen(look().edge, 1.0));
    p.setBrush(look().field);
    p.drawRoundedRect(box, 4, 4);
    p.setPen(look().ink);
    p.drawText(box, Qt::AlignCenter, text);
    p.restore();
}

void PianoRollWidget::setWaveform(std::vector<float> peaks, double perSec, std::unordered_map<int, WaveReach> reach) {
    m_waveReach = std::move(reach);
    m_wave = std::move(peaks);
    m_wavePerSec = std::max(1.0, perSec);
    // Relative to the loud notes, not to one odd peak.
    std::vector<float> loud;
    for (float v : m_wave) if (v > 0.002f) loud.push_back(v);
    m_wavePeak = 0.0f;
    if (!loud.empty()) {
        const auto at = loud.begin() + static_cast<std::ptrdiff_t>((loud.size() - 1) * 98 / 100);
        std::nth_element(loud.begin(), at, loud.end());
        m_wavePeak = *at;
    }
    update();
}

void PianoRollWidget::drawWaves(QPainter& p, const QRect& area) {
    if (!m_showWaves) return;
    p.save();
    p.setClipRect(area);
    p.setRenderHint(QPainter::Antialiasing, true);
    const double secPerPx = spanMs(xToTickF(0.0), xToTickF(1.0)) / 1000.0;
    const double step = 1.0;
    for (const auto& note : m_notes) {
        if (note.lyric == "R" || note.lyric == "r") continue;
        const double x1 = tickToXF(note.startTick), x2 = tickToXF(note.startTick + note.lengthTicks);
        // Narrow notes too: each wave ends where the next note's sound begins, so a note left out is a hole.
        const double bottom = noteToY(note.noteNum) + m_rowHeight;
        const auto found = m_waveReach.find(note.id);
        const WaveReach reach = found != m_waveReach.end() ? found->second : WaveReach{};
        const double wave1 = std::max(tickToXF(0.0), x1 - reach.beforeSec / secPerPx), wave2 = x2 + reach.afterSec / secPerPx;
        if (std::max(x2, wave2) < area.left() || std::min(x1, wave1) > area.right() || bottom > area.bottom() || bottom + 34 < area.top()) continue;
        const bool selected = m_selectedIds.count(note.id) > 0 || note.id == m_selectedNoteId;
        const NoteAlias* alias = noteAlias(note.id);
        if (alias && alias->missing) {
            p.setPen(dashedPen(markColors(m_palette.dark).missing, 1.2, 4, 3));
            p.setBrush(Qt::NoBrush);
            p.drawRect(QRectF(x1 + 0.5, bottom + 5, x2 - x1 - 1, 28));
            p.setFont(uiFont(11));
            const QString text = T("no sample");
            const double w = p.fontMetrics().horizontalAdvance(text);
            if (w + 4 < x2 - x1) p.drawText(QPointF((x1 + x2 - w) / 2.0, bottom + 23), text);
            continue;
        }
        if (m_wavePeak <= 0.0f) continue;
        const double middle = bottom + kWaveOffset;
        const double from = firstSample(wave1, area.left() - 2.0, step), to = std::min(wave2, area.right() + 2.0);
        const double startSec = timeMs(note.startTick) / 1000.0;
        QPolygonF upper, lower;
        for (double x = from; x <= to; x += step) {
            const double sec = startSec + (x - x1) * secPerPx;
            const auto first = static_cast<size_t>(std::max(0.0, sec * m_wavePerSec));
            const auto last = std::min(m_wave.size(), std::max(first + 1, static_cast<size_t>((sec + step * secPerPx) * m_wavePerSec)));
            float peak = 0.0f;
            for (size_t i = first; i < last; ++i) peak = std::max(peak, m_wave[i]);
            const double h = std::max(0.5, 14.0 * std::min(1.0f, peak / m_wavePeak));
            upper << QPointF(x, middle - h);
            lower << QPointF(x, middle + h);
        }
        std::reverse(lower.begin(), lower.end());
        QColor color = selected ? m_palette.waveSel : m_palette.wave;
        color.setAlphaF(0.55f);
        p.setPen(Qt::NoPen);
        p.setBrush(color);
        p.drawPolygon(upper + lower);
    }
    p.restore();
}

void PianoRollWidget::setJunctions(std::vector<Junction> junctions) {
    m_junctions = std::move(junctions);
    update();
}

void PianoRollWidget::selectJunction(int noteId, bool selectNotes) {
    m_selectedJunction = noteId;
    if (selectNotes && findNoteById(noteId)) {
        m_selectedNoteId = noteId;
        m_selectedIds = {noteId};
        for (const auto& j : m_junctions) {
            if (j.noteId == noteId && findNoteById(j.prevNoteId)) m_selectedIds.insert(j.prevNoteId);
        }
        revealNote(noteId);
        emit noteSelected(noteId);
    }
    update();
}

const core::Note* PianoRollWidget::noteById(int id) const {
    // Looked up through an index of positions, checked against the note found there: the index is
    // rebuilt when notes were added, moved or removed since it was made.
    const auto at = [this, id](size_t i) -> const core::Note* {
        return i < m_notes.size() && m_notes[i].id == id ? &m_notes[i] : nullptr;
    };
    // A negative id means "no note" (the first junction has no note before it): asking for it must
    // not rebuild the index, which the junction marks would otherwise do once per frame and mark.
    if (id < 0) return nullptr;
    if (const auto it = m_noteIndex.find(id); it != m_noteIndex.end()) {
        if (const core::Note* n = at(it->second)) return n;
    }
    m_noteIndex.clear();
    for (size_t i = 0; i < m_notes.size(); ++i) m_noteIndex.emplace(m_notes[i].id, i);
    const auto it = m_noteIndex.find(id);
    return it == m_noteIndex.end() ? nullptr : at(it->second);
}

bool PianoRollWidget::junctionAnchor(int noteId, QPoint& anchor) const {
    const auto it = std::find_if(m_junctions.begin(), m_junctions.end(), [&](const Junction& j) { return j.noteId == noteId; });
    return it != m_junctions.end() && junctionAnchor(*it, anchor);
}

bool PianoRollWidget::junctionAnchor(const Junction& junction, QPoint& anchor) const {
    const core::Note* next = noteById(junction.noteId);
    if (!next) return false;
    const core::Note* prev = noteById(junction.prevNoteId);
    const int top = std::min(noteToY(next->noteNum), prev ? noteToY(prev->noteNum) : noteToY(next->noteNum));
    anchor = QPoint(tickToX(next->startTick), top - static_cast<int>(kMarkOffset));
    return anchor.x() >= kKeyWidth && anchor.x() <= viewportWidth() && noteToY(next->noteNum) < gridBottom() &&
           noteToY(next->noteNum) + m_rowHeight > headerHeight();
}

void PianoRollWidget::drawJunctionBand(QPainter& p, const QRect& area) {
    const core::Note* note = noteById(m_selectedJunction);
    if (!note) return;
    QColor band = markColors(m_palette.dark).review;
    band.setAlphaF(0.10f);
    p.fillRect(QRectF(tickToX(note->startTick) - 15, area.top(), 30, area.height()), band);
}

std::vector<PianoRollWidget::JunctionCluster> PianoRollWidget::junctionClusters(const QRect& area) const {
    struct Entry {
        int noteId;
        audio::JunctionKind kind;
        int startTick;
        double x, y;
    };
    std::vector<Entry> entries;
    for (const Junction& j : m_junctions) {
        if (j.kind == audio::JunctionKind::Good) continue;
        const core::Note* note = noteById(j.noteId);
        if (!note) continue;
        QPoint anchor;
        junctionAnchor(j, anchor);
        const double y = std::max<double>(anchor.y(), area.top() + 18.0);
        entries.push_back({j.noteId, j.kind, note->startTick, tickToX(note->startTick) + 0.5, y});
    }
    std::stable_sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
        return a.startTick < b.startTick;
    });

    std::vector<JunctionCluster> clusters;
    for (const Entry& e : entries) {
        const bool canMerge = !clusters.empty() &&
                              e.x - clusters.back().maxX < kClusterGapPx &&
                              e.noteId != m_selectedJunction &&
                              !(clusters.back().noteIds.size() == 1 && clusters.back().noteIds.front() == m_selectedJunction);
        if (canMerge) {
            JunctionCluster& c = clusters.back();
            c.noteIds.push_back(e.noteId);
            c.maxX = std::max(c.maxX, e.x);
            c.maxTick = std::max(c.maxTick, e.startTick);
            c.y = std::min(c.y, e.y);
            if (e.kind == audio::JunctionKind::Missing) c.worstKind = audio::JunctionKind::Missing;
        } else {
            JunctionCluster c;
            c.noteIds.push_back(e.noteId);
            c.worstKind = e.kind;
            c.minX = c.maxX = e.x;
            c.y = e.y;
            c.minTick = c.maxTick = e.startTick;
            clusters.push_back(std::move(c));
        }
    }
    for (JunctionCluster& c : clusters) {
        c.centerX = (c.minX + c.maxX) * 0.5;
        if (c.noteIds.size() > 1) c.y = std::max<double>(area.top() + 18.0, c.y);
    }
    return clusters;
}

void PianoRollWidget::drawJunctionMarks(QPainter& p, const QRect& area) {
    p.save();
    p.setClipRect(area);
    p.setRenderHint(QPainter::Antialiasing, true);

    const MarkColors colors = markColors(m_palette.dark);

    // Good junctions: green dot directly on the note only at Near zoom (or when selected).
    for (const Junction& j : m_junctions) {
        if (j.kind != audio::JunctionKind::Good) continue;
        const core::Note* note = noteById(j.noteId);
        if (!note) continue;
        const double x = tickToX(note->startTick) + 0.5;
        if (x < area.left() - 12 || x > area.right() + 12) continue;
        const bool selected = j.noteId == m_selectedJunction;
        const bool near = noteWidthPx(*note) >= kLodNearPx;
        if (!selected && !near) continue;
        const double bottom = noteToY(note->noteNum) + m_rowHeight;
        if (!selected) {
            p.setPen(QPen(colors.good, 1.7));
            p.setBrush(m_palette.dark ? m_palette.rowWhite : QColor(Qt::white));
            p.drawEllipse(QPointF(x, bottom + (m_showWaves ? kWaveOffset : 0.0)), 3.4, 3.4);
            continue;
        }
        QPoint anchor;
        junctionAnchor(j, anchor);
        const double end = bottom + (m_showWaves && near ? 39.0 : 0.0);
        const double y = std::max<double>(anchor.y(), area.top() + 10.0);
        p.setPen(QPen(colors.good, 1.6));
        p.drawLine(QPointF(x, y - 12), QPointF(x, end));
    }

    // Problem junctions: single marks or clustered count pills when marks are close together.
    const auto clusters = junctionClusters(area);
    for (const JunctionCluster& c : clusters) {
        if (c.maxX < area.left() - 28 || c.minX > area.right() + 28) continue;
        const QColor color = markColor(c.worstKind, m_palette.dark);
        if (c.noteIds.size() > 1) {
            const QString countText = QString::number(c.noteIds.size());
            p.setFont(uiFont(12, true));
            const double pillW = std::max(22.0, p.fontMetrics().horizontalAdvance(countText) + 10.0);
            const QRectF pill(c.centerX - pillW * 0.5, c.y - 9.0, pillW, 18.0);
            p.setPen(QPen(color, 2.0));
            p.drawLine(QPointF(c.minX, c.y + 13.0), QPointF(c.maxX, c.y + 13.0));
            p.setPen(Qt::NoPen);
            p.setBrush(color);
            p.drawRoundedRect(pill, 9.0, 9.0);
            p.setPen(colors.sign);
            p.drawText(pill, Qt::AlignCenter, countText);
            continue;
        }
        const int noteId = c.noteIds.front();
        const core::Note* note = noteById(noteId);
        if (!note) continue;
        const double x = c.centerX;
        const double bottom = noteToY(note->noteNum) + m_rowHeight;
        const bool selected = noteId == m_selectedJunction;
        const bool missing = c.worstKind == audio::JunctionKind::Missing;
        const bool hasWave = m_showWaves && noteWidthPx(*note) >= kLodNearPx;
        const double end = bottom + (missing ? 5.0 : (hasWave ? 39.0 : 0.0));
        const double y = std::max<double>(c.y, area.top() + 10.0);
        if (selected) {
            p.setPen(QPen(color, 1.6));
            p.drawLine(QPointF(x, y - 12), QPointF(x, end));
            continue; // the balloon takes the place of the icon
        }
        p.setPen(dashedPen(color, missing ? 1.4 : 1.6, 3, 3));
        p.drawLine(QPointF(x, y + 8), QPointF(x, end));
        drawJunctionIcon(p, QPointF(x, y), c.worstKind, m_palette.dark);
    }
    p.restore();
}

int PianoRollWidget::hitTestJunctionCluster(const QPoint& pos, JunctionCluster* outCluster) const {
    if (pos.x() < kKeyWidth || pos.y() < headerHeight() || pos.y() >= gridBottom()) return -1;
    const QRect area(kKeyWidth, headerHeight(), viewportWidth() - kKeyWidth, gridBottom() - headerHeight());
    const auto clusters = junctionClusters(area);
    for (int i = 0; i < static_cast<int>(clusters.size()); ++i) {
        const JunctionCluster& c = clusters[static_cast<size_t>(i)];
        if (c.noteIds.size() <= 1) continue;
        const double left = std::min(c.minX, c.centerX - 13.0) - 4.0;
        const double right = std::max(c.maxX, c.centerX + 13.0) + 4.0;
        const QRectF box(left, c.y - 11.0, right - left, 27.0);
        if (box.contains(pos)) {
            if (outCluster) *outCluster = c;
            return i;
        }
    }
    return -1;
}

int PianoRollWidget::hitTestJunction(const QPoint& pos) const {
    if (pos.x() < kKeyWidth || pos.y() < headerHeight() || pos.y() >= gridBottom()) return -1;
    const QRect area(kKeyWidth, headerHeight(), viewportWidth() - kKeyWidth, gridBottom() - headerHeight());
    const auto clusters = junctionClusters(area);
    for (const JunctionCluster& c : clusters) {
        if (c.noteIds.size() > 1) continue;
        const double y = std::max<double>(c.y, headerHeight() + 10.0);
        if (std::hypot(pos.x() - c.centerX, pos.y() - y) <= 10.0) return c.noteIds.front();
    }
    for (const Junction& j : m_junctions) {
        if (j.kind != audio::JunctionKind::Good) continue;
        const core::Note* note = noteById(j.noteId);
        if (!note || std::abs(tickToX(note->startTick) - pos.x()) > 10) continue;
        if (j.noteId != m_selectedJunction && noteWidthPx(*note) < kLodNearPx) continue;
        const double y = noteToY(note->noteNum) + m_rowHeight + (m_showWaves ? kWaveOffset : 0.0);
        if (std::hypot(pos.x() - tickToX(note->startTick), pos.y() - y) <= 7.0) return j.noteId;
    }
    return -1;
}

void PianoRollWidget::zoomIntoCluster(const JunctionCluster& cluster) {
    if (cluster.noteIds.empty()) return;
    int minGap = 0;
    int prevTick = -1;
    for (int id : cluster.noteIds) {
        const core::Note* n = noteById(id);
        if (!n) continue;
        if (prevTick >= 0 && n->startTick > prevTick) {
            const int gap = n->startTick - prevTick;
            minGap = (minGap == 0) ? gap : std::min(minGap, gap);
        }
        prevTick = n->startTick;
    }
    double targetPpb = m_pixelsPerBeat * 2.0;
    if (minGap > 0) {
        targetPpb = std::max(targetPpb, (kClusterGapPx + 8.0) * core::kTicksPerBeat / static_cast<double>(minGap));
    }
    setHorizontalZoom(std::clamp(targetPpb, m_pixelsPerBeat * 1.5, 480.0));
    const double pxPerTick = m_pixelsPerBeat / static_cast<double>(core::kTicksPerBeat);
    const int viewW = std::max(1, viewportWidth() - kKeyWidth);
    const double centerTick = (cluster.minTick + cluster.maxTick) * 0.5;
    m_hScroll->setValue(static_cast<int>(std::lround(centerTick * pxPerTick - viewW * 0.5)));
}

void PianoRollWidget::zoomToJunctionNear(int noteId) {
    const core::Note* note = noteById(noteId);
    if (!note) return;
    const int refLen = std::max(60, note->lengthTicks);
    const double targetPpb = std::max(200.0, 68.0 * core::kTicksPerBeat / static_cast<double>(refLen));
    setHorizontalZoom(std::clamp(targetPpb, 200.0, 480.0));
    const double pxPerTick = m_pixelsPerBeat / static_cast<double>(core::kTicksPerBeat);
    const int viewW = std::max(1, viewportWidth() - kKeyWidth);
    m_hScroll->setValue(static_cast<int>(std::lround(note->startTick * pxPerTick - viewW * 0.5)));
    const int viewH = std::max(1, gridBottom() - headerHeight());
    m_vScroll->setValue(static_cast<int>(std::lround((kMaxNote - note->noteNum) * m_rowHeight + m_rowHeight * 0.5 - viewH * 0.5)));
}

void PianoRollWidget::drawHoverBalloon(QPainter& p, const QRect& area) {
    if (m_dragMode != DragMode::None || m_inlineEditNoteId >= 0 || m_hoverNoteId < 0) return;
    if (m_selectedJunction == m_hoverNoteId) return;
    const core::Note* note = noteById(m_hoverNoteId);
    if (!note || note->lyric == "R" || note->lyric == "r") return;
    const double noteW = noteWidthPx(*note);
    if (noteW >= kLodNearPx) return;

    const NoteAlias* alias = noteAlias(note->id);
    const QString title = (alias && !alias->label.isEmpty()) ? alias->label : QString::fromStdString(note->lyric);
    const bool missing = alias && alias->missing;

    // Crossfade length into this note, if any.
    QString crossfadeText;
    for (const Crossfade& xf : m_crossfades) {
        if (xf.nextNoteId == note->id) {
            const long ms = std::lround(spanMs(xf.startTick, xf.endTick));
            if (ms > 0) crossfadeText = T("crossfade %1 ms").arg(ms);
            break;
        }
    }

    // Junction status for this note, if junctions are currently shown.
    bool hasJunction = false;
    audio::JunctionKind jKind = audio::JunctionKind::Good;
    for (const Junction& j : m_junctions) {
        if (j.noteId == note->id) {
            hasJunction = true;
            jKind = j.kind;
            break;
        }
    }

    const QFont titleFont = uiFont(12.5, true);
    const QFont xfFont = uiFont(11.0, false);
    const double titleW = QFontMetricsF(titleFont).horizontalAdvance(title);
    const double xfW = crossfadeText.isEmpty() ? 0.0 : QFontMetricsF(xfFont).horizontalAdvance(crossfadeText) + 12.0;
    const double balloonW = std::clamp(std::max(176.0, titleW + xfW + 24.0), 176.0, 244.0);
    const bool showWaveArea = m_showWaves && (missing || (m_wavePeak > 0.0f && !m_wave.empty()));
    const double balloonH = 30.0 + (showWaveArea ? 32.0 : 0.0) + (hasJunction ? 20.0 : 6.0);

    const double noteX1 = tickToXF(note->startTick);
    const double noteCenterX = noteX1 + noteW * 0.5;
    const double noteTop = noteToY(note->noteNum);
    const double noteBottom = noteTop + m_rowHeight;
    if (noteCenterX < area.left() || noteCenterX > area.right() || noteBottom < area.top() || noteTop > area.bottom()) return;

    const bool below = noteBottom + 14.0 + balloonH <= area.bottom() - 4.0 || noteTop - 14.0 - balloonH < area.top() + 4.0;
    const double bx = std::clamp(noteCenterX - 24.0, area.left() + 6.0, std::max<double>(area.left() + 6.0, area.right() - balloonW - 6.0));
    const double by = below ? std::min<double>(noteBottom + 14.0, area.bottom() - balloonH - 4.0)
                            : std::max<double>(area.top() + 4.0, noteTop - 14.0 - balloonH);
    const QRectF box(bx, by, balloonW, balloonH);

    p.save();
    p.setClipRect(area);
    p.setRenderHint(QPainter::Antialiasing, true);

    // Leader line connecting the note to the balloon.
    const double anchorY = below ? noteBottom : noteTop;
    const double targetX = std::clamp(noteCenterX + 18.0, box.left() + 12.0, box.right() - 12.0);
    const double targetY = below ? box.top() : box.bottom();
    p.setPen(QPen(look().edge, 1.0));
    p.drawLine(QPointF(noteCenterX, anchorY), QPointF(targetX, targetY));

    // Balloon body.
    p.setBrush(look().field);
    p.drawRoundedRect(box, 5.0, 5.0);

    // Title (alias) and crossfade duration.
    const double padX = 12.0;
    const double titleY = box.top() + 20.0;
    p.setFont(titleFont);
    p.setPen(missing ? markColors(m_palette.dark).missing : look().ink);
    p.drawText(QPointF(box.left() + padX, titleY),
               p.fontMetrics().elidedText(title, Qt::ElideRight, static_cast<int>(balloonW - 2 * padX - xfW)));
    if (!crossfadeText.isEmpty()) {
        p.setFont(xfFont);
        p.setPen(look().dim);
        const double cw = p.fontMetrics().horizontalAdvance(crossfadeText);
        p.drawText(QPointF(box.right() - padX - cw, titleY), crossfadeText);
    }

    // Mini waveform of the hovered note.
    double curY = box.top() + 28.0;
    if (showWaveArea) {
        const double waveLeft = box.left() + padX;
        const double waveW = balloonW - 2.0 * padX;
        const double waveMid = curY + 14.0;
        if (missing) {
            p.setPen(dashedPen(markColors(m_palette.dark).missing, 1.1, 4, 3));
            p.setBrush(Qt::NoBrush);
            p.drawRect(QRectF(waveLeft, curY + 2.0, waveW, 24.0));
            p.setFont(uiFont(10.5));
            p.drawText(QRectF(waveLeft, curY + 2.0, waveW, 24.0), Qt::AlignCenter, T("no sample"));
        } else {
            const auto found = m_waveReach.find(note->id);
            const WaveReach reach = found != m_waveReach.end() ? found->second : WaveReach{};
            const double startSec = std::max(0.0, timeMs(note->startTick) / 1000.0 - reach.beforeSec);
            const double endSec = std::max(startSec + 0.01, timeMs(note->startTick + note->lengthTicks) / 1000.0 + reach.afterSec);
            const double durSec = endSec - startSec;
            QPolygonF upper, lower;
            const int steps = std::max(8, static_cast<int>(waveW));
            for (int i = 0; i <= steps; ++i) {
                const double t0 = startSec + durSec * static_cast<double>(i) / steps;
                const double t1 = startSec + durSec * static_cast<double>(i + 1) / steps;
                const auto first = static_cast<size_t>(std::max(0.0, t0 * m_wavePerSec));
                const auto last = std::min(m_wave.size(), std::max(first + 1, static_cast<size_t>(t1 * m_wavePerSec)));
                float peak = 0.0f;
                for (size_t k = first; k < last; ++k) peak = std::max(peak, m_wave[k]);
                const double h = std::max(0.6, 12.0 * std::min(1.0f, peak / m_wavePeak));
                const double px = waveLeft + waveW * static_cast<double>(i) / steps;
                upper << QPointF(px, waveMid - h);
                lower << QPointF(px, waveMid + h);
            }
            std::reverse(lower.begin(), lower.end());
            QColor waveColor = m_palette.waveSel;
            waveColor.setAlphaF(0.6f);
            p.setPen(Qt::NoPen);
            p.setBrush(waveColor);
            p.drawPolygon(upper + lower);
        }
        curY += 32.0;
    }

    // Junction status line.
    if (hasJunction) {
        const QString status = jKind == audio::JunctionKind::Good ? T("good junction")
                             : jKind == audio::JunctionKind::Timbre ? T("timbre jump")
                             : jKind == audio::JunctionKind::Volume ? T("volume jump")
                             : jKind == audio::JunctionKind::Pitch ? T("pitch jump")
                             : T("no sample");
        p.setFont(uiFont(11.5, true));
        p.setPen(markColor(jKind, m_palette.dark));
        p.drawText(QPointF(box.left() + padX, curY + 13.0), status);
    }

    p.restore();
}

void PianoRollWidget::showNotesFromTop() {
    int highest = kMinNote - 1;
    for (const auto& n : m_notes) highest = std::max(highest, n.noteNum);
    // A layer sung above this one is shown too, unless it is so high that this one would leave the view.
    const int limit = highest < kMinNote ? kMaxNote : highest + 7;
    for (const auto& g : m_ghostTracks) {
        for (const auto& n : g.notes) highest = std::max(highest, std::min(n.noteNum, limit));
    }
    stopCamera(); // stopping playback may have left it on the way to a place of the song before
    if (highest >= kMinNote) m_vScroll->setValue((kMaxNote - highest - 4) * m_rowHeight);
}

} // namespace utau::ui

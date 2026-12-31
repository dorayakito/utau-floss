// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// PianoRollWidget: what a drag does, from the mouse moving to its release.
#include "core/model/CurveStroke.hpp"
#include "core/model/Vibrato.hpp"
#include "ui/pianoroll/PianoRollWidget.hpp"
#include "ui/app/Translator.hpp"
#include <QApplication>

#include <QMouseEvent>

#include <algorithm>
#include <utility>
#include <cmath>
#include <QScrollBar>

namespace utau::ui {

void PianoRollWidget::strokePitch(double tick0, double v0, double tick1, double v1,
                                  core::PitchStroke::Value kind) {
    const auto byStart = [](const core::Note& a, const core::Note& b) { return a.startTick < b.startTick; };
    if (!std::is_sorted(m_notes.begin(), m_notes.end(), byStart)) {
        std::stable_sort(m_notes.begin(), m_notes.end(), byStart);
    }
    m_pitchStroke.draw(m_notes, timeMs(tick0), v0, timeMs(tick1), v1, m_tempo, m_mode2, kind);
}

void PianoRollWidget::mouseMoveEvent(QMouseEvent* event) {
    const QPoint pos = event->pos();

    // A pencil that was pressed starts drawing once it is dragged, from where it was pressed.
    if (m_dragMode == DragMode::Pending) {
        if (!(event->buttons() & Qt::LeftButton) || (pos - m_dragStartPos).manhattanLength() < 4) return;
        const QPoint start = m_dragStartPos;
        m_dragMode = DragMode::None;
        if (m_tool == EditTool::DrawPitch) {
            QMouseEvent press(QEvent::MouseButtonPress, QPointF(start), mapToGlobal(QPointF(start)), Qt::LeftButton, Qt::LeftButton,
                              event->modifiers());
            beginDrawPitch(&press);
        } else {
            beginDrawNote(start);
        }
        if (m_dragMode == DragMode::None) return; // no room for a note there
    }

    if (m_dragMode == DragMode::Pan) {
        if (!(event->buttons() & Qt::MiddleButton)) { // released outside the widget
            m_dragMode = DragMode::None;
            updateHoverCursor(pos);
            return;
        }
        const QPoint delta = pos - m_panLast;
        m_panLast = pos;
        m_hScroll->setValue(m_hScroll->value() - delta.x());
        m_vScroll->setValue(m_vScroll->value() - delta.y());
        return;
    }
    const Qt::MouseButton held = m_dragMode == DragMode::ParamEdit && m_eraseStroke ? Qt::RightButton : Qt::LeftButton;
    if (m_dragMode != DragMode::None && !(event->buttons() & held)) {
        endStaleDrag();
        return;
    }
    if (m_dragMode == DragMode::Brush) {
        brushAt(pos);
        return;
    }

    if (m_dragMode == DragMode::None) {
        updateHoverCursor(pos);
        return;
    }

    if (m_dragMode == DragMode::LoopMark) {
        if (!m_loopDragged && std::abs(pos.x() - m_dragStartPos.x()) < QApplication::startDragDistance()) return;
        m_loopDragged = true;
        const int tick = std::max(0, snapTick(xToTick(pos.x())));
        setLoopRegion(std::min(m_loopAnchor, tick), std::max(m_loopAnchor, tick), true);
        return;
    }
    if (m_dragMode == DragMode::BackingGain) {
        const QRect fader = backingFader(m_backingDragIndex);
        moveBackingFader(m_backingDragIndex, core::kMinBackingGainDb + static_cast<double>(pos.x() - fader.left()) / fader.width() * (core::kMaxBackingGainDb - core::kMinBackingGainDb));
        return;
    }
    if (m_dragMode == DragMode::Backing) {
        // Shift: a tenth of the distance, for the last milliseconds.
        const double scale = (event->modifiers() & Qt::ShiftModifier) ? 0.1 : 1.0;
        // The pixels moved, as real time at the place they are (the tempo may change along the score).
        if (m_backingDragIndex < 0 || m_backingDragIndex >= static_cast<int>(m_backings.size())) return;
        double& offset = m_backings[static_cast<size_t>(m_backingDragIndex)].offsetMs;
        offset += spanMs(xToTickF(m_backingDragX), xToTickF(pos.x())) * scale;
        m_backingDragX = pos.x();
        emit backingOffsetChanged(m_backingDragIndex, offset);
        update();
        return;
    }

    if (m_dragMode == DragMode::Crossfade) {
        if (m_dragCrossfadeIdx >= 0 && m_dragCrossfadeIdx < static_cast<int>(m_crossfades.size())) {
            // Both ends move the same way from the middle, where the note starts.
            if (const core::Note* next = noteById(m_crossfades[static_cast<size_t>(m_dragCrossfadeIdx)].nextNoteId)) {
                setCrossfadeLength(m_dragCrossfadeIdx, 2.0 * std::abs(pos.x() - tickToXF(next->startTick)) / m_dragCrossfadeScale);
                m_dragModified = true;
            }
        }
        update();
        return;
    }

    if (m_dragMode == DragMode::LaneResize) {
        // The lanes below stay where they are.
        if (m_laneIdx >= 0) {
            m_lanes[static_cast<size_t>(m_laneIdx)].height = std::clamp(m_dragLaneBottom - pos.y(), kMinLaneHeight, kMaxLaneHeight);
            updateScrollBars();
            update();
        }
        return;
    }

    if (m_dragMode == DragMode::Phoneme) {
        dragPhoneme(pos);
        return;
    }

    if (m_dragMode == DragMode::EnvelopePoint) {
        if (auto* n = findNoteById(m_dragNoteId)) {
            setEnvelopePointFromPos(*n, m_dragPointIdx, pos);
            linkEnvelopeNeighbors(*n, m_dragPointIdx);
            m_dragModified = true;
        }
        update();
        return;
    }

    if (m_dragMode == DragMode::RubberBand) {
        dragRubberBand(pos);
        return;
    }

    if (m_dragMode == DragMode::ParamEdit) {
        dragParamLane(pos);
        return;
    }

    if (m_dragMode == DragMode::DrawPitch) {
        dragFreePitch(pos);
        return;
    }

    dragNote(pos, event->modifiers());
}

void PianoRollWidget::endStaleDrag() {
    // The button was released outside the widget: finish the drag without a release event.
    m_pitchStroke.finish(m_notes, m_tempo, m_mode2);
    const bool wasModified = m_dragModified;
    m_dragMode = DragMode::None;
    m_dragNoteId = -1;
    m_dragPointIdx = -1;
    m_dragCrossfadeIdx = -1;
    m_lastPitchTick = -1.0;
    m_dragModified = false;
    setCursor(toolCursor());
    if (wasModified) emit notesChanged();
    update();
}

void PianoRollWidget::updateHoverCursor(const QPoint& pos) {
    const int lane = laneAt(pos.y());
    bool needsRepaint = false;
    if (lane != m_hoverLane) {
        m_hoverLane = lane;
        needsRepaint = true;
    }
    auto setHoverNote = [&](int id) {
        if (m_hoverNoteId != id) {
            m_hoverNoteId = id;
            needsRepaint = true;
        }
    };
    if (pos.y() < kRulerHeight && pos.x() >= kKeyWidth) { // a click here moves the playhead
        setHoverNote(-1);
        setCursor(Qt::PointingHandCursor);
        if (needsRepaint) update();
        return;
    }
    if (inBackingBand(pos)) {
        setHoverNote(-1);
        setCursor(Qt::SizeHorCursor);
        if (needsRepaint) update();
        return;
    }
    if (backingBandAt(pos) >= 0) {
        setHoverNote(-1);
        setCursor(Qt::PointingHandCursor);
        if (needsRepaint) update();
        return;
    }
    if (laneGripAt(pos) >= 0) {
        setHoverNote(-1);
        setCursor(Qt::SizeVerCursor);
        if (needsRepaint) update();
        return;
    }
    if (lane >= 0) useLane(lane);
    if (lane >= 0 && pos.x() < kKeyWidth) {
        setHoverNote(-1);
        setCursor(pos.y() > laneRect(lane).bottom() - 22 ? Qt::PointingHandCursor : Qt::ArrowCursor);
        if (needsRepaint) update();
        return;
    }
    if (lane < 0 && (hitTestJunctionCluster(pos) >= 0 || hitTestJunction(pos) >= 0)) {
        setHoverNote(-1);
        setCursor(Qt::PointingHandCursor);
        if (needsRepaint) update();
        return;
    }
    int ptId = -1, ptIdx = -1;
    NoteEdge edge = NoteEdge::None;
    const int hitId = (lane < 0 && pos.x() >= kKeyWidth && pos.y() >= headerHeight()) ? hitTestNote(pos, &edge) : -1;
    setHoverNote(hitId);
    // The Mode2 point under the pointer gets the balloon, as the point being dragged does.
    int hoverNote = -1, hoverIdx = -1;
    if (lane < 0 && hitTestPitchPoint(pos, hoverNote, hoverIdx) && hoverIdx >= 0) {
    } else {
        hoverNote = -1;
        hoverIdx = -1;
    }
    if (hoverNote != m_hoverPitchNoteId || hoverIdx != m_hoverPitchIdx) {
        m_hoverPitchNoteId = hoverNote;
        m_hoverPitchIdx = hoverIdx;
        needsRepaint = true;
    }
    int envId = -1, envIdx = -1;
    if (hitTestCrossfadeHandle(pos) >= 0 || hitTestPhonemeHandle(pos) >= 0) {
        setCursor(Qt::SizeHorCursor);
    } else if (lane >= 0 && m_paramMode == ParamMode::Envelope &&
               hitTestEnvelopePoint(pos, envId, envIdx)) {
        setCursor(Qt::SizeAllCursor);
    } else if (lane >= 0 || pos.x() < kKeyWidth || pos.y() < headerHeight()) {
        setCursor(Qt::ArrowCursor);
    } else if (m_tool != EditTool::Select && m_tool != EditTool::DrawNote) {
        setCursor(toolCursor()); // these act the same over a note and beside it
    } else if (hitTestPitchPoint(pos, ptId, ptIdx)) {
        setCursor(Qt::PointingHandCursor);
    } else if (hitId >= 0 && edge != NoteEdge::None) {
        setCursor(Qt::SizeHorCursor);
    } else if (hitId >= 0) {
        setCursor(Qt::OpenHandCursor);
    } else {
        setCursor(toolCursor());
    }
    if (needsRepaint) update();
}

void PianoRollWidget::leaveEvent(QEvent* event) {
    if (m_hoverNoteId != -1 || m_hoverLane != -1 || m_hoverPitchIdx != -1) {
        m_hoverNoteId = -1;
        m_hoverLane = -1;
        m_hoverPitchNoteId = -1;
        m_hoverPitchIdx = -1;
        update();
    }
    QOpenGLWidget::leaveEvent(event);
}

void PianoRollWidget::dragRubberBand(const QPoint& pos) {
    m_dragCurPos = pos;
    const QRect box = QRect(m_dragStartPos, m_dragCurPos).normalized();
    m_selectedIds.clear();
    m_selectedNoteId = -1;
    for (const auto& n : m_notes) {
        if (noteRect(n).intersects(box)) {
            m_selectedIds.insert(n.id);
            if (m_selectedNoteId < 0) m_selectedNoteId = n.id;
        }
    }
    update();
}

void PianoRollWidget::dragParamLane(const QPoint& pos) {
    m_strokePos = pos;
    if (m_lineStroke) { // a straight line from where it was pressed: drawn again from the notes as they were
        m_notes = m_strokeNotes;
        m_pitchStroke = {};
        m_lastParamTick = -1;
        strokeLane(m_strokeAnchor);
    }
    strokeLane(pos);
}

void PianoRollWidget::strokeLane(const QPoint& pos) {
    const QRect area = paramLaneRect();
    const int clickTick = xToTick(pos.x());
    if (m_paramMode == ParamMode::PitchBend) {
        const int midY = area.top() + area.height() / 2;
        // 300 cents per half lane (the drawing uses the same scale): a pixel is about 8 cents, so the
        // bend moves smoothly. The full +-1200 stays reachable by dragging past the lane.
        const double norm = std::clamp(static_cast<double>(midY - pos.y()) / (area.height() * 0.44), -4.0, 4.0);
        const double cents = m_eraseStroke ? 0.0 : norm * kPitchBendCentsPerHalfLane;
        if (m_lastParamTick < 0) {
            m_lastParamTick = clickTick;
            m_lastParamVal = cents;
        }
        strokePitch(m_lastParamTick, m_lastParamVal, clickTick, cents, core::PitchStroke::Value::BendCents);
        m_lastParamTick = clickTick;
        m_lastParamVal = cents;
        m_dragModified = true;
        update();
        return;
    }
    // A stroke from the last sample to the pointer: every note it passes over gets its part of that line.
    const bool curveFlag = m_paramMode == ParamMode::Flag && (m_flagKey == "T" || m_flagKey == "N" || m_flagKey == "G");
    const bool vibrato = m_paramMode == ParamMode::Vibrato;
    const bool flag = m_paramMode == ParamMode::Flag;
    const double low = flag ? m_flagMin : 0.0;
    const double high = flag ? m_flagMax : vibrato ? 100.0 : 200.0;
    const double val = laneYToValue(pos.y(), low, high);
    if (m_lastParamTick < 0) {
        m_lastParamTick = clickTick;
        m_lastParamVal = val;
    }
    const int from = std::exchange(m_lastParamTick, clickTick);
    const double fromVal = std::exchange(m_lastParamVal, val);
    const int first = std::min(from, clickTick), last = std::max(from, clickTick);
    const auto valueAt = [&](int tick) {
        return from == clickTick ? val : fromVal + (val - fromVal) * (tick - from) / static_cast<double>(clickTick - from);
    };

    if (flag && !curveFlag) { // one value per note
        const int newVal = m_eraseStroke ? m_flagAbsent : static_cast<int>(std::round(val));
        for (auto& n : m_notes) {
            if (last < n.startTick || first > n.startTick + n.lengthTicks) continue;
            // On a note of a selection: the value goes to every selected note.
            if (m_selectedIds.size() > 1 && m_selectedIds.count(n.id)) {
                for (auto& other : m_notes) {
                    if (m_selectedIds.count(other.id)) other.flags = core::setFlagValue(other.flags, m_flagKey, newVal, m_flagAbsent);
                }
            }
            n.flags = core::setFlagValue(n.flags, m_flagKey, newVal, m_flagAbsent);
            m_dragModified = true;
        }
        update();
        return;
    }

    std::vector<core::Note*> sung;
    for (auto& n : m_notes) {
        if (n.lyric != "R" && n.lyric != "r") sung.push_back(&n);
    }
    std::stable_sort(sung.begin(), sung.end(), [](const core::Note* a, const core::Note* b) { return a->startTick < b->startTick; });
    for (size_t i = 0; i < sung.size(); ++i) {
        core::Note& note = *sung[i];
        // What is drawn in a rest belongs to the note after it; after the last note, to that note.
        // A note sounds a little before and after itself: the same line is written there, so that two
        // neighbours agree on what was drawn where they meet.
        const bool shared = m_paramMode == ParamMode::Intensity || m_paramMode == ParamMode::Modulation || curveFlag;
        const int margin = shared ? core::kTicksPerBeat / 2 : 0;
        const int begin = i == 0 ? first : std::max(first, std::min(sung[i - 1]->startTick + sung[i - 1]->lengthTicks, note.startTick - margin));
        const int end = i + 1 == sung.size() ? last
            : std::min(last, shared ? note.startTick + note.lengthTicks + margin
                                    : std::min(note.startTick + note.lengthTicks, sung[i + 1]->startTick));
        if (begin > end || (begin == end && first != last)) continue;
        if (m_paramMode == ParamMode::Velocity) {
            const int v = m_eraseStroke ? 100 : static_cast<int>(std::round(valueAt(clickTick >= from ? end : begin)));
            note.velocity = v;
            // On a note of a selection: every selected note takes the value.
            if (m_selectedIds.size() > 1 && m_selectedIds.count(note.id)) {
                for (auto& other : m_notes) {
                    if (m_selectedIds.count(other.id)) other.velocity = v;
                }
            }
        } else {
            std::vector<core::ValuePoint>* curve = curveFlag ? core::flagCurve(note, m_flagKey)
                : vibrato ? &note.vibratoCurve
                : m_paramMode == ParamMode::Intensity ? &note.intensityCurve : &note.modulationCurve;
            const double rest = curveFlag ? core::getFlagValue(note.flags, m_flagKey, m_flagAbsent)
                : m_paramMode == ParamMode::Intensity ? note.intensity : note.modulation;
            const double fromMs = spanMs(note.startTick, begin), toMs = spanMs(note.startTick, end);
            if (m_eraseStroke) {
                core::Note plain = note;
                plain.vibratoCurve.clear();
                const double durMs = noteDurMs(note);
                const auto natural = [&](double ms) {
                    return vibrato ? core::vibratoDepthAt(plain, ms / 1000.0, durMs / 1000.0) : rest;
                };
                if (core::eraseCurve(*curve, natural, fromMs, toMs)) m_dragModified = true;
                continue;
            }
            // A new vibrato curve starts as what the note already does, so only the drawn stretch changes.
            if (vibrato && curve->empty()) {
                const double durMs = noteDurMs(note);
                for (double ms = 0.0; ms < durMs; ms += 20.0) {
                    curve->push_back({ms, core::vibratoDepthAt(note, ms / 1000.0, durMs / 1000.0)});
                }
                curve->push_back({durMs, core::vibratoDepthAt(note, durMs / 1000.0, durMs / 1000.0)});
            }
            core::strokeCurve(*curve, rest, fromMs, valueAt(begin), toMs, valueAt(end));
        }
        m_dragModified = true;
    }
    update();
}

void PianoRollWidget::dragFreePitch(const QPoint& pos) {
    // Free pitch draw: the line follows the pointer whichever note owns each instant, so a stroke
    // crosses notes (and the glides between them) without a break.
    const double tick = xToTickF(pos.x());
    const double midi = yToPitch(pos.y());
    if (m_lastPitchTick < 0.0) {
        m_lastPitchTick = tick;
        m_lastPitchMidi = midi;
    }
    strokePitch(m_lastPitchTick, m_lastPitchMidi, tick, midi, core::PitchStroke::Value::MidiPitch);
    m_lastPitchTick = tick;
    m_lastPitchMidi = midi;
    m_dragModified = true;
    update();
}

void PianoRollWidget::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) emit auditionReleased();
    if (m_dragMode == DragMode::Pan) {
        if (event->button() == Qt::MiddleButton) {
            m_dragMode = DragMode::None;
            updateHoverCursor(event->pos());
        }
        return;
    }
    if (event->button() == Qt::MiddleButton) return;
    if (m_dragMode == DragMode::Brush) {
        finishBrush(event->pos());
        return;
    }
    if (m_dragMode == DragMode::Pending) { // a pencil clicked without a drag
        m_dragMode = DragMode::None;
        movePlayheadToPress();
        return;
    }
    if (m_dragMode == DragMode::LoopMark) {
        m_dragMode = DragMode::None;
        if (m_loopDragged) {
            if (m_loopTo > m_loopFrom) emit loopMarked(m_loopFrom, m_loopTo);
        } else if (m_loopTapMoves) {
            movePlayheadToPress();
        }
        return;
    }
    if (m_dragMode == DragMode::BackingGain) {
        m_dragMode = DragMode::None;
        m_backingDragIndex = -1;
        return;
    }
    if (m_dragMode == DragMode::Backing) {
        m_dragMode = DragMode::None;
        const int index = std::exchange(m_backingDragIndex, -1);
        if (index >= 0) emit backingOffsetCommitted(index);
        return;
    }
    if (m_dragMode == DragMode::RubberBand) {
        if ((m_dragCurPos - m_dragStartPos).manhattanLength() <= 4) {
            movePlayheadToPress();
        } else {
            emit noteSelected(m_selectedNoteId);
        }
    }
    if (const int id = std::exchange(m_shiftEdgeId, -1);
        id >= 0 && (m_dragMode == DragMode::ResizeLeft || m_dragMode == DragMode::ResizeRight)) {
        const core::Note* n = findNoteById(id);
        if (n && n->startTick == m_dragOrigStartTick && n->lengthTicks == m_dragOrigLengthTicks) {
            m_selectedIds = m_shiftEdgeSelection;
            m_selectedNoteId = m_shiftEdgeSelected;
            selectRangeTo(id);
            emit noteSelected(id);
        }
    }
    if (m_dragMode != DragMode::None) {
        m_pitchStroke.finish(m_notes, m_tempo, m_mode2);
        const bool wasModified = m_dragModified;
        if (m_dragMode == DragMode::LaneResize) emit laneResized();
        m_dragMode = DragMode::None;
        m_strokeNotes.clear();
        m_dragNoteId = -1;
        m_dragPointIdx = -1;
        m_dragCrossfadeIdx = -1;
        m_lastPitchTick = -1.0;
        m_dragModified = false;
        if (wasModified) {
            syncAutoMode2Connections();
        }
        updateScrollBars();
        setCursor(toolCursor());
        if (wasModified) {
            emit notesChanged();
        }
        update();
    }
}

} // namespace utau::ui

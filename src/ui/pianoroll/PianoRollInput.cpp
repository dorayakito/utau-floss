// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// PianoRollWidget: mouse, wheel and keyboard input.
#include "core/model/Vibrato.hpp"
#include "ui/pianoroll/PianoRollWidget.hpp"
#include "ui/app/Translator.hpp"
#include <QApplication>
#include <QScrollBar>

#include <QKeyEvent>
#include <QHelpEvent>
#include <QMouseEvent>
#include <QNativeGestureEvent>
#include <QToolTip>
#include <QTouchEvent>
#include <QWheelEvent>

#include <algorithm>
#include <utility>
#include <cmath>


namespace utau::ui {

void PianoRollWidget::mousePressEvent(QMouseEvent* event) {
    const QPoint pos = event->pos();
    // Middle button: drag the view around, as two fingers do on a touchpad.
    if (event->button() == Qt::MiddleButton && m_dragMode == DragMode::None) {
        m_dragMode = DragMode::Pan;
        m_panLast = pos;
        setCursor(Qt::ClosedHandCursor);
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton) m_pressTick = snapTick(xToTick(pos.x()));
    const int gridBottom = this->gridBottom();
    const bool leftButton = event->button() == Qt::LeftButton;
    if (leftButton) {
        if (const int grip = laneGripAt(pos); grip >= 0) {
            useLane(grip);
            m_dragMode = DragMode::LaneResize;
            m_dragLaneBottom = laneRect(grip).bottom() + 1;
            return;
        }
    }
    const int lane = laneAt(pos.y());
    if (lane >= 0) {
        useLane(lane);
        if (pos.x() < kKeyWidth) {
            if (leftButton) pressLaneHeader(pos, lane);
            return;
        }
    } else if (leftButton) {
        JunctionCluster cluster;
        if (hitTestJunctionCluster(pos, &cluster) >= 0) {
            m_hoverNoteId = -1;
            zoomIntoCluster(cluster);
            return;
        }
        if (const int junction = hitTestJunction(pos); junction >= 0) {
            m_hoverNoteId = -1;
            emit junctionClicked(junction);
            return;
        }
    }

    if (const int band = backingBandAt(pos); band >= 0) {
        if (event->button() == Qt::RightButton) {
            emit backingMenuRequested(band, mapToGlobal(pos));
            return;
        }
        if (leftButton && pos.x() >= kKeyWidth) {
            m_dragMode = DragMode::Backing;
            m_backingDragIndex = band;
            m_backingDragX = pos.x();
            return;
        }
        if (leftButton) { // the volume
            m_dragMode = DragMode::BackingGain;
            m_backingDragIndex = band;
            mouseMoveEvent(event);
            return;
        }
    }
    if (leftButton && pos.x() >= kKeyWidth && pos.y() < kRulerHeight) {
        const bool shift = event->modifiers() & Qt::ShiftModifier;
        if (shift || m_fingerInput) {
            m_dragMode = DragMode::LoopMark;
            m_loopAnchor = snapTick(xToTick(pos.x()));
            m_dragStartPos = pos;
            m_loopDragged = false;
            m_loopTapMoves = !shift;
            return;
        }
        pressRuler(pos);
        return;
    }
    if (leftButton && pos.x() < kKeyWidth && pos.y() >= headerHeight() && pos.y() < gridBottom) {
        emit keyAuditionRequested(yToNote(pos.y()));
        return;
    }
    // Crossfade handles live in the Crossfade lane of the footer.
    if (const int xfIdx = hitTestCrossfadeHandle(pos); xfIdx >= 0) {
        if (leftButton) {
            m_dragMode = DragMode::Crossfade;
            m_dragCrossfadeIdx = xfIdx;
            m_dragCrossfadeScale = crossfadeSpan(m_crossfades[static_cast<size_t>(xfIdx)]).pxPerMs;
            update();
            return;
        }
        if (event->button() == Qt::RightButton) {
            emit crossfadeMenuRequested(m_crossfades[static_cast<size_t>(xfIdx)].nextNoteId, mapToGlobal(pos));
            return;
        }
    }
    if (const int idx = hitTestPhonemeHandle(pos); idx >= 0) {
        if (event->button() == Qt::RightButton) {
            showPhonemeMenu(idx, pos);
            return;
        }
        if (leftButton) {
            m_dragPhoneme = m_phonemeHandles[static_cast<size_t>(idx)];
            m_dragMode = DragMode::Phoneme;
            m_dragStartPos = pos;
            if (!m_selectedIds.count(m_dragPhoneme.noteId)) {
                m_selectedNoteId = m_dragPhoneme.noteId;
                m_selectedIds = {m_dragPhoneme.noteId};
                emit noteSelected(m_selectedNoteId);
            }
            update();
            return;
        }
    }
    if (leftButton && pos.x() >= kKeyWidth && pos.y() >= gridBottom && pos.y() < viewportHeight()) {
        pressParamLane(event);
        return;
    }

    if (pos.x() < kKeyWidth || pos.y() < headerHeight() || pos.y() >= gridBottom) {
        return;
    }

    if (event->button() == Qt::RightButton) {
        showGridContextMenu(pos);
        return;
    }
    if (!leftButton) return;

    if (m_tool == EditTool::Erase || m_tool == EditTool::Vibrato) {
        beginBrush(pos);
        return;
    }
    // The knife cuts the note it is clicked on; elsewhere a click moves the playhead.
    if (m_tool == EditTool::Slice) {
        if (!sliceNoteAt(pos)) movePlayheadToPress();
        return;
    }
    // The pencils draw only when dragged: a click without a drag moves the playhead (see mouseReleaseEvent).
    // On a note the note pencil moves or resizes it, as the arrow does.
    if (m_tool == EditTool::DrawPitch || (m_tool == EditTool::DrawNote && hitTestNote(pos) < 0)) {
        m_dragMode = DragMode::Pending;
        m_dragStartPos = pos;
        return;
    }
    pressNoteOrPitchPoint(event);
}

void PianoRollWidget::pressRuler(const QPoint&) {
    movePlayheadToPress();
}

void PianoRollWidget::movePlayheadToPress() {
    m_playheadTick = m_pressTick;
    emit playheadMoved(m_playheadTick);
    update();
}

bool PianoRollWidget::sliceNoteAt(const QPoint& pos) {
    const int id = hitTestNote(pos);
    core::Note* n = id >= 0 ? findNoteById(id) : nullptr;
    if (!n || n->lengthTicks < 2) return false;
    const int end = n->startTick + n->lengthTicks;
    int cut = snapTick(xToTick(pos.x()));
    if (cut <= n->startTick || cut >= end) {
        // The grid falls on an edge. When it has a line inside the note, the click was near the edge: no cut
        // (else a sliver of a few ticks). When it has none (a short note), where it was clicked, each part
        // keeping a quarter of the note at least.
        const int snap = std::max(1, m_snapTicks);
        const int firstLine = (n->startTick / snap + 1) * snap;
        if (snap > 1 && firstLine < end) return true;
        const int least = std::max(1, n->lengthTicks / 4);
        cut = std::clamp(xToTick(pos.x()), n->startTick + least, end - least);
    }
    if (cut <= n->startTick || cut >= end) return true; // nothing to cut, but the click was on the note
    core::Note second = *n;
    second.id = nextNoteId();
    second.startTick = cut;
    second.lengthTicks = end - cut;
    second.lyric = "+"; // goes on with the same vowel
    second.pitchBend.clear();
    n->lengthTicks = cut - n->startTick;
    m_selectedNoteId = second.id;
    m_selectedIds = {second.id};
    m_notes.push_back(std::move(second));
    syncAutoMode2Connections();
    updateScrollBars();
    emit noteSelected(m_selectedNoteId);
    emit notesChanged();
    update();
    return true;
}

void PianoRollWidget::pressParamLane(QMouseEvent* event) {
    const QPoint pos = event->pos();
    if (m_paramMode == ParamMode::Crossfade || m_paramMode == ParamMode::Phonemes || m_paramMode == ParamMode::PhonemesVc) return; // only its handles are editable (see mousePressEvent)
    if (m_paramMode == ParamMode::Voice) {
        // A menu of the voice colors and tones, for this note or the selection it is in.
        const int tick = xToTick(pos.x());
        for (const auto& n : m_notes) {
            if (n.lyric == "R" || n.lyric == "r" || tick < n.startTick || tick >= n.startTick + n.lengthTicks) continue;
            if (!m_selectedIds.count(n.id)) {
                m_selectedIds = {n.id};
                m_selectedNoteId = n.id;
                emit noteSelected(n.id);
                update();
            }
            emit voiceMenuRequested(n.id, mapToGlobal(pos));
            return;
        }
        return;
    }
    if (m_paramMode != ParamMode::Envelope) {
        m_dragMode = DragMode::ParamEdit;
        m_lastParamTick = -1;
        mouseMoveEvent(event);
        return;
    }
    int envNoteId = -1, envIdx = -1;
    if (hitTestEnvelopePoint(pos, envNoteId, envIdx)) {
        m_dragMode = DragMode::EnvelopePoint;
        m_dragNoteId = envNoteId;
        m_dragPointIdx = envIdx;
        m_selectedNoteId = envNoteId;
        m_selectedIds = {envNoteId};
        emit noteSelected(envNoteId);
        update();
    }
}

void PianoRollWidget::showGridContextMenu(const QPoint& pos) {
    int ptNoteId = -1, ptIdx = -1;
    // A finger covers the point: what is near it counts, once nothing is right under it.
    const bool onPoint = hitTestPitchPoint(pos, ptNoteId, ptIdx) || (m_fingerInput && hitTestPitchPoint(pos, ptNoteId, ptIdx, 14));
    if (onPoint && ptIdx >= 0) {
        if (auto* n = findNoteById(ptNoteId)) showPitchPointMenu(*n, ptIdx, pos);
        return;
    }

    const int clickTick = xToTick(pos.x());
    core::Note* targetNote = nullptr;
    for (auto& note : m_notes) {
        if (clickTick >= note.startTick && clickTick <= note.startTick + note.lengthTicks) {
            targetNote = &note;
            if (note.id == m_selectedNoteId) break;
        }
    }
    if (!targetNote) return;
    // Right-clicking a selected note acts on the whole selection; any other note becomes the selection.
    if (m_selectedIds.count(targetNote->id) == 0) {
        m_selectedIds = {targetNote->id};
        m_selectedNoteId = targetNote->id;
        emit noteSelected(targetNote->id);
        update();
    }
    // The clicked note comes first: the items about one note act on it.
    QList<int> ids{targetNote->id};
    for (int id : m_selectedIds) {
        if (id != targetNote->id) ids << id;
    }
    emit noteMenuRequested(ids, mapToGlobal(pos), pos);
}

void PianoRollWidget::beginDrawPitch(QMouseEvent* event) {
    const QPoint pos = event->pos();
    const int clickTick = xToTick(pos.x());
    int targetId = -1;
    // Find note at this horizontal tick (regardless of Y so pitch can be drawn above/below the note)
    for (const auto& note : m_notes) {
        if (clickTick >= note.startTick && clickTick <= note.startTick + note.lengthTicks) {
            targetId = note.id;
            if (note.id == m_selectedNoteId) break;
        }
    }
    if (targetId < 0 && m_selectedNoteId >= 0) {
        targetId = m_selectedNoteId;
    }
    if (targetId >= 0) {
        m_selectedNoteId = targetId;
        m_selectedIds = {targetId};
    }
    // Free draw: the stroke is not tied to one note, it can cross notes and start in a rest.
    m_dragMode = DragMode::DrawPitch;
    m_dragNoteId = targetId;
    m_lastPitchTick = -1.0;
    m_dragModified = false;
    if (targetId >= 0) emit noteSelected(targetId);
    mouseMoveEvent(event);
}

void PianoRollWidget::pressNoteOrPitchPoint(QMouseEvent* event) {
    const QPoint pos = event->pos();

    // Mode2 pitch point hit takes priority over notes.
    int ptNoteId = -1, ptIdx = -1;
    if (hitTestPitchPoint(pos, ptNoteId, ptIdx)) {
        m_dragMode = DragMode::PitchPoint;
        m_dragNoteId = ptNoteId;
        m_dragPointIdx = ptIdx;
        m_selectedNoteId = ptNoteId;
        m_selectedIds = {ptNoteId};
        emit noteSelected(ptNoteId);
        update();
        return;
    }

    NoteEdge edge = NoteEdge::None;
    const int hitId = hitTestNote(pos, &edge);
    if (hitId >= 0) {
        m_shiftEdgeId = -1;
        if (event->modifiers() & Qt::ShiftModifier) {
            if (edge == NoteEdge::None) {
                selectRangeTo(hitId);
            } else {
                // On an edge Shift starts a detached resize; without a drag it was a click (see mouseReleaseEvent).
                m_shiftEdgeId = hitId;
                m_shiftEdgeSelection = m_selectedIds;
                m_shiftEdgeSelected = m_selectedNoteId;
                m_selectedIds.insert(hitId);
            }
        } else if (event->modifiers() & Qt::ControlModifier) {
            if (m_selectedIds.erase(hitId)) {
                m_selectedNoteId = m_selectedIds.empty() ? -1 : *m_selectedIds.begin();
                m_selectAnchorId = m_selectedNoteId;
                emit noteSelected(m_selectedNoteId);
                update();
                return;
            }
            m_selectedIds.insert(hitId);
            m_selectAnchorId = hitId;
        } else {
            if (m_selectedIds.count(hitId) == 0) m_selectedIds = {hitId};
            m_selectAnchorId = hitId;
        }
        m_selectedNoteId = hitId;
        emit noteSelected(hitId);

        if (const auto* n = findNoteById(hitId)) {
            m_dragNoteId = hitId;
            m_dragMode = edge == NoteEdge::Right  ? DragMode::ResizeRight
                         : edge == NoteEdge::Left ? DragMode::ResizeLeft
                                                  : DragMode::Move;
            m_dragStartPos = pos;
            m_dragOrigNotes = m_notes;
            m_dragOrigStartTick = n->startTick;
            m_dragOrigLengthTicks = n->lengthTicks;
            m_dragOrigNoteNum = n->noteNum;
            m_lastAuditionedPitch = n->noteNum;
            m_dragModified = false;
            emit noteAuditionRequested(*n);
        }
    } else {
        if (!(event->modifiers() & Qt::ShiftModifier)) {
            m_selectedIds.clear();
            m_selectedNoteId = -1;
            emit noteSelected(-1);
        }
        if (m_selectedJunction >= 0) emit junctionClicked(-1);
        m_dragMode = DragMode::RubberBand;
        m_dragStartPos = pos;
        m_dragCurPos = pos;
    }
    update();
}

core::Note* PianoRollWidget::pitchBendOwnerAt(int tick) {
    core::Note* inside = nullptr;
    core::Note* next = nullptr;
    core::Note* prev = nullptr;
    for (auto& n : m_notes) {
        if (n.lyric == "R" || n.lyric == "r") continue;
        const int end = n.startTick + n.lengthTicks;
        if (tick >= n.startTick && tick < end) {
            if (!inside || n.startTick > inside->startTick) inside = &n;
        } else if (n.startTick > tick) {
            if (!next || n.startTick < next->startTick) next = &n;
        } else if (!prev || end > prev->startTick + prev->lengthTicks) {
            prev = &n;
        }
    }
    return inside ? inside : (next ? next : prev);
}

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
    if (m_dragMode != DragMode::None && !(event->buttons() & Qt::LeftButton)) {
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
    const QRect area = paramLaneRect();
    const int clickTick = xToTick(pos.x());
    if (m_paramMode == ParamMode::PitchBend) {
        const int midY = area.top() + area.height() / 2;
        // 300 cents per half lane (the drawing uses the same scale): a pixel is about 8 cents, so the
        // bend moves smoothly. The full +-1200 stays reachable by dragging past the lane.
        const double norm = std::clamp(static_cast<double>(midY - pos.y()) / (area.height() * 0.44), -4.0, 4.0);
        const double cents = norm * kPitchBendCentsPerHalfLane;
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
    if (m_paramMode == ParamMode::Flag && (m_flagKey == "T" || m_flagKey == "N" || m_flagKey == "G")) {
        // Tainah's tension, nasality and growl are drawn as curves, as the intensity is: the stroke
        // is written tick by tick into the note that owns each tick.
        const double val = std::clamp(laneYToValue(pos.y(), m_flagMin, m_flagMax), double(m_flagMin), double(m_flagMax));
        if (m_lastParamTick < 0) {
            m_lastParamTick = clickTick;
            m_lastParamVal = val;
        }
        const int from = m_lastParamTick;
        const int span = std::abs(clickTick - from);
        const int step = clickTick >= from ? 1 : -1;
        const int stride = std::max(1, span / 48);
        for (int k = 0; k <= span; k += stride) {
            const int cur = from + step * k;
            const double t = span > 0 ? static_cast<double>(k) / span : 1.0;
            const double v = m_lastParamVal + (val - m_lastParamVal) * t;
            core::Note* owner = pitchBendOwnerAt(cur);
            if (!owner) continue;
            auto* curve = core::flagCurve(*owner, m_flagKey);
            if (curve->empty()) {
                // The note's flag value becomes where the curve starts and ends.
                const double flat = core::getFlagValue(owner->flags, m_flagKey, m_flagAbsent);
                curve->push_back({0.0, flat});
                curve->push_back({spanMs(owner->startTick, owner->startTick + owner->lengthTicks), flat});
            }
            const double offset = spanMs(owner->startTick, cur);
            curve->erase(std::remove_if(curve->begin(), curve->end(), [&](const core::ValuePoint& pt) {
                return std::abs(pt.offsetMs - offset) < 1.0;
            }), curve->end());
            const auto it = std::lower_bound(curve->begin(), curve->end(), offset,
                [](const core::ValuePoint& pt, double x) { return pt.offsetMs < x; });
            curve->insert(it, core::ValuePoint{offset, v});
        }
        m_lastParamTick = clickTick;
        m_lastParamVal = val;
        m_dragModified = true;
        update();
        return;
    }
    if (m_paramMode == ParamMode::Flag) {
        const int newVal = static_cast<int>(std::round(laneYToValue(pos.y(), m_flagMin, m_flagMax)));
        for (auto& n : m_notes) {
            if (clickTick >= n.startTick && clickTick <= n.startTick + n.lengthTicks) {
                // On a note of a selection: the value goes to every selected note.
                if (m_selectedIds.size() > 1 && m_selectedIds.count(n.id)) {
                    for (auto& other : m_notes) {
                        if (m_selectedIds.count(other.id)) other.flags = core::setFlagValue(other.flags, m_flagKey, newVal, m_flagAbsent);
                    }
                }
                n.flags = core::setFlagValue(n.flags, m_flagKey, newVal, m_flagAbsent);
                m_dragModified = true;
                update();
                break;
            }
        }
        return;
    }
    // Curve stroke: the pointer's value is interpolated tick by tick and written into the note
    // that owns each tick, so the drawn line continues across notes (as in the lane's curve).
    const bool vibrato = m_paramMode == ParamMode::Vibrato;
    const double top = vibrato ? 100.0 : 200.0;
    const double val = laneYToValue(pos.y(), 0.0, top);
    if (m_lastParamTick < 0) {
        m_lastParamTick = clickTick;
        m_lastParamVal = val;
    }
    const int from = m_lastParamTick;
    const int span = std::abs(clickTick - from);
    const int step = (clickTick >= from) ? 1 : -1;
    const bool automated = vibrato || m_paramMode == ParamMode::Intensity || m_paramMode == ParamMode::Modulation;
    const int stride = std::max(1, span / 48);
    for (int k = 0; k <= span; k += stride) {
        const int cur = from + step * k;
        const double t = span > 0 ? static_cast<double>(k) / span : 1.0;
        const double vStroke = std::clamp(m_lastParamVal + (val - m_lastParamVal) * t, 0.0, top);
        const int v = static_cast<int>(std::round(vStroke));
        core::Note* owner = pitchBendOwnerAt(cur);
        if (!owner) continue;
        if (automated) {
            auto& curve = vibrato ? owner->vibratoCurve
                : m_paramMode == ParamMode::Intensity ? owner->intensityCurve : owner->modulationCurve;
            const double offset = spanMs(owner->startTick, cur);
            if (vibrato) {
                // A new curve starts as what the note already does, so only the drawn stretch changes.
                if (curve.empty()) {
                    const double durMs = noteDurMs(*owner);
                    std::vector<core::ValuePoint> seed;
                    for (double ms = 0.0; ms < durMs; ms += 20.0) {
                        seed.push_back({ms, core::vibratoDepthAt(*owner, ms / 1000.0, durMs / 1000.0)});
                    }
                    seed.push_back({durMs, core::vibratoDepthAt(*owner, durMs / 1000.0, durMs / 1000.0)});
                    curve = std::move(seed);
                }
                // The stroke overwrites everything it passed over since its last sample.
                const double before = spanMs(owner->startTick, k > 0 ? cur - step * stride : from);
                const double lo = std::min(before, offset), hi = std::max(before, offset);
                curve.erase(std::remove_if(curve.begin(), curve.end(), [&](const core::ValuePoint& pt) {
                    return pt.offsetMs > lo && pt.offsetMs < hi;
                }), curve.end());
            }
            // Replace a point at (almost) the same time, then keep the curve sorted by time.
            curve.erase(std::remove_if(curve.begin(), curve.end(), [&](const core::ValuePoint& pt) {
                return std::abs(pt.offsetMs - offset) < 1.0;
            }), curve.end());
            const auto it = std::lower_bound(curve.begin(), curve.end(), offset,
                [](const core::ValuePoint& pt, double x) { return pt.offsetMs < x; });
            curve.insert(it, core::ValuePoint{offset, vStroke});
        } else if (m_paramMode == ParamMode::Velocity) {
            owner->velocity = v;
            // On a note of a selection: every selected note takes the value.
            if (m_selectedIds.size() > 1 && m_selectedIds.count(owner->id)) {
                for (auto& other : m_notes) {
                    if (m_selectedIds.count(other.id)) other.velocity = v;
                }
            }
        }
    }
    m_lastParamTick = clickTick;
    m_lastParamVal = val;
    m_dragModified = true;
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

void PianoRollWidget::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) return;
    const QPoint pos = event->pos();
    if (const int band = backingBandAt(pos); band >= 0 && pos.x() < kKeyWidth) { // the volume as recorded
        moveBackingFader(band, 0.0);
        return;
    }
    if (inBackingBand(pos)) { // double click: back to the project's start
        const int index = backingBandAt(pos);
        m_backings[static_cast<size_t>(index)].offsetMs = 0.0;
        emit backingOffsetChanged(index, 0.0);
        emit backingOffsetCommitted(index);
        update();
        return;
    }
    if (pos.x() < kKeyWidth || pos.y() < headerHeight() || pos.y() > gridBottom()) {
        return;
    }

    // Double-clicking a junction mark (or cluster) jumps directly to Near zoom, centered on the junction.
    JunctionCluster cluster;
    if (hitTestJunctionCluster(pos, &cluster) >= 0 && !cluster.noteIds.empty()) {
        const int targetId = cluster.noteIds.front();
        zoomToJunctionNear(targetId);
        emit junctionClicked(targetId);
        return;
    }
    if (const int junction = hitTestJunction(pos); junction >= 0) {
        zoomToJunctionNear(junction);
        emit junctionClicked(junction);
        return;
    }

    const int hitId = hitTestNote(pos);
    if (hitId >= 0) {
        beginInlineLyricEdit(hitId);
        return;
    }
    // The transition box under a note: choose the alias that sings into it.
    QString ghostLabel;
    if (const int ghostNote = hitTestGhost(pos, &ghostLabel); ghostNote >= 0) {
        beginTransitionAliasEdit(ghostNote, ghostLabel);
        return;
    }
    // The alias written under a note: choose among the voicebank's, as V does.
    if (const int aliasNote = hitTestAliasLabel(pos); aliasNote >= 0) {
        m_selectedNoteId = aliasNote;
        m_selectAnchorId = aliasNote;
        m_selectedIds = {aliasNote};
        emit noteSelected(aliasNote);
        beginInlineLyricEdit(aliasNote);
        showAliasChoices(true);
        update();
        return;
    }

    // A note of another layer: edit that layer, on that note.
    const GhostTrack* other = nullptr;
    if (const core::Note* n = hitTestGhostTrack(pos, &other); n && other->layer >= 0) {
        const int layer = other->layer, tick = n->startTick, noteNum = n->noteNum; // the signal replaces the ghosts
        emit otherLayerPicked(layer, tick, noteNum);
        return;
    }

    core::Note note;
    note.id = nextNoteId();
    note.startTick = snapTick(xToTick(pos.x()));
    const int limit = makeRoomAt(note.startTick, std::max(m_snapTicks, m_defaultLengthTicks));
    if (limit < 0 || limit <= note.startTick) return;
    note.lengthTicks = std::min(std::max(m_snapTicks, m_defaultLengthTicks), limit - note.startTick);
    note.noteNum = yToNote(pos.y());
    note.lyric = "a";

    m_notes.push_back(note);
    syncAutoMode2Connections();
    m_selectedNoteId = note.id;
    m_selectedIds = {note.id};
    updateScrollBars();
    emit noteSelected(note.id);
    emit notesChanged();
    emit noteAuditionRequested(note);
    update();
}

void PianoRollWidget::zoomHorizontallyAt(double factor, double anchorX) {
    if (!(factor > 0.0) || !std::isfinite(factor)) return;
    const double oldPxPerTick = m_pixelsPerBeat / static_cast<double>(core::kTicksPerBeat);
    const double anchorOffset = std::max(0.0, anchorX - kKeyWidth);
    const double anchorTick = (anchorOffset + m_scrollX) / oldPxPerTick;

    setHorizontalZoom(m_pixelsPerBeat * factor);

    // Keep the tick under the pointer fixed while zooming
    const double newPxPerTick = m_pixelsPerBeat / static_cast<double>(core::kTicksPerBeat);
    m_hScroll->setValue(static_cast<int>(std::lround(anchorTick * newPxPerTick - anchorOffset)));
}

void PianoRollWidget::zoomVerticallyAt(double steps, double anchorY) {
    // Wheel deltas add up; each whole step scales the rows by ~12%, at least one pixel.
    m_rowZoomAccum += steps;
    int whole = static_cast<int>(m_rowZoomAccum);
    if (whole == 0) return;
    m_rowZoomAccum -= whole;

    const double anchorOffset = std::max(0.0, anchorY - headerHeight());
    const double anchorRow = (anchorOffset + m_scrollY) / m_rowHeight;
    int h = m_rowHeight;
    for (; whole != 0; whole += (whole > 0 ? -1 : 1)) {
        const int scaled = static_cast<int>(std::lround(h * (whole > 0 ? 1.12 : 1.0 / 1.12)));
        h = (whole > 0) ? std::max(h + 1, scaled) : std::min(h - 1, scaled);
    }
    h = std::clamp(h, kMinRowHeight, kMaxRowHeight);
    if (h == m_rowHeight) return;
    m_rowHeight = h;
    updateScrollBars();
    // Keep the pitch under the pointer fixed while zooming
    m_vScroll->setValue(static_cast<int>(std::lround(anchorRow * m_rowHeight - anchorOffset)));
    if (m_inlineEditNoteId >= 0) commitInlineLyricEdit();
    update();
}

void PianoRollWidget::wheelEvent(QWheelEvent* event) {
    // Trackpads report precise pixel deltas on both axes; mouse wheels report
    // angle deltas (120 per notch). Prefer pixels when available for smooth scrolling.
    const QPoint pixel = event->pixelDelta();
    const QPoint angle = event->angleDelta();
    const bool precise = !pixel.isNull();

    if (const int band = backingBandAt(event->position().toPoint()); band >= 0 && event->position().x() < kKeyWidth) {
        m_backingWheel += precise ? pixel.y() / 12.0 : angle.y() / 120.0; // a notch is one dB
        const double steps = std::trunc(m_backingWheel);
        m_backingWheel -= steps;
        if (steps != 0.0) moveBackingFader(band, m_backings[static_cast<size_t>(band)].gainDb + steps);
        event->accept();
        return;
    }

    if (event->modifiers() & Qt::ControlModifier) {
        const double dy = precise ? pixel.y() : angle.y() / 8.0; // ~15 units per notch
        if (dy != 0.0) {
            zoomHorizontallyAt(std::pow(1.15, dy / 15.0), event->position().x());
        }
        event->accept();
        return;
    }

    if (event->modifiers() & Qt::AltModifier) {
        // Some platforms move an Alt+wheel delta to the horizontal axis; take whichever is set.
        const QPoint d = precise ? pixel : angle;
        const double raw = (d.y() != 0) ? d.y() : d.x();
        const double steps = precise ? raw / 15.0 : raw / 120.0; // one mouse notch = one step
        if (steps != 0.0) zoomVerticallyAt(steps, event->position().y());
        event->accept();
        return;
    }

    // Angle units are 1 px each, so one mouse notch (120 units) scrolls about 120 px.
    constexpr double kPreciseGain = 1.5;
    double dx = precise ? pixel.x() * kPreciseGain : angle.x();
    double dy = precise ? pixel.y() * kPreciseGain : angle.y();

    // Classic mouse wheels have no horizontal axis: Shift turns vertical into horizontal
    if ((event->modifiers() & Qt::ShiftModifier) && dx == 0.0) {
        dx = dy;
        dy = 0.0;
    }

    if (dx == 0.0 && dy == 0.0) {
        event->ignore();
        return;
    }
    if (dx != 0.0) m_hScroll->setValue(m_hScroll->value() - static_cast<int>(std::lround(dx)));
    if (dy != 0.0) m_vScroll->setValue(m_vScroll->value() - static_cast<int>(std::lround(dy)));
    event->accept();
}

bool PianoRollWidget::event(QEvent* event) {
    switch (event->type()) { // Qt repaints for these by itself
    case QEvent::PaletteChange:
    case QEvent::ApplicationPaletteChange:
    case QEvent::StyleChange:
    case QEvent::FontChange:
    case QEvent::EnabledChange:
    case QEvent::LayoutDirectionChange:
    case QEvent::Resize:
    case QEvent::Show:
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    case QEvent::DevicePixelRatioChange:
#endif
        m_sceneChanged = true;
        break;
    default:
        break;
    }
    // Trackpad pinch gesture -> horizontal zoom around the fingers
    if (event->type() == QEvent::NativeGesture) {
        auto* gesture = static_cast<QNativeGestureEvent*>(event);
        if (gesture->gestureType() == Qt::ZoomNativeGesture) {
            zoomHorizontallyAt(1.0 + gesture->value(), gesture->position().x());
            event->accept();
            return true;
        }
    }
    if (event->type() == QEvent::TouchBegin || event->type() == QEvent::TouchUpdate ||
        event->type() == QEvent::TouchEnd || event->type() == QEvent::TouchCancel) {
        if (touch(static_cast<QTouchEvent*>(event))) return true;
    }
    // Tab would move the focus to another widget before reaching keyPressEvent.
    if (event->type() == QEvent::KeyPress && m_selectedNoteId >= 0) {
        const auto* key = static_cast<QKeyEvent*>(event);
        if (!(key->modifiers() & ~Qt::ShiftModifier) && (key->key() == Qt::Key_Tab || key->key() == Qt::Key_Backtab)) {
            editAdjacentLyric(key->key() == Qt::Key_Backtab || (key->modifiers() & Qt::ShiftModifier) ? -1 : 1);
            return true;
        }
    }
    if (event->type() == QEvent::ToolTip) {
        const auto* help = static_cast<QHelpEvent*>(event);
        if (m_dragMode == DragMode::None && help->pos().x() >= kKeyWidth) {
            JunctionCluster cluster;
            if (hitTestJunctionCluster(help->pos(), &cluster) >= 0) {
                QToolTip::showText(help->globalPos(),
                                   T("%1 junctions — click to zoom in").arg(cluster.noteIds.size()), this);
                return true;
            }
            const int hitId = hitTestNote(help->pos());
            const core::Note* note = hitId >= 0 ? noteById(hitId) : nullptr;
            const bool customBalloon = note && note->lyric != "R" && note->lyric != "r" &&
                                       noteWidthPx(*note) < kLodNearPx && m_selectedJunction != note->id;
            const NoteAlias* alias = (!customBalloon && hitId >= 0) ? noteAlias(hitId) : nullptr;
            QString phon;
            if (note && !note->phonemizer.empty()) {
                const QString name = note->phonemizer == core::kAutomaticPhonemizer ? T("Automatic (built-in)")
                                     : note->phonemizer == "@voicebank"            ? T("from the voicebank")
                                                                                   : QString::fromStdString(note->phonemizer);
                phon = T("Phonemizer: %1").arg(name);
            }
            if (alias) {
                QToolTip::showText(help->globalPos(), phon.isEmpty() ? alias->detail : alias->detail + QStringLiteral("\n") + phon, this);
                return true;
            }
            if (!phon.isEmpty()) {
                QToolTip::showText(help->globalPos(), phon, this);
                return true;
            }
            const GhostTrack* other = nullptr;
            if (hitId < 0 && hitTestGhostTrack(help->pos(), &other)) {
                QToolTip::showText(help->globalPos(), other->name + QStringLiteral("\n") + T("Double-click to edit this layer"), this);
                return true;
            }
        }
        QToolTip::hideText();
        return true;
    }
    return QOpenGLWidget::event(event);
}

void PianoRollWidget::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_X && event->modifiers() == Qt::NoModifier) {
        setSolidNotes(!m_solidNotes);
        return;
    }
    if (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) {
        deleteSelectedNote();
        return;
    }
    if (event->key() == Qt::Key_V && event->modifiers() == Qt::NoModifier && m_selectedNoteId >= 0) {
        beginInlineLyricEdit(m_selectedNoteId);
        showAliasChoices(true);
        return;
    }
    if ((event->key() == Qt::Key_F2 || event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) &&
        m_selectedNoteId >= 0) {
        beginInlineLyricEdit(m_selectedNoteId);
        return;
    }
    if ((event->modifiers() & Qt::ControlModifier) && event->key() == Qt::Key_A) {
        selectAll();
        return;
    }
    if ((event->modifiers() & Qt::ControlModifier) && event->key() == Qt::Key_C) {
        copySelected();
        return;
    }
    if ((event->modifiers() & Qt::ControlModifier) && event->key() == Qt::Key_X) {
        cutSelected();
        return;
    }
    if ((event->modifiers() & Qt::ControlModifier) && event->key() == Qt::Key_V) {
        pasteClipboard();
        return;
    }
    if ((event->modifiers() & Qt::ControlModifier) && event->key() == Qt::Key_D) {
        duplicateSelected();
        return;
    }
    if (event->key() == Qt::Key_Home) {
        m_playheadTick = 0;
        emit playheadMoved(0);
        update();
        return;
    }
    if (event->key() == Qt::Key_Left || event->key() == Qt::Key_Right) {
        const int dir = (event->key() == Qt::Key_Right) ? 1 : -1;
        if (event->modifiers() & Qt::ControlModifier) {
            bool resized = false;
            for (auto& n : m_notes) {
                if (m_selectedIds.count(n.id) > 0 || n.id == m_selectedNoteId) {
                    n.lengthTicks = std::max(m_snapTicks, n.lengthTicks + dir * m_snapTicks);
                    resized = true;
                }
            }
            if (resized) {
                updateScrollBars();
                emit notesChanged();
                update();
            }
            return;
        }
        if (!(event->modifiers() & Qt::AltModifier)) {
            selectAdjacentNote(dir, event->modifiers() & Qt::ShiftModifier);
            return;
        }
        const int step = (event->modifiers() & Qt::ShiftModifier) ? core::kTicksPerBeat : m_snapTicks;
        bool moved = false;
        for (auto& n : m_notes) {
            if (m_selectedIds.count(n.id) > 0 || n.id == m_selectedNoteId) {
                n.startTick = std::max(0, n.startTick + dir * step);
                moved = true;
            }
        }
        if (moved) {
            syncAutoMode2Connections();
            updateScrollBars();
            emit notesChanged();
            update();
        }
        return;
    }
    // Alt+Up and Alt+Down switch layers (the View menu): here they must never move the notes.
    if ((event->key() == Qt::Key_Up || event->key() == Qt::Key_Down) && (event->modifiers() & Qt::AltModifier)) {
        event->ignore();
        return;
    }
    if (event->key() == Qt::Key_Up || event->key() == Qt::Key_Down) {
        // Shift, Ctrl or Meta (Command) + Up/Down moves by one octave
        const bool octave = event->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier | Qt::MetaModifier);
        const int step = octave ? 12 : 1;
        const int dir = groupPitchDelta(m_notes, (event->key() == Qt::Key_Up) ? step : -step, m_selectedNoteId);
        bool moved = false;
        for (auto& n : m_notes) {
            if (dir != 0 && (m_selectedIds.count(n.id) > 0 || n.id == m_selectedNoteId)) {
                n.noteNum = std::clamp(n.noteNum + dir, kMinNote, kMaxNote);
                moved = true;
            }
        }
        if (moved) {
            syncAutoMode2Connections();
            revealNote(m_selectedNoteId);
            emit notesChanged();
            update();
        }
        return;
    }
    QOpenGLWidget::keyPressEvent(event);
}

} // namespace utau::ui

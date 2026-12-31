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
            // From now on the heights are what is seen, so that the edge follows the pointer.
            std::vector<int> seen;
            for (int i = 0; i < static_cast<int>(m_lanes.size()); ++i) seen.push_back(laneRect(i).height());
            for (size_t i = 0; i < m_lanes.size(); ++i) m_lanes[i].height = std::max(kMinLaneHeight, seen[i]);
            m_lanesByHand = true;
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
    // In the lanes the left button draws and the right one erases.
    if ((leftButton || (event->button() == Qt::RightButton && m_dragMode == DragMode::None)) &&
        pos.x() >= kKeyWidth && pos.y() >= gridBottom && pos.y() < viewportHeight()) {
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
        m_eraseStroke = event->button() == Qt::RightButton;
        m_lineStroke = event->modifiers() & Qt::ShiftModifier;
        m_strokeAnchor = pos;
        if (m_lineStroke) m_strokeNotes = m_notes;
        m_lastParamTick = -1;
        mouseMoveEvent(event);
        return;
    }
    if (event->button() != Qt::LeftButton) return;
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

} // namespace utau::ui

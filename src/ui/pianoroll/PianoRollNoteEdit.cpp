// Note placement in the piano roll: a track sings one note at a time, so new and resized notes keep out
// of the others, and notes that touch move their shared edge together.
#include "ui/pianoroll/PianoRollWidget.hpp"

#include <algorithm>
#include <climits>
#include <cmath>

namespace utau::ui {

int PianoRollWidget::freeEndAt(int tick) const {
    int end = INT_MAX;
    for (const auto& n : m_notes) {
        if (tick >= n.startTick && tick < n.startTick + n.lengthTicks) return -1;
        if (n.startTick > tick) end = std::min(end, n.startTick);
    }
    return end;
}

int PianoRollWidget::makeRoomAt(int tick, int wantedLength) {
    // A note drawn over another one: the one under it gives way. One that started before ends where
    // the new one starts; one that starts at the same place moves on and keeps what is left.
    const int minLen = std::max(1, std::min(m_snapTicks, wantedLength));
    for (auto& n : m_notes) {
        if (tick < n.startTick || tick >= n.startTick + n.lengthTicks) continue;
        if (n.startTick < tick) {
            n.lengthTicks = tick - n.startTick;
        } else {
            if (n.lengthTicks < 2 * minLen) return -1; // too short to share
            const int give = std::clamp(snapTick(std::min(wantedLength, n.lengthTicks / 2)), minLen, n.lengthTicks - minLen);
            n.startTick += give;
            n.lengthTicks -= give;
        }
        break; // notes do not overlap: only one is under the tick
    }
    return freeEndAt(tick);
}

void PianoRollWidget::resizeDraggedNote(core::Note& note, int deltaTicks, bool leftEdge) {
    const int origStart = m_dragOrigStartTick;
    const int origEnd = m_dragOrigStartTick + m_dragOrigLengthTicks;
    // A note may get as short as the snap; one already shorter keeps its length as the least.
    const auto minLength = [this](const core::Note& n) { return std::max(1, std::min(m_snapTicks, n.lengthTicks)); };
    const int ownMin = std::max(1, std::min(m_snapTicks, m_dragOrigLengthTicks));

    // The originals: the drag is measured from where it began, so going back restores the neighbour.
    const core::Note* touching = nullptr;
    int bound = leftEdge ? 0 : INT_MAX;
    for (const auto& o : m_dragOrigNotes) {
        if (o.id == note.id) continue;
        const int oEnd = o.startTick + o.lengthTicks;
        if (leftEdge) {
            if (oEnd == origStart && !touching) touching = &o;
            if (o.startTick < origStart) bound = std::max(bound, oEnd);
        } else {
            if (o.startTick == origEnd && !touching) touching = &o;
            if (o.startTick > origStart) bound = std::min(bound, o.startTick);
        }
    }

    if (leftEdge) {
        const int lo = touching ? touching->startTick + minLength(*touching) : bound;
        const int hi = origEnd - ownMin;
        const int start = lo > hi ? origStart : std::clamp(snapTick(origStart + deltaTicks), lo, hi);
        note.startTick = start;
        note.lengthTicks = origEnd - start;
        if (touching) {
            if (auto* prev = findNoteById(touching->id)) {
                prev->startTick = touching->startTick;
                prev->lengthTicks = start - touching->startTick;
            }
        }
        return;
    }

    const int touchingEnd = touching ? touching->startTick + touching->lengthTicks : 0;
    const int lo = origStart + ownMin;
    const int hi = touching ? touchingEnd - minLength(*touching) : bound;
    const int end = lo > hi ? origEnd : std::clamp(snapTick(origEnd + deltaTicks), lo, hi);
    note.startTick = origStart;
    note.lengthTicks = end - origStart;
    if (touching) {
        if (auto* next = findNoteById(touching->id)) {
            next->startTick = end;
            next->lengthTicks = touchingEnd - end;
        }
    }
}

void PianoRollWidget::beginDrawNote(const QPoint& pos) {
    core::Note note;
    note.id = nextNoteId();
    note.startTick = snapTick(xToTick(pos.x()));
    // The new note fits in the gap it is drawn in; drawn over another note, that one gives way.
    const int limit = makeRoomAt(note.startTick, std::max(m_snapTicks, m_defaultLengthTicks));
    if (limit < 0 || limit <= note.startTick) return;
    m_drawLimitTick = limit;
    note.lengthTicks = std::min(std::max(m_snapTicks, m_defaultLengthTicks), limit - note.startTick);
    note.noteNum = yToNote(pos.y());
    note.lyric = "a";
    m_notes.push_back(note);
    m_selectedNoteId = note.id;
    m_selectedIds = {note.id};
    m_dragMode = DragMode::DrawNewNote;
    m_dragNoteId = note.id;
    m_dragStartPos = pos;
    m_dragModified = true;
    emit noteSelected(note.id);
    emit noteAuditionRequested(note);
    update();
}

void PianoRollWidget::dragNote(const QPoint& pos) {
    auto* n = findNoteById(m_dragNoteId);
    if (!n) return;

    const double pxPerTick = m_pixelsPerBeat / static_cast<double>(core::kTicksPerBeat);
    if (m_dragMode == DragMode::DrawNewNote) {
        // A click that barely moves keeps the default length.
        if ((pos - m_dragStartPos).manhattanLength() < 4) return;
        const int endTick = snapTick(xToTick(pos.x()));
        const int room = m_drawLimitTick - n->startTick;
        n->lengthTicks = std::clamp(endTick - n->startTick, std::min(m_snapTicks, room), room);
        m_dragModified = true;
        update();
        return;
    }

    if (m_dragMode == DragMode::PitchPoint) {
        const double clickMs = spanMs(n->startTick, xToTick(pos.x()));
        const double pitchOffset = std::clamp(yToPitch(pos.y()) - n->noteNum, -24.0, 24.0);
        if (m_dragPointIdx < 0) {
            n->pbsTimeMs = clickMs;
            n->pbsPitchSemis = pitchOffset;
        } else if (static_cast<size_t>(m_dragPointIdx) < n->pitchPoints.size()) {
            double prevMs = n->pbsTimeMs;
            for (int i = 0; i < m_dragPointIdx; ++i) {
                prevMs += n->pitchPoints[static_cast<size_t>(i)].widthMs;
            }
            n->pitchPoints[static_cast<size_t>(m_dragPointIdx)].widthMs = std::max(5.0, clickMs - prevMs);
            n->pitchPoints[static_cast<size_t>(m_dragPointIdx)].pitchOffsetSemis = pitchOffset;
        }
        m_dragModified = true;
        update();
        return;
    }

    const int deltaTicks = static_cast<int>(std::round((pos.x() - m_dragStartPos.x()) / pxPerTick));

    if (m_dragMode == DragMode::Move) {
        const int deltaRows = static_cast<int>(std::round(static_cast<double>(pos.y() - m_dragStartPos.y()) / m_rowHeight));
        const int snappedDeltaTicks = snapTick(m_dragOrigStartTick + deltaTicks) - m_dragOrigStartTick;
        for (size_t i = 0; i < m_notes.size() && i < m_dragOrigNotes.size(); ++i) {
            if (m_selectedIds.count(m_notes[i].id) > 0 || m_notes[i].id == m_dragNoteId) {
                m_notes[i].startTick = std::max(0, m_dragOrigNotes[i].startTick + snappedDeltaTicks);
                m_notes[i].noteNum = std::clamp(m_dragOrigNotes[i].noteNum - deltaRows, kMinNote, kMaxNote);
            }
        }
        if (n->noteNum != m_lastAuditionedPitch) {
            m_lastAuditionedPitch = n->noteNum;
            emit noteAuditionRequested(*n);
        }
    } else if (m_dragMode == DragMode::ResizeRight || m_dragMode == DragMode::ResizeLeft) {
        resizeDraggedNote(*n, deltaTicks, m_dragMode == DragMode::ResizeLeft);
    }

    m_dragModified = true;
    update();
}

} // namespace utau::ui

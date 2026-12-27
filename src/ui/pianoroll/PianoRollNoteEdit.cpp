// Note placement in the piano roll: a track sings one note at a time, so new and resized notes keep out
// of the others, and notes that touch move their shared edge together, unless Shift pulls them apart.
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

int PianoRollWidget::groupPitchDelta(const std::vector<core::Note>& notes, int delta, int alsoId) const {
    int low = kMaxNote, high = kMinNote;
    for (const auto& n : notes) {
        if (m_selectedIds.count(n.id) == 0 && n.id != alsoId) continue;
        low = std::min(low, n.noteNum);
        high = std::max(high, n.noteNum);
    }
    if (low > high) return delta; // nothing selected
    return std::clamp(delta, kMinNote - low, kMaxNote - high);
}

void PianoRollWidget::resizeSelection(int deltaTicks, bool leftEdge, bool detached) {
    // From the notes as they were: Shift may be pressed or released in the middle of the drag.
    for (const auto& o : m_dragOrigNotes) {
        if (auto* n = findNoteById(o.id)) {
            n->startTick = o.startTick;
            n->lengthTicks = o.lengthTicks;
        }
    }
    // The edge of the dragged note goes to the grid; every selected note's same edge moves as much.
    // Measured from where the drag began, so going back restores the notes and their neighbours.
    const int origEdge = leftEdge ? m_dragOrigStartTick : m_dragOrigStartTick + m_dragOrigLengthTicks;
    const int d = snapTick(origEdge + deltaTicks) - origEdge;
    const int grow = leftEdge ? -d : d; // what each selected note gains in length
    const auto selected = [this, detached](int id) {
        return id == m_dragNoteId || (!detached && m_selectedIds.count(id) > 0);
    };
    // A note may get as short as the snap; one already shorter keeps its length as the least.
    const auto minLength = [this](const core::Note& n) { return std::max(1, std::min(m_snapTicks, n.lengthTicks)); };
    const auto endOf = [](const core::Note& n) { return n.startTick + n.lengthTicks; };

    std::vector<const core::Note*> order;
    for (const auto& o : m_dragOrigNotes) order.push_back(&o);
    std::stable_sort(order.begin(), order.end(), [](const core::Note* a, const core::Note* b) { return a->startTick < b->startTick; });

    for (size_t i = 0; i < order.size();) {
        if (!selected(order[i]->id)) {
            ++i;
            continue;
        }
        // A run: selected notes that touch each other. They stay joined, as one phrase that stretches.
        size_t j = i;
        while (j + 1 < order.size() && selected(order[j + 1]->id) && order[j + 1]->startTick == endOf(*order[j])) ++j;
        const int count = static_cast<int>(j - i + 1);

        int least = INT_MIN; // the most each note may lose
        for (size_t k = i; k <= j; ++k) least = std::max(least, minLength(*order[k]) - order[k]->lengthTicks);
        // Room on the side that moves: a touching note gives way down to its least, else the gap.
        const core::Note* neighbour = nullptr;
        int room = INT_MAX / 4;
        if (!leftEdge && j + 1 < order.size()) {
            const core::Note* next = order[j + 1];
            if (!detached && next->startTick == endOf(*order[j])) {
                neighbour = next;
                room = next->lengthTicks - minLength(*next);
            } else {
                room = std::max(0, next->startTick - endOf(*order[j]));
            }
        } else if (leftEdge) {
            room = order[i]->startTick; // not before the start of the song
            if (i > 0) {
                const core::Note* prev = order[i - 1];
                if (!detached && endOf(*prev) == order[i]->startTick) {
                    neighbour = prev;
                    room = prev->lengthTicks - minLength(*prev);
                } else {
                    room = std::max(0, order[i]->startTick - endOf(*prev));
                }
            }
        }
        const int most = room / count;
        const int g = least > most ? 0 : std::clamp(grow, least, most);

        if (!leftEdge) {
            int at = order[i]->startTick;
            for (size_t k = i; k <= j; ++k) {
                if (auto* n = findNoteById(order[k]->id)) {
                    n->startTick = at;
                    n->lengthTicks = order[k]->lengthTicks + g;
                    at += n->lengthTicks;
                }
            }
            if (neighbour) {
                if (auto* n = findNoteById(neighbour->id)) {
                    n->startTick = at;
                    n->lengthTicks = endOf(*neighbour) - at;
                }
            }
        } else {
            int at = endOf(*order[j]);
            for (size_t k = j + 1; k-- > i;) {
                if (auto* n = findNoteById(order[k]->id)) {
                    n->lengthTicks = order[k]->lengthTicks + g;
                    n->startTick = at - n->lengthTicks;
                    at = n->startTick;
                }
            }
            if (neighbour) {
                if (auto* n = findNoteById(neighbour->id)) {
                    n->startTick = neighbour->startTick;
                    n->lengthTicks = at - neighbour->startTick;
                }
            }
        }
        i = j + 1;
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
    m_drawAnchorTick = note.startTick;
    m_drawLeftLimitTick = 0;
    for (const auto& other : m_notes) {
        const int end = other.startTick + other.lengthTicks;
        if (other.startTick < note.startTick && end <= note.startTick) m_drawLeftLimitTick = std::max(m_drawLeftLimitTick, end);
    }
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

void PianoRollWidget::dragNote(const QPoint& pos, Qt::KeyboardModifiers modifiers) {
    auto* n = findNoteById(m_dragNoteId);
    if (!n) return;

    const double pxPerTick = m_pixelsPerBeat / static_cast<double>(core::kTicksPerBeat);
    if (m_dragMode == DragMode::DrawNewNote) {
        // A click that barely moves keeps the default length.
        if ((pos - m_dragStartPos).manhattanLength() < 4) return;
        const int endTick = snapTick(xToTick(pos.x()));
        const int anchor = m_drawAnchorTick;
        const int room = m_drawLimitTick - anchor;
        if (endTick >= anchor) {
            n->startTick = anchor;
            n->lengthTicks = std::clamp(endTick - anchor, std::min(m_snapTicks, room), room);
        } else {
            // Drawn leftwards: from the pointer to the end of the grid cell clicked, after the note before.
            const int cellEnd = anchor + std::clamp(m_snapTicks, 1, room);
            n->startTick = std::max({endTick, m_drawLeftLimitTick, 0});
            n->lengthTicks = cellEnd - n->startTick;
        }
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
        const int deltaPitch = groupPitchDelta(m_dragOrigNotes, -deltaRows, m_dragNoteId);
        const int snappedDeltaTicks = snapTick(m_dragOrigStartTick + deltaTicks) - m_dragOrigStartTick;
        for (size_t i = 0; i < m_notes.size() && i < m_dragOrigNotes.size(); ++i) {
            if (m_selectedIds.count(m_notes[i].id) > 0 || m_notes[i].id == m_dragNoteId) {
                m_notes[i].startTick = std::max(0, m_dragOrigNotes[i].startTick + snappedDeltaTicks);
                m_notes[i].noteNum = std::clamp(m_dragOrigNotes[i].noteNum + deltaPitch, kMinNote, kMaxNote);
            }
        }
        if (n->noteNum != m_lastAuditionedPitch) {
            m_lastAuditionedPitch = n->noteNum;
            emit noteAuditionRequested(*n);
        }
    } else if (m_dragMode == DragMode::ResizeRight || m_dragMode == DragMode::ResizeLeft) {
        resizeSelection(deltaTicks, m_dragMode == DragMode::ResizeLeft, modifiers.testFlag(Qt::ShiftModifier));
    }

    m_dragModified = true;
    update();
}

} // namespace utau::ui

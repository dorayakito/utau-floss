// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// The brushes of the piano roll: the eraser and the vibrato brush. A stroke paints the notes it crosses,
// and the whole stroke is one undo step (notesChanged on release).
#include "ui/pianoroll/PianoRollWidget.hpp"

#include "core/model/Vibrato.hpp"

#include <QGuiApplication>

#include <algorithm>

namespace utau::ui {

void PianoRollWidget::beginBrush(const QPoint& pos) {
    m_dragMode = DragMode::Brush;
    m_brushed.clear();
    m_dragStartPos = pos;
    brushAt(pos);
}

void PianoRollWidget::brushAt(const QPoint& pos) {
    const int id = hitTestNote(pos);
    if (id < 0 || m_brushed.count(id)) return;
    m_brushed.insert(id);
    if (m_tool == EditTool::Erase) {
        m_notes.erase(std::remove_if(m_notes.begin(), m_notes.end(), [id](const core::Note& n) { return n.id == id; }),
                      m_notes.end());
        m_selectedIds.erase(id);
        if (m_selectedNoteId == id) m_selectedNoteId = -1;
    } else {
        // Alt, held during the stroke, takes the vibrato off instead.
        const bool on = !(QGuiApplication::keyboardModifiers() & Qt::AltModifier);
        for (auto& n : m_notes) {
            if (n.id == id) {
                core::setVibrato(n, on);
                break;
            }
        }
    }
    m_dragModified = true;
    update();
}

void PianoRollWidget::finishBrush(const QPoint& pos) {
    m_dragMode = DragMode::None;
    m_brushed.clear();
    const bool modified = m_dragModified;
    // A click that touched no note moves the playhead, as with the other tools.
    if (!modified && (pos - m_dragStartPos).manhattanLength() < 4) movePlayheadTo(m_dragStartPos.x());
    m_dragModified = false;
    setCursor(Qt::CrossCursor);
    if (modified) {
        syncAutoMode2Connections();
        updateScrollBars();
        emit noteSelected(m_selectedNoteId);
        emit notesChanged();
    }
    update();
}

} // namespace utau::ui

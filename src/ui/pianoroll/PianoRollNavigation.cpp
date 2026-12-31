// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// PianoRollWidget: zoom, wheel, gestures and keyboard.
#include "core/model/Vibrato.hpp"
#include "ui/pianoroll/PianoRollWidget.hpp"
#include "ui/app/Translator.hpp"

#include <QKeyEvent>
#include <QHelpEvent>
#include <QNativeGestureEvent>
#include <QToolTip>
#include <QTouchEvent>
#include <QWheelEvent>

#include <algorithm>
#include <utility>
#include <cmath>
#include <QScrollBar>

namespace utau::ui {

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
                                   T("%1 junctions: click to zoom in").arg(cluster.noteIds.size()), this);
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

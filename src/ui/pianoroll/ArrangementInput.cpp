// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// ArrangementWidget: mouse, keys, wheel and tooltips.
#include "ui/pianoroll/ArrangementWidget.hpp"
#include "ui/pianoroll/ArrangementMetrics.hpp"
#include "ui/pianoroll/PianoRollWidget.hpp"
#include "ui/app/Translator.hpp"

#include <QContextMenuEvent>
#include <QGuiApplication>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QToolTip>
#include <QWheelEvent>

#include <algorithm>
#include <climits>
#include <cmath>

namespace utau::ui {

using namespace arrangement;

void ArrangementWidget::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) return;
    const QPointF pos = event->position();
    m_pressPos = pos;
    m_moved = false;
    event->accept();
    if (onGrip(pos)) {
        m_drag = Drag::Height;
        m_pressValue = height();
        m_pressPos = event->globalPosition();
        return;
    }
    const Hit hit = hitTest(pos);
    m_press = hit;
    const size_t layer = static_cast<size_t>(std::max(0, hit.row));
    const size_t backing = static_cast<size_t>(std::max(0, hit.row - layerCount()));
    switch (hit.part) {
    case Part::None: return;
    case Part::Ruler: {
        const int tick = std::max(0, m_roll->snapped(static_cast<int>(tickAt(pos.x()))));
        if (event->modifiers() & Qt::ShiftModifier) {
            m_drag = Drag::Loop;
            m_dragTick = tick;
        } else {
            m_roll->seekTo(tick);
        }
        return;
    }
    case Part::Fx: emit fxClicked(hit.row); return;
    case Part::Mute: emit muteClicked(hit.row); return;
    case Part::Solo: emit soloClicked(hit.row); return;
    case Part::Singer: emit singerClicked(hit.row, mapToGlobal(partRect(hit.row, hit.part).bottomLeft().toPoint())); return;
    case Part::Phonemizer: emit phonemizerClicked(hit.row, mapToGlobal(partRect(hit.row, hit.part).bottomLeft().toPoint())); return;
    case Part::Volume:
        m_drag = Drag::Volume;
        m_pressValue = m_layers[layer].volume;
        return;
    case Part::Pan:
        m_drag = Drag::Pan;
        m_pressValue = m_layers[layer].pan;
        return;
    case Part::Name:
        m_drag = Drag::Reorder;
        emit layerPicked(hit.row);
        return;
    case Part::BackingName: return;
    case Part::BackingFx: emit backingFxClicked(static_cast<int>(backing)); return;
    case Part::BackingMute: emit backingMuteClicked(static_cast<int>(backing)); return;
    case Part::BackingVolume:
        m_drag = Drag::BackingVolume;
        m_pressValue = m_roll->backings()[backing].gainDb;
        return;
    case Part::BackingWave:
        m_drag = Drag::BackingOffset;
        m_pressValue = m_roll->backings()[backing].offsetMs;
        m_heldExtent = extent();
        setCursor(Qt::SizeHorCursor);
        return;
    case Part::Notes: break;
    }

    // In the notes a click never changes the layer on the piano roll (the name and a double click do).
    emit blocksPressed();
    m_heldExtent = extent();
    const double tick = tickAt(pos.x());
    const int index = blockAt(hit.row, pos.x());
    const bool toggle = event->modifiers() & Qt::ControlModifier;
    std::pair<int, int> key{-1, -1};
    if (index >= 0) key = {hit.row, blocksOf(hit.row)[static_cast<size_t>(index)].ids.front()};
    auto view = m_roll->viewRange();
    const bool inBox = tick >= view.startTick && tick <= view.endTick;
    m_clickBlock = {-1, -1};
    ++m_revision;
    // The box of what the piano roll shows is dragged to move the view, over a block too: a click there
    // selects the block, and once selected a drag moves it.
    if (index >= 0 && (!inBox || toggle || m_selected.count(key))) {
        if (toggle && m_selected.count(key)) m_selected.erase(key);
        else {
            if (!toggle && !m_selected.count(key)) m_selected.clear();
            m_selected.insert(key);
            m_drag = Drag::Block;
            m_dragTick = tick;
            m_dropTicks = m_dropLayers = 0;
        }
    } else {
        if (!inBox) { // jumps there
            m_roll->scrollViewTo(tick - (view.endTick - view.startTick) / 2.0);
            view = m_roll->viewRange();
        }
        if (index >= 0) m_clickBlock = key;
        else if (!toggle) m_selected.clear();
        m_drag = Drag::View;
        m_dragTick = tick - view.startTick;
        setCursor(Qt::ClosedHandCursor);
    }
    if (m_drag == Drag::None) m_heldExtent = 0.0;
    update();
}

void ArrangementWidget::moveBlockDrag(const QPointF& pos, Qt::KeyboardModifiers modifiers) {
    const std::vector<core::NoteGroup> blocks = selection();
    if (blocks.empty()) return;
    // Snapped to the beat, or to the bar with Shift.
    const int step = core::kTicksPerBeat * (modifiers & Qt::ShiftModifier ? 4 : 1);
    int earliest = INT_MAX, top = layerCount(), bottom = 0;
    for (const core::NoteGroup& g : blocks) {
        top = std::min(top, g.layer);
        bottom = std::max(bottom, g.layer);
        for (const Block& b : blocksOf(g.layer)) {
            if (m_selected.count({g.layer, b.ids.front()})) earliest = std::min(earliest, b.from);
        }
    }
    m_dropTicks = std::max(-earliest, static_cast<int>(std::lround((tickAt(pos.x()) - m_dragTick) / step)) * step);
    m_dropLayers = std::clamp(rowAt(pos.y()) - m_press.row, -top, layerCount() - 1 - bottom);
    m_dropCopy = modifiers & Qt::AltModifier;
    m_dropFits = !m_dropCheck || m_dropCheck(blocks, m_dropTicks, m_dropLayers, m_dropCopy);
    update();
}

void ArrangementWidget::mouseMoveEvent(QMouseEvent* event) {
    const QPointF pos = event->position();
    // A release can get lost (a menu or another window took it): without the button down, the drag is over.
    if (m_drag != Drag::None && !(event->buttons() & Qt::LeftButton)) {
        m_drag = Drag::None;
        m_heldExtent = 0.0;
        update();
    }
    const double dx = pos.x() - m_pressPos.x();
    const bool fine = event->modifiers() & Qt::ShiftModifier;
    const size_t layer = static_cast<size_t>(std::max(0, m_press.row));
    const int backing = m_press.row - layerCount();
    switch (m_drag) {
    case Drag::Height:
        m_userHeight = std::max(kRulerPx + rowPx() + 1, static_cast<int>(m_pressValue + event->globalPosition().y() - m_pressPos.y()));
        applyHeight();
        update();
        return;
    case Drag::Volume:
        if (layer >= m_layers.size()) return;
        m_layers[layer].volume = std::clamp(std::round((m_pressValue + dx * (fine ? 0.005 : 0.02)) * 100.0) / 100.0, 0.0, 2.0);
        ++m_revision;
        emit volumeChanged(m_press.row, m_layers[layer].volume);
        update();
        return;
    case Drag::Pan:
        if (layer >= m_layers.size()) return;
        m_layers[layer].pan = std::clamp(std::round((m_pressValue + dx * (fine ? 0.005 : 0.02)) * 100.0) / 100.0, -1.0, 1.0);
        ++m_revision;
        emit panChanged(m_press.row, m_layers[layer].pan);
        update();
        return;
    case Drag::BackingVolume:
        m_roll->changeBackingGain(backing, m_pressValue + dx * (fine ? 0.1 : 0.4));
        update();
        return;
    case Drag::BackingOffset: {
        const double ms = m_roll->msOfTick(tickAt(pos.x())) - m_roll->msOfTick(tickAt(m_pressPos.x()));
        m_moved = m_moved || std::abs(dx) >= 3.0;
        if (m_moved) m_roll->dragBacking(backing, m_pressValue + ms * (fine ? 0.1 : 1.0));
        update();
        return;
    }
    case Drag::Loop: {
        const double tick = std::max(0, m_roll->snapped(static_cast<int>(tickAt(pos.x()))));
        if (tick != m_dragTick) m_roll->markLoop(static_cast<int>(std::min(tick, m_dragTick)), static_cast<int>(std::max(tick, m_dragTick)));
        update();
        return;
    }
    case Drag::Reorder:
        if (std::abs(pos.y() - m_pressPos.y()) >= 4.0 && layerCount() > 1) m_moved = true;
        if (m_moved) {
            m_reorderY = pos.y();
            // Near the top or bottom edge, the rows scroll to show where it goes.
            if (m_reorderY < kRulerPx + 6.0) m_scroll -= 6;
            else if (m_reorderY > height() - 7.0) m_scroll += 6;
            clampScroll();
            setCursor(Qt::ClosedHandCursor);
            update();
        }
        return;
    case Drag::Block:
        m_moved = m_moved || std::abs(dx) >= 4.0 || std::abs(pos.y() - m_pressPos.y()) >= 8.0;
        if (m_moved) {
            setCursor(Qt::ClosedHandCursor);
            moveBlockDrag(pos, event->modifiers());
        }
        return;
    case Drag::View:
        m_moved = m_moved || std::abs(dx) >= 3.0;
        if (!m_moved) return;
        m_roll->scrollViewTo(std::clamp(tickAt(pos.x()), 0.0, extent()) - m_dragTick);
        update();
        return;
    case Drag::None: break;
    }
    if (onGrip(pos)) {
        setCursor(Qt::SizeVerCursor);
        return;
    }
    const Hit hit = hitTest(pos);
    const bool slides = hit.part == Part::Volume || hit.part == Part::Pan || hit.part == Part::BackingVolume || hit.part == Part::BackingWave;
    setCursor(hit.part == Part::None ? Qt::ArrowCursor : slides ? Qt::SizeHorCursor : Qt::PointingHandCursor);
    if (hit == m_hover) return;
    m_hover = hit;
    update();
}

void ArrangementWidget::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton || m_drag == Drag::None) return;
    const Drag drag = std::exchange(m_drag, Drag::None);
    m_heldExtent = 0.0;
    setCursor(Qt::PointingHandCursor);
    update();
    switch (drag) {
    case Drag::Height:
        applyHeight();
        emit userHeightChanged(m_userHeight);
        return;
    case Drag::Volume:
    case Drag::Pan: emit mixCommitted(); return;
    case Drag::View:
        if (!m_moved && m_clickBlock.first >= 0) {
            m_selected = {m_clickBlock};
            ++m_revision;
        }
        return;
    case Drag::BackingOffset:
        if (m_moved) m_roll->commitBacking(m_press.row - layerCount());
        return;
    case Drag::Reorder:
        if (m_moved) {
            const int to = rowAt(event->position().y());
            if (to != m_press.row) emit layerMoved(m_press.row, to);
        }
        return;
    case Drag::Block:
        if (m_moved && m_dropFits && (m_dropTicks != 0 || m_dropLayers != 0)) {
            emit blocksMoved(selection(), m_dropTicks, m_dropLayers, m_dropCopy);
        }
        return;
    default: return;
    }
}

void ArrangementWidget::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) return;
    if (onGrip(event->position())) {
        m_userHeight = 0; // double-click on the edge: fit the rows again
        applyHeight();
        emit userHeightChanged(0);
        return;
    }
    const Hit hit = hitTest(event->position());
    switch (hit.part) {
    case Part::Name: emit renameRequested(hit.row); return;
    case Part::Notes: emit layerPicked(hit.row); return;
    case Part::Ruler: zoomTo(0.0, extent()); return; // the whole song again
    case Part::Volume:
        emit volumeChanged(hit.row, 1.0);
        emit mixCommitted();
        return;
    case Part::Pan:
        emit panChanged(hit.row, 0.0);
        emit mixCommitted();
        return;
    case Part::BackingVolume: m_roll->changeBackingGain(hit.row - layerCount(), 0.0); return;
    default: mousePressEvent(event); // two quick clicks on mute are two clicks
    }
}

void ArrangementWidget::keyPressEvent(QKeyEvent* event) {
    if (event->matches(QKeySequence::Paste)) {
        emit blocksPressed();
        emit pasteRequested();
        return;
    }
    if (event->key() == Qt::Key_Escape && !m_selected.empty()) {
        m_selected.clear();
        m_drag = Drag::None;
        ++m_revision;
        update();
        return;
    }
    const bool remove = event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace;
    const bool copy = event->matches(QKeySequence::Copy), cut = event->matches(QKeySequence::Cut);
    if ((remove || copy || cut) && !m_selected.empty()) {
        emit blocksPressed();
        const auto blocks = selection();
        if (copy || cut) emit blocksCopied(blocks);
        if (remove || cut) emit blocksDeleted(blocks);
        return;
    }
    QWidget::keyPressEvent(event);
}

void ArrangementWidget::focusOutEvent(QFocusEvent* event) {
    if (event->reason() != Qt::PopupFocusReason && !m_selected.empty()) {
        m_selected.clear();
        ++m_revision;
        update();
    }
    QWidget::focusOutEvent(event);
}

void ArrangementWidget::leaveEvent(QEvent* event) {
    m_hover = {};
    update();
    QWidget::leaveEvent(event);
}

void ArrangementWidget::resizeEvent(QResizeEvent* event) {
    clampScroll();
    QWidget::resizeEvent(event);
}

void ArrangementWidget::contextMenuEvent(QContextMenuEvent* event) {
    const Hit hit = hitTest(event->pos());
    if (hit.part == Part::Ruler) return;
    if (hit.row >= layerCount()) m_roll->askBackingMenu(hit.row - layerCount(), event->globalPos());
    else if (hit.row >= 0) emit menuRequested(hit.row, event->globalPos());
    else emit emptyMenuRequested(event->globalPos());
}

void ArrangementWidget::wheelEvent(QWheelEvent* event) {
    const QPoint d = event->pixelDelta().isNull() ? event->angleDelta() / 4 : event->pixelDelta();
    const double along = d.x() != 0 ? d.x() : d.y();
    if (event->modifiers() & Qt::ControlModifier) {
        // Zoom around what is under the pointer.
        const double x = std::max<double>(headerWidth(), event->position().x());
        const double tick = tickAt(x), span = viewSpan() * std::pow(1.15, -d.y() / 30.0);
        zoomTo(tick - (tick - viewFrom()) / viewSpan() * span, span);
    } else if (d.y() != 0 && !(event->modifiers() & Qt::ShiftModifier) && rowCount() * rowPx() > height() - 1 - kRulerPx) {
        m_scroll -= d.y();
        clampScroll();
    } else if (m_span > 0.0) {
        zoomTo(m_from - along / 30.0 * m_span / 8.0, m_span);
    } else {
        const auto view = m_roll->viewRange();
        m_roll->scrollViewTo(view.startTick - along / 30.0 * (view.endTick - view.startTick) / 8.0);
    }
    update();
    event->accept();
}

bool ArrangementWidget::event(QEvent* event) {
    // Delete, copy and paste are the blocks' while this has the keyboard, not the window's.
    if (event->type() == QEvent::ShortcutOverride) {
        auto* key = static_cast<QKeyEvent*>(event);
        const bool blocks = !m_selected.empty() && (key->key() == Qt::Key_Delete || key->key() == Qt::Key_Backspace ||
                                                    key->key() == Qt::Key_Escape || key->matches(QKeySequence::Copy) ||
                                                    key->matches(QKeySequence::Cut));
        if (blocks || key->matches(QKeySequence::Paste)) {
            event->accept();
            return true;
        }
    }
    if (event->type() == QEvent::ToolTip) {
        const auto* help = static_cast<QHelpEvent*>(event);
        const Hit hit = hitTest(help->pos());
        QString text;
        switch (hit.part) {
        case Part::Fx: {
            const int fx = m_layers[static_cast<size_t>(hit.row)].effects;
            text = fx > 0 ? T("Effects (%1)...").arg(fx) : T("Effects...");
            break;
        }
        case Part::BackingFx: {
            const int fx = m_roll->backings()[static_cast<size_t>(hit.row - layerCount())].effects;
            text = fx > 0 ? T("Effects (%1)...").arg(fx) : T("Effects...");
            break;
        }
        case Part::Mute:
        case Part::BackingMute: text = T("Toggle Mute"); break;
        case Part::Solo: text = T("Toggle Solo"); break;
        case Part::Ruler: text = T("Click to move the playhead, Shift-drag to loop, Ctrl+wheel to zoom"); break;
        case Part::Singer: text = T("Singer"); break;
        case Part::Phonemizer: text = T("Phonemizer"); break;
        case Part::Volume:
        case Part::BackingVolume: text = T("Volume: drag sideways (Shift: finer). Double-click: default"); break;
        case Part::Pan: text = T("Pan: drag sideways (Shift: finer). Double-click: center"); break;
        case Part::BackingWave: text = T("Drag to move the instrumental in time (Shift: finer)"); break;
        case Part::Name:
        case Part::Notes: {
            const Layer& layer = m_layers[static_cast<size_t>(hit.row)];
            text = layer.name + QStringLiteral("\n") + (layer.voice.isEmpty() ? QString() : layer.voice + QStringLiteral("\n")) +
                   (hit.row == m_active ? T("This is the layer on the piano roll")
                    : hit.part == Part::Name ? T("Click to edit this layer (Alt+Up / Alt+Down)") : T("Double-click to edit this layer")) +
                   QStringLiteral("\n") + (hit.part == Part::Name ? T("Drag by the name to change the order")
                                                                 : T("Drag a block to move it (Alt: copy, Shift: by bar)"));
            break;
        }
        default: break;
        }
        if (text.isEmpty()) QToolTip::hideText();
        else QToolTip::showText(help->globalPos(), text, this);
        return true;
    }
    return QWidget::event(event);
}

} // namespace utau::ui

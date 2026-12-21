// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// PianoRollWidget: the lyric field typed over a note, its alias choices and its keys.
#include "ui/PianoRollWidget.hpp"

#include <QKeyEvent>
#include <QLineEdit>
#include <QScrollBar>
#include <QTreeWidget>
#include <QWheelEvent>

#include <algorithm>
#include <vector>

namespace utau::ui {

void PianoRollWidget::beginInlineLyricEdit(int noteId) {
    auto* note = findNoteById(noteId);
    if (!note) return;
    revealNote(noteId);
    m_inlineEditNoteId = noteId;
    placeInlineLyricEdit();
    m_inlineEdit->setText(QString::fromStdString(note->lyric));
    m_inlineEdit->selectAll();
    m_inlineEdit->show();
    m_inlineEdit->setFocus();
}

void PianoRollWidget::placeInlineLyricEdit() {
    const auto* note = m_inlineEditNoteId >= 0 ? findNoteById(m_inlineEditNoteId) : nullptr;
    if (!note) return;
    const QRect r = noteRect(*note);
    m_inlineEdit->setGeometry(r.x(), r.y(), std::max(64, r.width()), r.height());
    if (m_aliasList->isHidden()) return;
    const int rows = std::min(10, m_aliasList->topLevelItemCount());
    const int w = std::min(340, std::max(120, viewportWidth() - kKeyWidth));
    const int h = rows * std::max(1, m_aliasList->sizeHintForRow(0)) + 2 * m_aliasList->frameWidth();
    const bool below = r.bottom() + 2 + h <= viewportHeight() || r.top() - 2 < h;
    m_aliasList->setGeometry(std::clamp(r.x(), kKeyWidth, std::max(kKeyWidth, viewportWidth() - w)),
                             below ? r.bottom() + 2 : r.top() - 2 - h, w, h);
}

void PianoRollWidget::showAliasChoices(bool related) {
    m_aliasList->clear();
    const auto* note = m_inlineEditNoteId >= 0 ? findNoteById(m_inlineEditNoteId) : nullptr;
    std::vector<AliasChoice> choices;
    if (note && m_aliasSource) {
        std::string previous;
        for (const auto* n : notesByTime()) {
            if (n->startTick >= note->startTick) break;
            const bool touches = n->startTick + n->lengthTicks >= note->startTick - 20;
            previous = touches && !core::isContinuationLyric(n->lyric) ? n->lyric : touches ? previous : std::string();
        }
        choices = m_aliasSource(m_inlineEdit->text(), *note, previous, related);
    }
    if (choices.empty()) {
        m_aliasList->hide();
        return;
    }
    const QColor dim = palette().color(QPalette::Disabled, QPalette::Text);
    QList<QTreeWidgetItem*> items;
    for (const auto& c : choices) {
        auto* item = new QTreeWidgetItem({c.alias, c.file});
        item->setForeground(1, dim);
        item->setToolTip(1, c.file);
        items.push_back(item);
    }
    m_aliasList->addTopLevelItems(items);
    m_aliasList->setColumnWidth(0, 120);
    m_aliasList->setCurrentItem(nullptr); // typing on and pressing Enter keeps what was typed
    m_aliasList->show();
    m_aliasList->raise();
    placeInlineLyricEdit();
}

void PianoRollWidget::moveAliasChoice(int step) {
    if (m_aliasList->isHidden()) {
        showAliasChoices(true);
        return;
    }
    const int count = m_aliasList->topLevelItemCount();
    const int current = m_aliasList->indexOfTopLevelItem(m_aliasList->currentItem());
    const int next = current < 0 ? (step > 0 ? 0 : count - 1) : std::clamp(current + step, 0, count - 1);
    auto* item = m_aliasList->topLevelItem(next);
    m_aliasList->setCurrentItem(item);
    m_inlineEdit->setText(item->text(0)); // what Enter and Tab will write
}

void PianoRollWidget::editAdjacentLyric(int dir) {
    const int from = m_inlineEditNoteId >= 0 ? m_inlineEditNoteId : m_selectedNoteId;
    commitInlineLyricEdit();
    const auto order = notesByTime();
    const auto it = std::find_if(order.begin(), order.end(), [&](const core::Note* n) { return n->id == from; });
    if (it == order.end()) return;
    for (auto i = (it - order.begin()) + dir; i >= 0 && i < static_cast<std::ptrdiff_t>(order.size()); i += dir) {
        const core::Note* n = order[static_cast<size_t>(i)];
        if (n->lyric == "R" || n->lyric == "r") continue;
        const int id = n->id;
        m_selectedNoteId = id;
        m_selectAnchorId = id;
        m_selectedIds = {id};
        emit noteSelected(id);
        beginInlineLyricEdit(id);
        update();
        return;
    }
}

void PianoRollWidget::setNoteAliases(std::unordered_map<int, NoteAlias> aliases) {
    m_noteAliases = std::move(aliases);
    update();
}

const PianoRollWidget::NoteAlias* PianoRollWidget::noteAlias(int noteId) const {
    const auto it = m_noteAliases.find(noteId);
    return it == m_noteAliases.end() ? nullptr : &it->second;
}

void PianoRollWidget::commitInlineLyricEdit() {
    m_aliasList->hide();
    if (m_inlineEditNoteId < 0 || !m_inlineEdit->isVisible()) return;
    const int id = m_inlineEditNoteId;
    m_inlineEditNoteId = -1;
    m_inlineEdit->hide();
    if (auto* note = findNoteById(id)) {
        const std::string newLyric = m_inlineEdit->text().trimmed().toStdString();
        if (!newLyric.empty() && newLyric != note->lyric) {
            note->lyric = newLyric;
            emit notesChanged();
            update();
        }
    }
    setFocus();
}

bool PianoRollWidget::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::Wheel && (watched == m_aliasList || watched == m_aliasList->viewport())) {
        // The list keeps the wheel even at its ends: what it leaves would scroll the piano roll.
        const auto* wheel = static_cast<QWheelEvent*>(event);
        QScrollBar* bar = m_aliasList->verticalScrollBar();
        const int rowHeight = std::max(1, m_aliasList->sizeHintForRow(0));
        const double px = wheel->pixelDelta().isNull() ? wheel->angleDelta().y() / 120.0 * 3.0 * rowHeight
                                                       : wheel->pixelDelta().y();
        m_aliasWheelPx += px;
        const int moved = static_cast<int>(m_aliasWheelPx);
        m_aliasWheelPx -= moved;
        bar->setValue(bar->value() - moved);
        event->accept();
        return true;
    }
    if (watched != m_inlineEdit || event->type() != QEvent::KeyPress) return QOpenGLWidget::eventFilter(watched, event);
    const auto* key = static_cast<QKeyEvent*>(event);
    switch (key->key()) {
    case Qt::Key_Return:
    case Qt::Key_Enter: // handled here: the line edit would pass it on, and Enter opens the editor
        commitInlineLyricEdit();
        return true;
    case Qt::Key_Tab:
    case Qt::Key_Backtab:
        editAdjacentLyric(key->key() == Qt::Key_Backtab || (key->modifiers() & Qt::ShiftModifier) ? -1 : 1);
        return true;
    case Qt::Key_Down:
    case Qt::Key_Up:
        moveAliasChoice(key->key() == Qt::Key_Down ? 1 : -1);
        return true;
    case Qt::Key_PageDown:
    case Qt::Key_PageUp:
        moveAliasChoice(key->key() == Qt::Key_PageDown ? 9 : -9);
        return true;
    case Qt::Key_Escape: // leave the lyric as it was
        m_aliasList->hide();
        m_inlineEditNoteId = -1;
        m_inlineEdit->hide();
        setFocus();
        return true;
    default:
        return QOpenGLWidget::eventFilter(watched, event);
    }
}

} // namespace utau::ui

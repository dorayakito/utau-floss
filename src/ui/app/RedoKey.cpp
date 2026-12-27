// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/app/RedoKey.hpp"

#include <QApplication>
#include <QKeyEvent>
#include <QWidget>

namespace utau::ui {

namespace {

class RedoFilter final : public QObject {
public:
    using QObject::QObject;
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() != QEvent::KeyPress && event->type() != QEvent::ShortcutOverride) return false;
        if (watched != QApplication::focusWidget()) return false; // its parents get what it leaves
        auto* key = static_cast<QKeyEvent*>(event);
        if (key->key() != Qt::Key_Y || key->modifiers() != Qt::ControlModifier || key->matches(QKeySequence::Redo)) return false;
        QKeyEvent redo(event->type(), Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier, QString(), key->isAutoRepeat());
        redo.setAccepted(event->type() == QEvent::KeyPress); // as Qt sends each of them
        QCoreApplication::sendEvent(watched, &redo);
        event->setAccepted(redo.isAccepted());
        return true;
    }
};

} // namespace

QList<QKeySequence> redoShortcuts() {
    QList<QKeySequence> keys = QKeySequence::keyBindings(QKeySequence::Redo);
    for (const QKeySequence& key : {QKeySequence(Qt::CTRL | Qt::Key_Y), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z)}) {
        if (!keys.contains(key)) keys << key;
    }
    return keys;
}

void installRedoKey(QApplication& app) {
    app.installEventFilter(new RedoFilter(&app));
}

} // namespace utau::ui

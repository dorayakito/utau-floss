// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/app/AccessibleNames.hpp"

#include <QAbstractButton>
#include <QAbstractSlider>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QEvent>
#include <QTextDocument>
#include <QTextDocumentFragment>
#include <QVariant>

namespace utau::ui {

namespace {

constexpr const char* kAutoName = "utauAutoAccessibleName";

/// A button whose text a screen reader cannot say as a word: a sign, a symbol, one or two letters.
bool unreadable(const QString& text) {
    QString t = text;
    t.remove('&');
    t = t.trimmed();
    if (t.size() <= 2) return true;
    for (const QChar c : t) {
        if (c.isLetterOrNumber()) return false;
    }
    return true;
}

bool wantsName(const QWidget* w) {
    if (const auto* b = qobject_cast<const QAbstractButton*>(w)) return unreadable(b->text());
    return qobject_cast<const QAbstractSlider*>(w) || qobject_cast<const QAbstractSpinBox*>(w);
}

void update(QWidget* w) {
    const QString given = w->accessibleName();
    if (!given.isEmpty() && given != w->property(kAutoName).toString()) return; // named in the code
    const QString name = accessibleNameFromToolTip(w);
    if (name == given) return;
    w->setAccessibleName(name);
    w->setProperty(kAutoName, name);
}

class NameFilter final : public QObject {
public:
    using QObject::QObject;
    bool eventFilter(QObject* watched, QEvent* event) override {
        const QEvent::Type type = event->type();
        if ((type == QEvent::Polish || type == QEvent::ToolTipChange) && watched->isWidgetType()) {
            auto* w = static_cast<QWidget*>(watched);
            if (wantsName(w)) update(w);
        }
        return false;
    }
};

} // namespace

QString accessibleNameFromToolTip(const QWidget* w) {
    if (!wantsName(w)) return {};
    const QString tip = w->toolTip();
    QString plain = Qt::mightBeRichText(tip) ? QTextDocumentFragment::fromHtml(tip).toPlainText() : tip;
    plain = plain.section(QChar('\n'), 0, 0).trimmed();
    if (plain.endsWith(QStringLiteral("..."))) plain.chop(3);
    else if (plain.endsWith(QChar(0x2026))) plain.chop(1);
    return plain.trimmed();
}

void installAccessibleNames(QApplication& app) {
    app.installEventFilter(new NameFilter(&app));
}

} // namespace utau::ui

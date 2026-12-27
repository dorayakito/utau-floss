// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/widgets/NoteActionBar.hpp"

#include "ui/app/AppStyle.hpp"
#include "ui/app/Translator.hpp"

#include <QHBoxLayout>
#include <QIcon>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QToolButton>

#include <algorithm>

namespace utau::ui {

QIcon slidersIcon(const QColor& ink) {
    QPixmap sliders(48, 48);
    sliders.fill(Qt::transparent);
    QPainter painter(&sliders);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(ink, 4, Qt::SolidLine, Qt::RoundCap));
    painter.setBrush(ink);
    const QPoint knobs[] = {{31, 13}, {17, 24}, {27, 35}};
    for (const QPoint& knob : knobs) {
        painter.drawLine(QPointF(9, knob.y()), QPointF(39, knob.y()));
        painter.drawEllipse(knob, 3, 3);
    }
    painter.end();
    return QIcon(sliders);
}

NoteActionBar::NoteActionBar(QWidget* parent) : QFrame(parent) {
    const Look& l = look();
    setObjectName(QStringLiteral("noteActions"));
    setAttribute(Qt::WA_StyledBackground);
    setCursor(Qt::ArrowCursor);
    setStyleSheet(QStringLiteral(
        "QFrame#noteActions { background: %1; border: 1px solid %2; border-radius: 8px; }"
        "QFrame#noteActions QToolButton { background: transparent; color: %3; border: none; border-radius: 6px; padding: 0 8px; }"
        "QFrame#noteActions QToolButton:pressed { background: %4; }")
        .arg(l.field.name(), l.border.name(), l.ink.name(), l.tint.name()));
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(3, 3, 3, 3);
    row->setSpacing(0);
    const auto key = [&](const QString& text, void (NoteActionBar::*clicked)()) {
        auto* button = new QToolButton(this);
        button->setText(text);
        button->setFocusPolicy(Qt::NoFocus);
        button->setMinimumSize(std::max(48, button->fontMetrics().horizontalAdvance(text) + 20), 42);
        connect(button, &QToolButton::clicked, this, clicked);
        row->addWidget(button);
        return button;
    };
    m_lyric = key(T("Lyric"), &NoteActionBar::lyricClicked);
    key(T("Duplicate"), &NoteActionBar::duplicateClicked);
    key(T("Delete"), &NoteActionBar::deleteClicked);
    m_properties = key(QString(), &NoteActionBar::propertiesClicked);
    m_properties->setIcon(slidersIcon(l.ink));
    m_properties->setIconSize(QSize(26, 26));
    m_properties->setToolTip(T("Properties"));
    m_properties->setAccessibleName(T("Properties"));
    hide();
}

void NoteActionBar::setKeys(bool several, bool properties) {
    m_lyric->setVisible(!several);
    m_properties->setVisible(properties);
    layout()->activate(); // the size is asked for right after
    resize(sizeHint());
}

QPoint NoteActionBar::placeFor(const QRect& note, const QRect& grid, const QSize& size) {
    constexpr int kGap = 10; // the edge of the note stays free for the finger
    const QRect seen = note.intersected(grid);
    const int x = std::clamp(seen.center().x() - size.width() / 2, grid.left(), std::max(grid.left(), grid.right() + 1 - size.width()));
    int y = note.top() - kGap - size.height();
    if (y < grid.top()) y = note.bottom() + 1 + kGap;
    return {x, std::clamp(y, grid.top(), std::max(grid.top(), grid.bottom() + 1 - size.height()))};
}

void NoteActionBar::mousePressEvent(QMouseEvent* event) { event->accept(); } // not for the notes below

} // namespace utau::ui

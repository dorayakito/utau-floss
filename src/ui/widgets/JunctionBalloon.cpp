// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/widgets/JunctionBalloon.hpp"

#include "ui/app/AppStyle.hpp"
#include "ui/pianoroll/JunctionMarks.hpp"
#include "ui/app/Translator.hpp"

#include <QButtonGroup>
#include <QMouseEvent>
#include <QPushButton>

#include <algorithm>

namespace utau::ui {

JunctionBalloon::JunctionBalloon(QWidget* parent) : QWidget(parent) {
    setFixedSize(kWidth, kBodyHeight + kTail);
    setCursor(Qt::ArrowCursor);
    m_loop = new QPushButton(QStringLiteral("▶  ") + T("Loop"), this);
    m_loop->setObjectName("primary");
    m_loop->setCheckable(true);
    m_loop->setGeometry(10, 35, 86, 25);
    m_before = new QPushButton(T("Before"), this);
    m_after = new QPushButton(T("After"), this);
    m_before->setObjectName("segmentLeft");
    m_after->setObjectName("segmentRight");
    m_before->setGeometry(104, 35, 71, 25);
    m_after->setGeometry(174, 35, 72, 25);
    auto* sides = new QButtonGroup(this);
    for (QPushButton* b : {m_before, m_after}) {
        b->setCheckable(true);
        sides->addButton(b);
    }
    for (QPushButton* b : {m_loop, m_before, m_after}) b->setFocusPolicy(Qt::NoFocus);
    m_before->setChecked(true);
    m_after->setToolTip(T("With the suggested change"));
    connect(m_loop, &QPushButton::toggled, this, &JunctionBalloon::loopToggled);
    connect(m_after, &QPushButton::toggled, this, &JunctionBalloon::sideChosen);
    hide();
}

void JunctionBalloon::setContent(const QString& title, const QString& problem, audio::JunctionKind kind) {
    m_title = title;
    m_problem = problem;
    m_kind = kind;
    update();
}

void JunctionBalloon::setLooping(bool on) {
    const QSignalBlocker blocker(m_loop);
    m_loop->setChecked(on);
    m_loop->setText((on ? QStringLiteral("■  ") : QStringLiteral("▶  ")) + T("Loop"));
}

void JunctionBalloon::setAfterAvailable(bool on) {
    if (!on) setAfter(false);
    m_after->setEnabled(on);
}

void JunctionBalloon::setAfter(bool after) {
    const QSignalBlocker blocker(m_after);
    (after ? m_after : m_before)->setChecked(true);
}

bool JunctionBalloon::after() const { return m_after->isChecked(); }

void JunctionBalloon::setTailX(int x) {
    x = std::clamp(x, 16, kWidth - 16);
    if (x == m_tailX) return;
    m_tailX = x;
    update();
}

void JunctionBalloon::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    QPainterPath body;
    body.addRoundedRect(QRectF(0.5, 0.5, kWidth - 1, kBodyHeight - 1), 6, 6);
    QPainterPath tail;
    tail.addPolygon(QPolygonF({QPointF(m_tailX - 7, kBodyHeight - 1.5), QPointF(m_tailX, kBodyHeight + 6.5),
                               QPointF(m_tailX + 7, kBodyHeight - 1.5)}));
    tail.closeSubpath();
    p.setPen(QPen(look().edge, 1));
    p.setBrush(look().field);
    p.drawPath(body.united(tail));

    int left = 10;
    if (m_kind != audio::JunctionKind::Good) {
        drawJunctionIcon(p, QPointF(18, 18), m_kind, look().dark);
        left = 34;
    }
    p.setFont(uiFont(12));
    const int problemWidth = p.fontMetrics().horizontalAdvance(m_problem);
    p.setPen(markColor(m_kind, look().dark));
    p.drawText(QPointF(kWidth - 12 - problemWidth, 22), m_problem);
    p.setFont(uiFont(13, true));
    p.setPen(look().ink);
    p.drawText(QPointF(left, 22), p.fontMetrics().elidedText(m_title, Qt::ElideRight, kWidth - 20 - problemWidth - left));
}

void JunctionBalloon::mousePressEvent(QMouseEvent* event) { event->accept(); } // not for the notes below

} // namespace utau::ui

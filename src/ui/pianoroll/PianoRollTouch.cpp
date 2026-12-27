// SPDX-License-Identifier: GPL-3.0-or-later
// Fingers on the piano roll. The widget takes the touches itself: if it leaves the first finger for Qt
// to turn into the mouse, Qt never sends it the second one. One finger edits, as the left button does;
// two scroll and zoom; one that rests opens the menu of the right button.
#include "ui/pianoroll/PianoRollWidget.hpp"

#include <QApplication>
#include <QMouseEvent>
#include <QScrollBar>
#include <QTimer>
#include <QTouchEvent>

#include <algorithm>
#include <cmath>

namespace utau::ui {

namespace {
constexpr int kPressDelayMs = 80;     ///< Time for a second finger to land before the first one edits
constexpr int kLongPressMs = 550;
constexpr double kTapSlop = 8.0;      ///< A finger that moves less than this is resting
constexpr double kPinchStart = 14.0;  ///< Change of distance between the fingers that starts a zoom
constexpr double kPinchSpan = 40.0;   ///< Fingers closer than this on an axis do not zoom it
} // namespace

void PianoRollWidget::sendMouse(QEvent::Type type, const QPointF& pos, Qt::MouseButton button) {
    const bool move = type == QEvent::MouseMove;
    QMouseEvent mouse(type, pos, mapToGlobal(pos), move ? Qt::NoButton : button,
                      type == QEvent::MouseButtonRelease ? Qt::NoButton : button, Qt::NoModifier);
    QApplication::sendEvent(this, &mouse);
}

void PianoRollWidget::pressFinger() {
    m_fingerTimer->stop();
    m_finger = Finger::Pressed;
    setFocus(Qt::MouseFocusReason);
    const bool again = m_lastTap.isValid() && m_lastTap.elapsed() < QApplication::doubleClickInterval() &&
                       (m_lastTapPos - m_fingerStart).manhattanLength() < 24.0;
    m_lastTap.invalidate();
    sendMouse(again ? QEvent::MouseButtonDblClick : QEvent::MouseButtonPress, m_fingerStart, Qt::LeftButton);
}

void PianoRollWidget::dropFinger() {
    // What a click without a drag would do (move the playhead) was not meant; an edit under way is kept.
    if (m_dragMode == DragMode::Pending || m_dragMode == DragMode::RubberBand || m_dragMode == DragMode::LoopMark) {
        m_dragMode = DragMode::None;
        update();
    } else if (m_finger == Finger::Pressed) {
        sendMouse(QEvent::MouseButtonRelease, m_fingerPos, Qt::LeftButton);
    }
    m_fingerTimer->stop();
    m_finger = Finger::Done;
}

void PianoRollWidget::fingerTimeout() {
    if (m_finger == Finger::Waiting) {
        pressFinger();
        // The brushes and the knife have acted already: for them a finger that rests is only slow.
        if (m_tool == EditTool::Select || m_tool == EditTool::DrawNote || m_tool == EditTool::DrawPitch) {
            m_fingerTimer->start(kLongPressMs - kPressDelayMs);
        }
    } else if (m_finger == Finger::Pressed && !m_fingerMoved) {
        dropFinger();
        sendMouse(QEvent::MouseButtonPress, m_fingerPos, Qt::RightButton); // the menu runs in here
        sendMouse(QEvent::MouseButtonRelease, m_fingerPos, Qt::RightButton);
    }
}

void PianoRollWidget::pinch(const QPointF& centre, const QPointF& span) {
    const QPointF change = span - m_pinchStart;
    if (!m_pinchX && std::abs(change.x()) > kPinchStart) {
        m_pinchX = true;
        m_pinchSpan.setX(span.x()); // from here on, so the view does not jump
    }
    if (!m_pinchY && std::abs(change.y()) > kPinchStart) {
        m_pinchY = true;
        m_pinchSpan.setY(span.y());
    }
    if (m_pinchX && span.x() > kPinchSpan && m_pinchSpan.x() > kPinchSpan) {
        zoomHorizontallyAt(span.x() / m_pinchSpan.x(), m_touchLast.x());
    }
    if (m_pinchY && span.y() > kPinchSpan && m_pinchSpan.y() > kPinchSpan) {
        zoomVerticallyAt(std::log(span.y() / m_pinchSpan.y()) / std::log(1.12), m_touchLast.y());
    }
    m_pinchSpan = span;
    // The part of a pixel that is left stays for the next step: slow drags would lose it.
    const QPointF step = centre - m_touchLast;
    const QPoint whole(static_cast<int>(std::lround(step.x())), static_cast<int>(std::lround(step.y())));
    if (whole.x() != 0) m_hScroll->setValue(m_hScroll->value() - whole.x());
    if (whole.y() != 0) m_vScroll->setValue(m_vScroll->value() - whole.y());
    m_touchLast += whole;
}

bool PianoRollWidget::touch(QTouchEvent* event) {
    if (!event->pointingDevice() || event->pointingDevice()->type() != QInputDevice::DeviceType::TouchScreen) return false;
    if (!m_fingerTimer) {
        m_fingerTimer = new QTimer(this);
        m_fingerTimer->setSingleShot(true);
        connect(m_fingerTimer, &QTimer::timeout, this, &PianoRollWidget::fingerTimeout);
    }
    QList<QPointF> down;
    for (const QEventPoint& point : event->points()) {
        if (point.state() != QEventPoint::Released) down << point.position();
    }

    if (event->type() == QEvent::TouchBegin) {
        // The lyric editor and its list of aliases, over the grid, take their own touches.
        if (!down.isEmpty() && childAt(down.first().toPoint())) return false;
        if (m_finger == Finger::Pressed) dropFinger(); // the end of the last touch never came
        m_finger = Finger::None;
    }
    event->accept();
    if (event->type() == QEvent::TouchCancel) { // the system took the fingers (a call, a gesture of its own)
        dropFinger();
        m_finger = Finger::None;
        return true;
    }

    if (down.size() >= 2) {
        const QPointF centre = (down[0] + down[1]) / 2.0;
        const QPointF span(std::abs(down[0].x() - down[1].x()), std::abs(down[0].y() - down[1].y()));
        if (m_finger != Finger::Two) {
            dropFinger();
            m_finger = Finger::Two;
            m_pinchX = m_pinchY = false;
            m_pinchStart = m_pinchSpan = span;
            m_touchLast = centre;
        } else {
            pinch(centre, span);
        }
        return true;
    }
    if (m_finger == Finger::Two || m_finger == Finger::Done) { // what is left of a gesture does nothing
        if (down.isEmpty()) {
            m_finger = Finger::None;
            update(); // what waits for the fingers to leave (noteAtRest)
        }
        return true;
    }

    if (event->type() == QEvent::TouchBegin && down.size() == 1) {
        m_finger = Finger::Waiting;
        m_fingerMoved = false;
        m_fingerStart = m_fingerPos = down.first();
        m_fingerTimer->start(kPressDelayMs);
    } else if (down.size() == 1) {
        m_fingerPos = down.first();
        if (!m_fingerMoved && (m_fingerPos - m_fingerStart).manhattanLength() < kTapSlop) return true;
        m_fingerMoved = true;
        if (m_finger == Finger::Waiting) pressFinger();
        m_fingerTimer->stop();
        if (m_finger == Finger::Pressed) sendMouse(QEvent::MouseMove, m_fingerPos, Qt::LeftButton);
    } else {
        if (m_finger == Finger::Waiting) pressFinger();
        m_fingerTimer->stop();
        const bool pressed = m_finger == Finger::Pressed;
        m_finger = Finger::None; // before the release: it may open a menu, with touches of its own
        if (!m_fingerMoved) {
            m_lastTap.start();
            m_lastTapPos = m_fingerStart;
        }
        if (pressed) sendMouse(QEvent::MouseButtonRelease, m_fingerMoved ? m_fingerPos : m_fingerStart, Qt::LeftButton);
        // A tap off the notes leaves them; what is done in the lanes changes nothing here.
        if (m_fingerStart.y() < gridBottom()) m_fingerPicked = m_fingerMoved || hitTestNote(m_fingerStart.toPoint()) >= 0;
        update();
    }
    return true;
}

} // namespace utau::ui

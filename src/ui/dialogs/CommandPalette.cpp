// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/dialogs/CommandPalette.hpp"
#include "ui/app/AppStyle.hpp"
#include "ui/pianoroll/JunctionMarks.hpp"
#include "ui/app/Translator.hpp"

#include <QEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>

#include <algorithm>

namespace utau::ui {

namespace {

// Geometry of the mockup, from the panel's top left corner.
constexpr int kWidth = 640, kHeight = 474;
constexpr int kInputX = 46, kInputY = 11, kInputWidth = 536;
constexpr int kDividerY = 56;      ///< Under the search field
constexpr int kLabelBaseline = 75; ///< The first group's label
constexpr int kLabelGap = 11;      ///< From a group's label to its first row
constexpr int kLabelAfter = 21;    ///< From the last row of a group to the next label's baseline
constexpr int kFooterLineY = 440;
constexpr int kRowHeight = 36, kRowGap = 4, kRowDetailExtra = 14;
constexpr int kRowX = 8, kRowWidth = 624;
constexpr int kTextX = 20, kHintRight = 620;

int rowHeightOf(const QString& detail) { return detail.isEmpty() ? kRowHeight : kRowHeight + kRowDetailExtra; }

} // namespace

CommandPalette::CommandPalette(QWidget* parent) : QWidget(parent) {
    setFixedSize(kWidth, kHeight);
    hide();
    m_input = new QLineEdit(this);
    m_input->setObjectName("paletteInput");
    m_input->setFrame(false);
    m_input->setPlaceholderText(T("Search command"));
    m_input->setGeometry(kInputX, kInputY, kInputWidth, 30);
    m_input->setFont(uiFont(17));
    m_input->installEventFilter(this);
    connect(m_input, &QLineEdit::textEdited, this, [this]() { refilter(); });
    // A click anywhere else in the window closes it; the click still does what it does.
    if (parent) parent->installEventFilter(this);
}

void CommandPalette::setItems(std::vector<Item> items) {
    m_items = std::move(items);
    refilter();
}

void CommandPalette::open() {
    m_input->clear();
    refilter();
    if (parentWidget()) move((parentWidget()->width() - kWidth) / 2, 92);
    show();
    raise();
    m_input->setFocus(Qt::ShortcutFocusReason);
}

void CommandPalette::refilter() {
    const QString query = m_input->text().trimmed();
    std::vector<int> shown;
    for (int i = 0; i < static_cast<int>(m_items.size()); ++i) {
        const Item& item = m_items[static_cast<size_t>(i)];
        if (query.isEmpty() || item.title.contains(query, Qt::CaseInsensitive) ||
            item.detail.contains(query, Qt::CaseInsensitive)) shown.push_back(i);
    }
    // Groups stay together, in the order they were given.
    std::stable_sort(shown.begin(), shown.end(), [this](int a, int b) {
        return m_items[static_cast<size_t>(a)].rank < m_items[static_cast<size_t>(b)].rank;
    });
    m_rows.clear();
    QString lastGroup;
    for (int i : shown) {
        const Item& item = m_items[static_cast<size_t>(i)];
        Row row;
        row.item = i;
        if (item.group != lastGroup) row.label = item.group;
        lastGroup = item.group;
        m_rows.push_back(row);
    }
    m_current = 0;
    m_scroll = 0;
    layoutRows();
}

void CommandPalette::layoutRows() {
    int top = kLabelBaseline + kLabelGap;
    for (size_t i = 0; i < m_rows.size(); ++i) {
        Row& row = m_rows[i];
        // Between two rows: a gap, or a new group's label.
        if (i > 0 && !row.label.isEmpty()) top += kLabelAfter + kLabelGap;
        else if (i > 0) top += kRowGap;
        row.y = top;
        row.h = rowHeightOf(m_items[static_cast<size_t>(row.item)].detail);
        top += row.h;
    }
    update();
}

int CommandPalette::contentBottom() const {
    if (m_rows.empty()) return kLabelBaseline;
    return m_rows.back().y + m_rows.back().h;
}

void CommandPalette::scrollTo(int row) {
    if (row < 0 || row >= static_cast<int>(m_rows.size())) return;
    const Row& r = m_rows[static_cast<size_t>(row)];
    const int top = r.y - m_scroll, bottom = top + r.h;
    const int visibleTop = kDividerY + 1, visibleBottom = kFooterLineY - 6;
    if (top < visibleTop) m_scroll -= visibleTop - top;
    if (bottom > visibleBottom) m_scroll += bottom - visibleBottom;
    m_scroll = std::clamp(m_scroll, 0, maxScroll());
    update();
}

int CommandPalette::maxScroll() const {
    return std::max(0, contentBottom() + 8 - (kFooterLineY - 4));
}

void CommandPalette::activate(int row) {
    if (row < 0 || row >= static_cast<int>(m_rows.size())) return;
    const Item item = m_items[static_cast<size_t>(m_rows[static_cast<size_t>(row)].item)];
    hide();
    if (item.run) item.run();
}

int CommandPalette::rowAt(const QPoint& pos) const {
    for (int i = 0; i < static_cast<int>(m_rows.size()); ++i) {
        const Row& r = m_rows[static_cast<size_t>(i)];
        const int top = r.y - m_scroll;
        if (pos.y() >= top && pos.y() < top + r.h && pos.x() >= kRowX && pos.x() < kRowX + kRowWidth) return i;
    }
    return -1;
}

bool CommandPalette::eventFilter(QObject* watched, QEvent* event) {
    if (watched == parentWidget() && event->type() == QEvent::MouseButtonPress && isVisible()) {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        if (!geometry().contains(mouse->position().toPoint())) hide();
        return false;
    }
    if (watched == m_input && event->type() == QEvent::KeyPress) {
        auto* key = static_cast<QKeyEvent*>(event);
        const int count = static_cast<int>(m_rows.size());
        switch (key->key()) {
        case Qt::Key_Down:
            if (count) {
                m_current = (m_current + 1) % count;
                scrollTo(m_current);
            }
            return true;
        case Qt::Key_Up:
            if (count) {
                m_current = (m_current + count - 1) % count;
                scrollTo(m_current);
            }
            return true;
        case Qt::Key_Return:
        case Qt::Key_Enter:
            activate(m_current);
            return true;
        case Qt::Key_Escape:
            hide();
            return true;
        case Qt::Key_Tab:
            return true; // the options of a result come later
        default:
            break;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void CommandPalette::mousePressEvent(QMouseEvent* event) {
    const int row = rowAt(event->pos());
    if (row >= 0) activate(row);
    event->accept();
}

void CommandPalette::mouseMoveEvent(QMouseEvent* event) {
    const int row = rowAt(event->pos());
    if (row >= 0 && row != m_current) {
        m_current = row;
        update();
    }
}

void CommandPalette::wheelEvent(QWheelEvent* event) {
    m_scroll = std::clamp(m_scroll - event->angleDelta().y() / 2, 0, maxScroll());
    update();
}

void CommandPalette::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const Look& l = look();

    // The panel.
    p.setPen(QPen(l.edge, 1.0));
    p.setBrush(l.window);
    p.drawRoundedRect(QRectF(0.5, 0.5, width() - 1.0, height() - 1.0), 8, 8);

    // The search line: magnifier, the Esc key at the right.
    p.setPen(QPen(l.dim, 1.8));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(QPointF(kInputX - 20, 26), 6, 6);
    p.drawLine(QPointF(kInputX - 15.5, 30.5), QPointF(kInputX - 11, 35));
    const QRectF esc(kWidth - 48, 18, 32.7, 20);
    p.setPen(QPen(l.border, 1.0));
    p.setBrush(l.field);
    p.drawRoundedRect(esc, 3, 3);
    p.setPen(l.ink);
    p.setFont(uiFont(11, true));
    p.drawText(esc, Qt::AlignCenter, QStringLiteral("Esc"));
    p.setPen(QPen(l.line, 1.0));
    p.drawLine(QPointF(0, kDividerY + 0.5), QPointF(width(), kDividerY + 0.5));

    // The rows, clipped to the list.
    p.save();
    p.setClipRect(QRect(0, kDividerY + 1, width(), kFooterLineY - kDividerY - 1));
    for (int i = 0; i < static_cast<int>(m_rows.size()); ++i) {
        const Row& row = m_rows[static_cast<size_t>(i)];
        const Item& item = m_items[static_cast<size_t>(row.item)];
        const int top = row.y - m_scroll;
        if (!row.label.isEmpty()) {
            p.setFont(uiFont(11.5, true));
            p.setPen(l.dim);
            p.drawText(QPointF(kTextX, row.y - kLabelGap - m_scroll), row.label);
        }
        if (top + row.h < kDividerY || top > kFooterLineY) continue;

        const bool current = i == m_current;
        if (current) {
            p.setPen(Qt::NoPen);
            p.setBrush(l.tint);
            p.drawRoundedRect(QRectF(kRowX, top, kRowWidth, row.h), 5, 5);
        }
        const QColor ink = current ? l.onTint : l.ink;
        const QColor dim = current ? l.onTint : l.dim;
        const bool junction = item.group == QStringLiteral("Junctions");
        const bool hasDetail = !item.detail.isEmpty();
        const int titleBaseline = top + (hasDetail ? 16 : 23);
        int titleX = kTextX;
        if (junction) {
            // The diamond of a junction, as in the piano roll.
            const QPointF c(kTextX + 7, titleBaseline - 4.5);
            p.setPen(Qt::NoPen);
            p.setBrush(markColors(l.dark).review);
            p.drawPolygon(QPolygonF() << QPointF(c.x(), c.y() - 7) << QPointF(c.x() + 7, c.y())
                                      << QPointF(c.x(), c.y() + 7) << QPointF(c.x() - 7, c.y()));
            titleX += 22;
        }
        p.setFont(uiFont(13.5));
        p.setPen(ink);
        p.drawText(QPointF(titleX, titleBaseline), item.title);
        if (hasDetail) {
            p.setFont(uiFont(11));
            p.setPen(dim);
            p.drawText(QPointF(titleX, top + 30), item.detail);
        }
        if (!item.hint.isEmpty()) {
            p.setFont(uiFont(12));
            p.setPen(dim);
            p.drawText(QRectF(kHintRight - 240, top, 240, row.h), Qt::AlignRight | Qt::AlignVCenter, item.hint);
        }
    }
    p.restore();

    // The footer: how to use it, and how many there are.
    p.setPen(QPen(l.line, 1.0));
    p.drawLine(QPointF(0, kFooterLineY + 0.5), QPointF(width(), kFooterLineY + 0.5));
    p.setFont(uiFont(11.5));
    p.setPen(l.dim);
    p.drawText(QPointF(kTextX, height() - 16),
               T("↑ ↓ navigate") + QStringLiteral("   ") + T("Enter run") + QStringLiteral("   ") + T("Tab see options"));
    p.drawText(QRectF(kWidth - 260, height() - 30, 240, 20), Qt::AlignRight | Qt::AlignVCenter,
               T("%1 results").arg(m_rows.size()));
}

} // namespace utau::ui

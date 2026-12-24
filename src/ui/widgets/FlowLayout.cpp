// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/widgets/FlowLayout.hpp"

#include <QWidget>

#include <algorithm>

namespace utau::ui {

FlowLayout::FlowLayout(QWidget* parent, int spacing) : QLayout(parent), m_gap(spacing) {
    setContentsMargins(0, 0, 0, 0);
}

FlowLayout::~FlowLayout() {
    while (QLayoutItem* item = takeAt(0)) delete item;
}

void FlowLayout::addItem(QLayoutItem* item) { m_items.append(item); }

QLayoutItem* FlowLayout::takeAt(int index) {
    return index >= 0 && index < m_items.size() ? m_items.takeAt(index) : nullptr;
}

namespace {

/// The size a widget is drawn at. A layout item may be smaller: some styles leave room around a
/// button for its focus ring outside the item, which would make rows overlap.
QSize realSize(const QLayoutItem* item) {
    if (const QWidget* w = item->widget()) return w->sizeHint().expandedTo(w->minimumSize());
    return item->sizeHint();
}

} // namespace

QSize FlowLayout::minimumSize() const {
    // As narrow as its widest widget: everything else wraps.
    QSize size;
    for (const QLayoutItem* item : m_items) {
        // Never lower than its widgets: a squeezed row would cut them.
        size = size.expandedTo(item->minimumSize()).expandedTo(QSize(0, realSize(item).height()));
    }
    const QMargins m = contentsMargins();
    return size + QSize(m.left() + m.right(), m.top() + m.bottom());
}

QSize FlowLayout::sizeHint() const {
    // One row when there is room for it.
    int width = 0, height = 0;
    for (const QLayoutItem* item : m_items) {
        if (item->isEmpty()) continue;
        const QSize s = realSize(item);
        width += s.width() + (width > 0 ? m_gap : 0);
        height = std::max(height, s.height());
    }
    const QMargins m = contentsMargins();
    return {width + m.left() + m.right(), height + m.top() + m.bottom()};
}

void FlowLayout::setGeometry(const QRect& rect) {
    QLayout::setGeometry(rect);
    arrange(rect, true);
}

int FlowLayout::arrange(const QRect& rect, bool apply) const {
    const QRect area = rect.marginsRemoved(contentsMargins());
    int x = area.x(), y = area.y(), rowHeight = 0;
    // A row's items share its height, so a short widget sits in the middle of a tall row.
    QList<QPair<QLayoutItem*, QPoint>> row;
    const auto flush = [&]() {
        if (apply) {
            for (const auto& [item, at] : row) {
                const QSize s = realSize(item);
                const QRect r(QPoint(at.x(), at.y() + (rowHeight - s.height()) / 2), s);
                if (QWidget* w = item->widget()) w->setGeometry(r);
                else item->setGeometry(r);
            }
        }
        row.clear();
    };
    for (QLayoutItem* item : m_items) {
        if (item->isEmpty()) continue;
        const QSize s = realSize(item);
        if (x > area.x() && x + s.width() > area.right() + 1) {
            flush();
            x = area.x();
            y += rowHeight + m_gap;
            rowHeight = 0;
        }
        row.append({item, QPoint(x, y)});
        x += s.width() + m_gap;
        rowHeight = std::max(rowHeight, s.height());
    }
    flush();
    return y + rowHeight - rect.y() + contentsMargins().bottom();
}

} // namespace utau::ui

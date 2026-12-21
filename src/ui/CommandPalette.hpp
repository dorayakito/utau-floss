// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>
#include <QWidget>

#include <functional>
#include <vector>

class QLineEdit;

namespace utau::ui {

/// The command search (Ctrl+K): a panel over the window with the results in groups. Typing filters
/// them; the arrows choose, Enter runs, Esc closes.
class CommandPalette : public QWidget {
    Q_OBJECT
public:
    struct Item {
        QString group;  ///< The name of its group, as shown above its rows
        int rank = 0;   ///< Groups are listed in this order: commands 0, junctions 1, settings 2
        QString title;
        QString detail; ///< Second line, in the same row
        QString hint;   ///< At the right: a shortcut or a time
        std::function<void()> run;
    };

    explicit CommandPalette(QWidget* parent);

    /// Replaces the results. Call it again each time the menus or the analysis change.
    void setItems(std::vector<Item> items);
    /// Shows the panel, empty, and places it over the window.
    void open();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    struct Row {
        int item = -1;  ///< Index into m_items
        QString label;  ///< The group's name, on the first row of the group
        int y = 0, h = 0; ///< Top and height, from the top of the list (before scrolling)
    };
    void refilter();
    void layoutRows();
    int contentBottom() const;
    int maxScroll() const;
    void activate(int row);
    void scrollTo(int row);
    int rowAt(const QPoint& pos) const;

    QLineEdit* m_input = nullptr;
    std::vector<Item> m_items;
    std::vector<Row> m_rows;
    int m_current = 0;
    int m_scroll = 0;
};

} // namespace utau::ui

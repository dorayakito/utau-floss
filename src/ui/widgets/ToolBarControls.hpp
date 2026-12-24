// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Small controls of the main window, drawn as in the interface design.

#include <QAbstractButton>
#include <QComboBox>
#include <QLineEdit>
#include <QSplitter>
#include <QWidget>

#include <vector>

class QScrollArea;
class QStackedWidget;

namespace utau::ui {

/// Holds `content` at its full width and scrolls it sideways with a thin bar when the window is
/// narrower: wide rows (the toolbar, the lane bar) then never push the window wider than the screen.
QScrollArea* thinHorizontalScroll(QWidget* content, QWidget* parent);
/// Holds `content` at the full width it gets and scrolls it up and down with a thin bar when the
/// window is shorter: a tall page, even hidden in a stack, then never makes the window taller.
QScrollArea* thinVerticalScroll(QWidget* content, QWidget* parent);

/// 34 px key with a drawn icon.
class IconKey : public QAbstractButton {
public:
    enum class Icon { Play, Pause, Stop, Arrow, Pencil, PitchCurve, Eraser, Vibrato, Knife };
    /// `joined`: square corners, to sit side by side with others.
    IconKey(Icon icon, bool joined, QWidget* parent);
    void setIconKind(Icon icon);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    Icon m_icon;
    bool m_joined;
};

/// Combo box that shows only the first word of its text ("1/16" of "1/16 16th (120)").
class ShortCombo : public QComboBox {
public:
    using QComboBox::QComboBox;

protected:
    void paintEvent(QPaintEvent* event) override;
};

/// Search field with a magnifier, and its shortcut at the right while it is empty. It opens the
/// command search when clicked; it does not take text itself.
class SearchField : public QLineEdit {
    Q_OBJECT
public:
    explicit SearchField(QWidget* parent);
    /// Only the magnifier, for a toolbar with no room: the click still opens the command search.
    void setCompact(bool compact);
    bool compact() const { return m_compact; }

signals:
    void opened();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;

private:
    bool m_compact = false;
    QString m_placeholder;
};

/// Pages with the tabs of the right panel: a blue line over the current one, and a count in a badge.
/// Its width is set by the SideSplitter it sits in.
class SidePanel : public QWidget {
    Q_OBJECT
public:
    static constexpr int kWidth = 340, kMinWidth = 300, kTabHeight = 36, kArrowWidth = 16;

    explicit SidePanel(QWidget* parent);
    int addPage(QWidget* page, const QString& title);
    void setCurrent(int index);
    int current() const;
    void setBadge(int index, int count); ///< 0 = none

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    struct Tab { QString title; int badge = 0; };
    /// Tab rectangles at the current scroll; tabs past the edges are clipped and the bar scrolls.
    std::vector<QRectF> tabRects() const;
    std::vector<QRectF> layoutTabs() const; ///< Tab rectangles with no scroll
    double maxScroll() const;
    void scrollTabs(double by);
    std::vector<Tab> m_tabs;
    QStackedWidget* m_pages = nullptr;
    double m_scroll = 0.0;

protected:
    void resizeEvent(QResizeEvent* event) override;
};

/// The editor and the side panel, with a handle between them to drag. The panel keeps the share of the
/// window it was given, so it grows and shrinks with the window; the share is kept between sessions.
class SideSplitter : public QSplitter {
    Q_OBJECT
public:
    SideSplitter(QWidget* editor, SidePanel* side, QWidget* parent);

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    void applyShare();
    double m_share; ///< Side panel width / splitter width
    bool m_applying = false;
};

} // namespace utau::ui

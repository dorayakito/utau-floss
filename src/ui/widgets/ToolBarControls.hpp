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
    enum class Icon { Play, Pause, Stop, Arrow, Pencil, PitchCurve, Eraser, Vibrato, Knife, Undo, Redo, Loop, Metronome, Follow };
    /// `joined`: square corners, to sit side by side with others.
    IconKey(Icon icon, bool joined, QWidget* parent);
    void setIconKind(Icon icon);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    Icon m_icon;
    bool m_joined;
};

/// The drawing of an edit tool as a mouse cursor.
QCursor iconCursor(IconKey::Icon icon);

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
    static constexpr int kWidth = 340, kMinWidth = 320, kTabHeight = 36;

    explicit SidePanel(QWidget* parent);
    int addPage(QWidget* page, const QString& title);
    void setCurrent(int index);
    int current() const;
    void setBadge(int index, int count); ///< 0 = none

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;

private:
    struct Tab { QString title; int badge = 0; };
    /// Tabs that do not fit side by side go to further rows.
    std::vector<QRectF> tabRects() const;
    int barHeight() const;
    void updateTabRows(); ///< Moves the pages below the rows of tabs
    std::vector<Tab> m_tabs;
    QStackedWidget* m_pages = nullptr;

protected:
    void resizeEvent(QResizeEvent* event) override;
};

/// The editor and the side panel, with a handle between them to drag. The panel keeps the share of the
/// window it was given, so it grows and shrinks with the window; the share is kept between sessions.
class SideSplitter : public QSplitter {
    Q_OBJECT
public:
    SideSplitter(QWidget* editor, SidePanel* side, QWidget* parent);
    /// The panel under the editor, as a sheet that a finger pulls by its handle (a phone held upright).
    /// It has a share of its own, of the height.
    void setStacked(bool stacked);

protected:
    void resizeEvent(QResizeEvent* event) override;
    QSplitterHandle* createHandle() override;

private:
    void applyShare();
    bool stacked() const { return orientation() == Qt::Vertical; }
    double m_share; ///< Side panel width / splitter width
    double m_stackedShare; ///< Side panel height / splitter height, when stacked
    bool m_applying = false;
};

} // namespace utau::ui

// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QAction>
#include <QList>
#include <QPair>
#include <QPointer>
#include <QWidget>

class QFrame;
class QLabel;
class QMenu;
class QScrollArea;
class QToolButton;

namespace utau::ui {

/// A menu on a phone, in rows the size of a finger: over the left of the window (the program's), or from
/// its bottom (what is asked of a note or a layer, which stays in sight). A submenu takes the place of the
/// one it is in, and Back returns to it. It deletes itself when it closes. One is open at a time.
class PhoneMenu : public QWidget {
    Q_OBJECT
public:
    /// Covers `window` and shows the actions of `root`, which stays the caller's.
    enum class Side { Left, Bottom };
    /// Without a `title`, the name of its first section is it.
    PhoneMenu(QMenu* root, const QString& title, QWidget* window, Side side = Side::Left);
    ~PhoneMenu() override;

    static PhoneMenu* current(); ///< The one that is open, if any

    /// What was chosen is left in chosen() for the caller to run, rather than run when it closes.
    void keepChoice() { m_keepChoice = true; }
    QAction* chosen() const { return m_chosen; }

    void back(); ///< To the menu this one is in; closes the first
    void dismiss();

signals:
    void closed();

protected:
    void keyPressEvent(QKeyEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    struct Level {
        QPointer<QMenu> menu;
        QString title;
        int scrolled = 0; ///< Where it was when a submenu took its place
    };
    void enter(QMenu* menu, const QString& title);
    void fill(); ///< The rows of the last level
    void place();
    void returnWidgets(); ///< The sliders and knobs of a menu, back to it

    QList<Level> m_levels;
    QList<QPair<QPointer<QWidget>, QPointer<QWidget>>> m_borrowed; ///< A widget, and the menu it is of
    Side m_side;
    bool m_keepChoice = false;
    bool m_pressed = false;
    QPointer<QAction> m_chosen;
    QWidget* m_bar = nullptr;
    QFrame* m_panel = nullptr;
    QToolButton* m_back = nullptr;
    QLabel* m_title = nullptr;
    QScrollArea* m_scroll = nullptr;
};

/// QMenu::exec, which on a phone shows the menu from the bottom of the window `from` is in.
QAction* execMenu(QMenu& menu, const QPoint& globalPos, QWidget* from, const QString& title = {});

} // namespace utau::ui

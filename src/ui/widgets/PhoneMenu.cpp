// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/widgets/PhoneMenu.hpp"

#include "ui/app/AppStyle.hpp"
#include "ui/app/PhoneSupport.hpp"
#include "ui/app/Translator.hpp"

#include <QAbstractButton>
#include <QAbstractSlider>
#include <QAction>
#include <QApplication>
#include <QEvent>
#include <QEventLoop>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QScrollPrepareEvent>
#include <QSlider>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidgetAction>

#include <algorithm>
#include <utility>

namespace utau::ui {

namespace {

constexpr int kRow = 48;
constexpr int kSide = 16;
constexpr int kMark = 32; ///< The column of the check marks
constexpr int kArrow = 24;

/// The name without what is for a keyboard: the underlined letter and the shortcut.
QString plainName(QString text) {
    text = text.section(QLatin1Char('\t'), 0, 0);
    text.replace(QStringLiteral("&&"), QStringLiteral("\x01")).remove(QLatin1Char('&')).replace(QLatin1Char('\x01'), QLatin1Char('&'));
    static const QRegularExpression keys(QStringLiteral("\\s*\\((?:(?:Ctrl|Shift|Alt)\\+)*[A-Z]\\)$"));
    return text.remove(keys);
}

QPointer<PhoneMenu> g_open;

class MenuRow final : public QAbstractButton {
public:
    MenuRow(const QAction& action, bool marks, QWidget* parent)
        : QAbstractButton(parent), m_submenu(action.menu() != nullptr), m_marks(marks) {
        setObjectName(QStringLiteral("phoneMenuRow"));
        setText(plainName(action.text()));
        setCheckable(action.isCheckable());
        setChecked(action.isChecked());
        setEnabled(action.isEnabled());
        setFont(uiFont(15));
        setFocusPolicy(Qt::NoFocus);
        QSizePolicy policy(QSizePolicy::Ignored, QSizePolicy::Minimum);
        policy.setHeightForWidth(true);
        setSizePolicy(policy);
    }
    QSize sizeHint() const override { return {200, kRow}; }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override {
        const QRect room(0, 0, textRoom(width).width(), 1000);
        return std::max(kRow, fontMetrics().boundingRect(room, Qt::TextWordWrap, text()).height() + 20);
    }

protected:
    void nextCheckState() override {} // the action decides
    void paintEvent(QPaintEvent*) override {
        const Look& l = look();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        if (isDown()) p.fillRect(rect(), l.tint);
        const QColor ink = palette().color(isEnabled() ? QPalette::Active : QPalette::Disabled, QPalette::WindowText);
        if (isChecked()) {
            p.setPen(QPen(l.onTint, 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            const double x = kSide, y = height() / 2.0;
            p.drawPolyline(QPolygonF{{x + 1, y}, {x + 6, y + 5}, {x + 16, y - 6}});
        }
        p.setPen(ink);
        p.drawText(textRoom(width()), Qt::AlignVCenter | Qt::TextWordWrap, text());
        if (m_submenu) {
            p.setPen(QPen(l.dim, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            const double x = width() - kSide - 6, y = height() / 2.0;
            p.drawPolyline(QPolygonF{{x, y - 5}, {x + 5, y}, {x, y + 5}});
        }
    }

private:
    QRect textRoom(int width) const {
        const int left = kSide + (m_marks ? kMark : 0);
        return {left, 0, std::max(40, width - left - kSide - (m_submenu ? kArrow : 0)), height()};
    }
    bool m_submenu, m_marks;
};

} // namespace

PhoneMenu* PhoneMenu::current() { return g_open && g_open->isVisible() ? g_open : nullptr; }

PhoneMenu::PhoneMenu(QMenu* root, const QString& title, QWidget* window, Side side) : QWidget(window), m_side(side) {
    if (PhoneMenu* other = current()) other->dismiss();
    g_open = this;
    const Look& l = look();
    setAttribute(Qt::WA_NoSystemBackground);
    m_panel = new QFrame(this);
    m_panel->setObjectName(QStringLiteral("phoneMenu"));
    m_panel->setStyleSheet(QStringLiteral("QFrame#phoneMenu { background: %1; border: none; border-%3: 1px solid %2; }")
                               .arg(l.window.name(), l.border.name(), side == Side::Left ? QStringLiteral("right") : QStringLiteral("top")));
    auto* column = new QVBoxLayout(m_panel);
    column->setContentsMargins(0, side == Side::Left ? 0 : 1, side == Side::Left ? 1 : 0, 0);
    column->setSpacing(0);
    auto* bar = m_bar = new QWidget(m_panel);
    bar->setFixedHeight(52);
    auto* row = new QHBoxLayout(bar);
    row->setContentsMargins(4, 4, kSide, 4);
    row->setSpacing(4);
    m_back = new QToolButton(bar);
    m_back->setText(QStringLiteral("‹"));
    m_back->setAccessibleName(T("Back"));
    m_back->setFocusPolicy(Qt::NoFocus);
    m_back->setFixedSize(44, 44);
    m_back->setStyleSheet(QStringLiteral("QToolButton { border: none; background: transparent; font-size: 28px; color: %1; }").arg(l.ink.name()));
    connect(m_back, &QToolButton::clicked, this, &PhoneMenu::back);
    m_title = new QLabel(bar);
    m_title->setFont(uiFont(16, true));
    m_title->setTextFormat(Qt::PlainText);
    row->addWidget(m_back);
    row->addWidget(m_title, 1);
    column->addWidget(bar);
    m_scroll = new QScrollArea(m_panel);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setWidgetResizable(true);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scrollWithFinger(m_scroll);
    m_scroll->viewport()->installEventFilter(this);
    column->addWidget(m_scroll, 1);

    window->installEventFilter(this);
    qApp->installEventFilter(this);
    enter(root, title);
    place();
    show();
    raise();
    setFocus(); // the keys are not for what is behind; and the keyboard on the screen goes
}

void PhoneMenu::enter(QMenu* menu, const QString& title) {
    if (!m_levels.isEmpty()) m_levels.last().scrolled = m_scroll->verticalScrollBar()->value();
    m_levels.append({menu, title, 0});
    emit menu->aboutToShow(); // some fill themselves, or set their marks, only now
    fill();
}

void PhoneMenu::fill() {
    Level& level = m_levels.last();
    returnWidgets(); // before the page they are in goes
    // The row that was tapped is among the old ones, and still handling its click.
    if (QWidget* old = m_scroll->takeWidget()) {
        old->hide();
        old->deleteLater();
    }
    auto* page = new QWidget;
    page->setObjectName(QStringLiteral("phoneMenuPage"));
    auto* column = new QVBoxLayout(page);
    column->setContentsMargins(0, 0, 0, 8);
    column->setSpacing(0);
    QList<QAction*> actions;
    if (level.menu) actions = level.menu->actions();
    actions.removeIf([](const QAction* a) { return !a->isVisible(); });
    const bool marks = std::any_of(actions.begin(), actions.end(), [](const QAction* a) { return a->isCheckable(); });
    bool lineDue = false;
    for (QAction* action : actions) {
        if (action->isSeparator() && !action->text().isEmpty()) { // the name of a section
            if (level.title.isEmpty() && column->count() == 0) {
                level.title = action->text();
                continue;
            }
            auto* name = new QLabel(action->text(), page);
            name->setTextFormat(Qt::PlainText);
            name->setObjectName(QStringLiteral("dim"));
            name->setContentsMargins(kSide, 14, kSide, 4);
            name->setWordWrap(true);
            column->addWidget(name);
            lineDue = false;
            continue;
        }
        if (action->isSeparator()) { // none at the ends, nor two together
            lineDue = column->count() > 0;
            continue;
        }
        if (lineDue) {
            auto* line = new QWidget(page);
            line->setFixedHeight(1);
            line->setAttribute(Qt::WA_StyledBackground);
            line->setStyleSheet(QStringLiteral("background: %1;").arg(look().line.name()));
            column->addWidget(line);
            lineDue = false;
        }
        if (auto* own = qobject_cast<QWidgetAction*>(action)) { // a slider, or knobs
            if (QWidget* w = own->defaultWidget()) {
                m_borrowed.emplaceBack(w, w->parentWidget());
                for (QSlider* slider : w->findChildren<QSlider*>()) slider->setMinimumHeight(40);
                column->addWidget(w);
                w->show();
            }
            continue;
        }
        auto* row = new MenuRow(*action, marks, page);
        column->addWidget(row);
        connect(row, &QAbstractButton::clicked, this, [this, action = QPointer<QAction>(action)]() {
            if (!action) return;
            if (QMenu* menu = action->menu()) {
                enter(menu, plainName(action->text()));
                return;
            }
            if (m_keepChoice) m_chosen = action;
            dismiss();
            if (m_keepChoice) return;
            // Later: it may open a window, and this click would only end with it.
            QTimer::singleShot(0, action, [action]() { action->trigger(); });
        });
    }
    column->addStretch(1);
    m_scroll->setWidget(page);
    m_scroll->viewport()->setAutoFillBackground(false);
    page->setAutoFillBackground(false);
    page->show();
    page->layout()->activate();
    m_back->setVisible(m_levels.size() > 1);
    m_title->setIndent(m_levels.size() > 1 ? 4 : kSide - 4);
    m_title->setText(level.title);
    m_bar->setVisible(m_levels.size() > 1 || !level.title.isEmpty());
    place();
    m_panel->layout()->activate();
    m_scroll->verticalScrollBar()->setValue(level.scrolled);
}

void PhoneMenu::returnWidgets() {
    for (const auto& [widget, menu] : m_borrowed) {
        if (!widget || !menu) continue;
        widget->hide();
        widget->setParent(menu);
    }
    m_borrowed.clear();
}

PhoneMenu::~PhoneMenu() { returnWidgets(); }

void PhoneMenu::back() {
    if (m_levels.size() < 2) {
        dismiss();
        return;
    }
    if (m_levels.last().menu) emit m_levels.last().menu->aboutToHide();
    m_levels.removeLast();
    fill();
}

void PhoneMenu::dismiss() {
    if (isHidden()) return;
    hide();
    returnWidgets();
    for (auto level = m_levels.rbegin(); level != m_levels.rend(); ++level) {
        if (level->menu) emit level->menu->aboutToHide();
    }
    emit closed();
    deleteLater();
}

void PhoneMenu::place() {
    setGeometry(parentWidget()->rect());
    if (m_side == Side::Left) {
        m_panel->setGeometry(0, 0, std::min(340, width() * 6 / 7), height());
        return;
    }
    const int across = std::min(width(), 480);
    int tall = m_bar->isHidden() ? 8 : m_bar->height();
    if (const QWidget* page = m_scroll->widget()) {
        QLayout* rows = page->layout();
        tall += (rows->hasHeightForWidth() ? rows->totalHeightForWidth(across) : rows->totalSizeHint().height()) + 1;
    }
    tall = std::min(tall, height() * (height() > width() ? 7 : 9) / 10); // what it is about shows over it
    m_panel->setGeometry((width() - across) / 2, height() - tall, across, tall);
}

void PhoneMenu::paintEvent(QPaintEvent*) {
    QPainter(this).fillRect(rect(), QColor(0, 0, 0, 110)); // what is behind waits
}

void PhoneMenu::mousePressEvent(QMouseEvent* event) {
    m_pressed = true; // here: the finger that opened the menu may still be down
    event->accept();
}

void PhoneMenu::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape) back();
    event->accept();
}

void PhoneMenu::mouseReleaseEvent(QMouseEvent* event) {
    event->accept();
    if (std::exchange(m_pressed, false) && !m_panel->geometry().contains(event->position().toPoint())) dismiss();
}

bool PhoneMenu::eventFilter(QObject* watched, QEvent* event) {
    if (watched == parentWidget() && event->type() == QEvent::Resize) place(); // the phone was turned
    // The shortcuts wait too: they would change what the menu is about.
    if (event->type() == QEvent::Shortcut && isVisible()) return true;
    if (event->type() == QEvent::ScrollPrepare && watched == m_scroll->viewport() && m_scroll->widget()) {
        // A finger on a knob turns it, and does not scroll the menu.
        const auto* scroll = static_cast<QScrollPrepareEvent*>(event);
        const QWidget* page = m_scroll->widget();
        if (qobject_cast<QAbstractSlider*>(page->childAt(page->mapFrom(m_scroll->viewport(), scroll->startPos().toPoint())))) {
            event->ignore();
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

QAction* execMenu(QMenu& menu, const QPoint& globalPos, QWidget* from, const QString& title) {
    if (!phoneUi()) return menu.exec(globalPos);
    QPointer<PhoneMenu> panel = new PhoneMenu(&menu, title, from->window(), PhoneMenu::Side::Bottom);
    panel->keepChoice();
    QEventLoop loop;
    QObject::connect(panel, &PhoneMenu::closed, &loop, &QEventLoop::quit);
    QObject::connect(panel, &QObject::destroyed, &loop, &QEventLoop::quit); // its window closed
    loop.exec();
    QPointer<QAction> chosen = panel ? panel->chosen() : nullptr;
    delete panel;
    if (chosen) chosen->trigger();
    return chosen;
}

} // namespace utau::ui

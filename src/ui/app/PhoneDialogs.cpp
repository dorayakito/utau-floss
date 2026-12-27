// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/app/PhoneDialogs.hpp"

#include "ui/app/AppStyle.hpp"
#include "ui/app/PhoneSupport.hpp"
#include "ui/app/Translator.hpp"
#include "ui/widgets/FlowLayout.hpp"

#include <QAbstractItemView>
#include <QAbstractSpinBox>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSlider>
#include <QSplitter>
#include <QTabBar>
#include <QTabWidget>
#include <QTableWidget>
#include <QTextEdit>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <map>
#include <vector>

namespace utau::ui {

namespace {

constexpr int kTouch = 42;        ///< Height of what a finger presses
constexpr int kMargin = 12;
constexpr int kBar = 6;           ///< Width of a scroll bar: it only shows where one is, the finger drags the contents
constexpr const char* kLaidOut = "utauPhoneLaidOut";
constexpr const char* kFull = "utauPhoneFull";

/// The lines of `text`, none wider than `width`: buttons and check boxes do not wrap by themselves.
QString wrapped(const QString& text, const QFontMetrics& metrics, int width) {
    QStringList lines;
    for (const QString& part : text.split(QLatin1Char('\n'))) {
        QString line;
        for (const QString& word : part.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
            const QString longer = line.isEmpty() ? word : line + QLatin1Char(' ') + word;
            if (!line.isEmpty() && metrics.horizontalAdvance(longer) > width) {
                lines << line;
                line = word;
            } else {
                line = longer;
            }
        }
        lines << line;
    }
    return lines.join(QLatin1Char('\n'));
}

int widestLine(const QString& text, const QFontMetrics& metrics) {
    int widest = 0;
    for (const QString& line : text.split(QLatin1Char('\n'))) widest = std::max(widest, metrics.horizontalAdvance(line));
    return widest;
}

bool isText(const QWidget* w) {
    const auto* label = qobject_cast<const QLabel*>(w);
    return label && label->pixmap().isNull() && !label->text().isEmpty();
}

/// Has things of its own inside: it wants a line for itself.
bool isContainer(const QWidget* w) {
    return qobject_cast<const QGroupBox*>(w) || qobject_cast<const QAbstractScrollArea*>(w) || qobject_cast<const QTabWidget*>(w) ||
           qobject_cast<const QSplitter*>(w);
}

/// The width an item is comfortable with, not the least it can be squeezed to.
int comfortable(QLayoutItem* item, int width) {
    if (item->spacerItem() || item->isEmpty()) return 0;
    if (QLayout* inner = item->layout()) return inner->minimumSize().width();
    const QWidget* w = item->widget();
    if (isContainer(w)) return width;
    if (isText(w)) return std::min(w->sizeHint().width(), width / 2);
    if (qobject_cast<const QComboBox*>(w)) return std::clamp(w->sizeHint().width(), 90, 200);
    if (qobject_cast<const QLineEdit*>(w)) return std::max(130, w->minimumWidth());
    if (qobject_cast<const QSlider*>(w)) return 90;
    return std::clamp(w->sizeHint().width(), w->minimumWidth(), std::max(w->minimumWidth(), w->maximumWidth()));
}

bool isButton(const QWidget* w) { return qobject_cast<const QPushButton*>(w) || qobject_cast<const QToolButton*>(w); }

void removeSpacers(QBoxLayout* box) {
    for (int i = box->count() - 1; i >= 0; --i) {
        if (box->itemAt(i)->spacerItem()) delete box->takeAt(i);
        else box->setStretch(i, 0);
    }
}

/// One under the other, but `run` buttons or more in a row stay side by side, as many to a line as fit.
void stack(QBoxLayout* box, int run) {
    QList<QLayoutItem*> items;
    while (QLayoutItem* item = box->takeAt(0)) items << item;
    box->setDirection(QBoxLayout::TopToBottom);
    for (int i = 0; i < items.size();) {
        int end = i;
        while (end < items.size() && isButton(items[end]->widget())) ++end;
        if (end - i < run) {
            box->addItem(items[i++]);
            continue;
        }
        auto* flow = new FlowLayout(nullptr, 6);
        for (; i < end; ++i) flow->addItem(items[i]);
        box->addLayout(flow);
    }
}

/// A column of short buttons: a line or two of them does.
bool wastesHeight(QBoxLayout* box, int width) {
    int run = 0;
    for (int i = 0; i < box->count(); ++i) {
        const QWidget* w = box->itemAt(i)->widget();
        const bool isShort = isButton(w) && w->objectName() != QLatin1String("phoneSection") && w->sizeHint().width() < width / 2;
        run = isShort ? run + 1 : 0;
        if (run >= 3) return true;
    }
    return false;
}

void reflow(QLayout* layout, int width);

void reflowRow(QBoxLayout* box, int width) {
    int wanted = 0, shown = 0;
    for (int i = 0; i < box->count(); ++i) {
        const int w = comfortable(box->itemAt(i), width);
        if (w <= 0) continue;
        wanted += w;
        ++shown;
    }
    wanted += std::max(0, shown - 1) * std::max(0, box->spacing());
    if (shown < 2 || wanted <= width) return;
    removeSpacers(box);
    stack(box, 2);
}

void reflowGrid(QGridLayout* grid, int width) {
    struct Cell { QLayoutItem* item; int row, column; };
    std::vector<Cell> cells;
    std::map<int, int> columns;
    for (int i = 0; i < grid->count(); ++i) {
        int row = 0, column = 0, rows = 0, across = 0;
        grid->getItemPosition(i, &row, &column, &rows, &across);
        cells.push_back({grid->itemAt(i), row, column});
        if (across == 1) columns[column] = std::max(columns[column], comfortable(grid->itemAt(i), width));
    }
    int wanted = std::max(0, static_cast<int>(columns.size()) - 1) * std::max(0, grid->horizontalSpacing());
    for (const auto& [column, w] : columns) wanted += w;
    if (wanted <= width) return;
    std::stable_sort(cells.begin(), cells.end(), [](const Cell& a, const Cell& b) {
        return a.row != b.row ? a.row < b.row : a.column < b.column;
    });
    const int oldColumns = grid->columnCount();
    while (grid->takeAt(0)) {}
    for (int c = 0; c < oldColumns; ++c) {
        grid->setColumnStretch(c, c == 0 ? 1 : 0);
        grid->setColumnMinimumWidth(c, 0);
    }
    int line = 0;
    for (const Cell& cell : cells) {
        if (cell.item->spacerItem()) delete cell.item;
        else grid->addItem(cell.item, line++, 0, 1, oldColumns);
    }
}

void reflow(QWidget* widget, int width);

void reflow(QLayout* layout, int width) {
    for (int i = 0; i < layout->count(); ++i) {
        if (QLayout* inner = layout->itemAt(i)->layout()) {
            const QMargins m = inner->contentsMargins();
            reflow(inner, width - m.left() - m.right());
        }
    }
    if (auto* form = qobject_cast<QFormLayout*>(layout)) {
        // The name of a field over it: side by side, both are cut.
        form->setRowWrapPolicy(QFormLayout::WrapAllRows);
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        form->setVerticalSpacing(std::max(8, form->verticalSpacing()));
        for (int r = 0; r < form->rowCount(); ++r) {
            QLayoutItem* name = form->itemAt(r, QFormLayout::LabelRole);
            auto* label = name ? qobject_cast<QLabel*>(name->widget()) : nullptr;
            if (label && label->text().isEmpty()) label->hide();
        }
    } else if (auto* grid = qobject_cast<QGridLayout*>(layout)) {
        reflowGrid(grid, width);
    } else if (auto* box = qobject_cast<QBoxLayout*>(layout)) {
        if (box->direction() == QBoxLayout::LeftToRight || box->direction() == QBoxLayout::RightToLeft) reflowRow(box, width);
        else if (wastesHeight(box, width)) stack(box, 3);
        bool joined = false; // the parts of a segmented control touch
        for (int i = 0; i < box->count(); ++i) {
            const QWidget* w = box->itemAt(i)->widget();
            joined = joined || (w && w->objectName().startsWith(QLatin1String("segment")));
        }
        if (!joined) box->setSpacing(std::max(6, box->spacing()));
    }
    layout->invalidate();
}

/// An area that scrolls inside one that scrolls is a trap for a finger: its contents take its place.
QWidget* openArea(QScrollArea* area) {
    QWidget* parent = area->parentWidget();
    QWidget* inner = area->widget();
    if (!inner || !parent || !parent->layout()) return area;
    const bool hidden = inner->isHidden();
    area->takeWidget();
    QLayoutItem* old = parent->layout()->replaceWidget(area, inner);
    if (!old) {
        area->setWidget(inner);
        return area;
    }
    delete old;
    inner->setAutoFillBackground(false);
    if (inner->layout()) {
        const QMargins m = inner->layout()->contentsMargins();
        inner->layout()->setContentsMargins(0, m.top(), 0, m.bottom());
    }
    area->hide(); // it stays, for whoever keeps a pointer to it
    inner->setVisible(!hidden);
    return inner;
}

void thinBar(QAbstractScrollArea* area) {
    area->verticalScrollBar()->setStyleSheet(
        QStringLiteral("QScrollBar:vertical { width: %1px; margin: 0; border: none; background: transparent; }"
                       "QScrollBar::handle:vertical { background: %2; border-radius: 2px; min-height: 32px; margin: 0 1px; }"
                       "QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }"
                       "QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }")
            .arg(kBar)
            .arg(look().border.name()));
}

void growForFinger(QWidget* w, int height) {
    if (w->maximumHeight() < height) w->setMaximumHeight(height);
    w->setMinimumHeight(std::max(w->minimumHeight(), height));
}

void reflow(QWidget* widget, int width) {
    widget->ensurePolished();
    if (widget->minimumWidth() > width) {
        if (widget->maximumWidth() < QWIDGETSIZE_MAX) widget->setMaximumWidth(QWIDGETSIZE_MAX);
        widget->setMinimumWidth(0);
    }
    if (auto* label = qobject_cast<QLabel*>(widget)) {
        label->setWordWrap(label->wordWrap()); // a label remembers the size it had with its old minimum
        if (isText(label) && label->sizeHint().width() > width * 2 / 5) label->setWordWrap(true);
        return;
    }
    if (auto* button = qobject_cast<QAbstractButton*>(widget)) {
        const bool check = qobject_cast<QCheckBox*>(button) || qobject_cast<QRadioButton*>(button);
        if (!check && !qobject_cast<QPushButton*>(button) && !qobject_cast<QToolButton*>(button)) return; // it draws itself
        const int room = width - (check ? 34 : 44);
        if (widestLine(button->text(), button->fontMetrics()) > room) {
            button->setText(wrapped(button->text(), button->fontMetrics(), room));
        }
        growForFinger(button, check ? 38 : kTouch);
        return;
    }
    if (auto* combo = qobject_cast<QComboBox*>(widget)) {
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        combo->setMinimumContentsLength(6);
        growForFinger(combo, kTouch);
        return;
    }
    if (qobject_cast<QLineEdit*>(widget) || qobject_cast<QAbstractSpinBox*>(widget)) {
        growForFinger(widget, kTouch);
        return;
    }
    if (qobject_cast<QSlider*>(widget)) {
        if (static_cast<QSlider*>(widget)->orientation() == Qt::Horizontal) growForFinger(widget, 36);
        return;
    }
    if (qobject_cast<QDialogButtonBox*>(widget)) {
        for (QPushButton* b : widget->findChildren<QPushButton*>()) growForFinger(b, kTouch);
        return;
    }
    if (qobject_cast<QAbstractItemView*>(widget) || qobject_cast<QPlainTextEdit*>(widget) || qobject_cast<QTextEdit*>(widget)) {
        thinBar(static_cast<QAbstractScrollArea*>(widget));
        widget->setMaximumWidth(QWIDGETSIZE_MAX); // a list beside something: now it has the line
        widget->setMinimumWidth(0);
        if (widget->maximumHeight() > 200) widget->setMinimumHeight(std::max(170, widget->minimumHeight()));
        if (auto* list = qobject_cast<QListWidget*>(widget); list && list->viewMode() == QListView::ListMode) {
            list->setStyleSheet(QStringLiteral("QListWidget::item { min-height: 36px; padding-left: 6px; }"));
        } else if (auto* table = qobject_cast<QTableWidget*>(widget); table && table->columnCount() > 3) {
            table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents); // the finger drags it sideways
        }
        return;
    }
    if (auto* splitter = qobject_cast<QSplitter*>(widget)) splitter->setOrientation(Qt::Vertical);

    int inside = width;
    if (widget->layout()) {
        const QMargins m = widget->layout()->contentsMargins() + widget->contentsMargins();
        inside -= m.left() + m.right();
    }
    const QObjectList children = widget->children(); // a copy: opening an area adds to the list
    for (QObject* child : children) {
        auto* w = qobject_cast<QWidget*>(child);
        if (!w || w->isWindow()) continue;
        if (auto* area = qobject_cast<QScrollArea*>(w)) {
            if (area->isHidden() && !area->widget()) continue; // opened before
            w = openArea(area);
            if (w == area && area->widget()) {
                reflow(area->widget(), inside);
                continue;
            }
        }
        reflow(w, inside);
    }
    if (widget->layout()) {
        reflow(widget->layout(), inside);
        // Rows of a FlowLayout: the layouts around it ask for one height only.
        if (dynamic_cast<FlowLayout*>(widget->layout())) widget->setMinimumHeight(widget->layout()->heightForWidth(inside));
        widget->layout()->activate();
    }
    widget->updateGeometry(); // what it needs was measured before its parts changed
}

/// Whether something in it is worth all the height there is: a list or a text.
bool wantsHeight(const QWidget* page) {
    for (const auto* view : page->findChildren<QAbstractScrollArea*>()) {
        if (!qobject_cast<const QScrollArea*>(view) && !view->isHidden() && view->maximumHeight() == QWIDGETSIZE_MAX &&
            !qobject_cast<const QComboBox*>(view->parentWidget()) && !view->window()->windowFlags().testFlag(Qt::Popup)) return true;
    }
    return false;
}

/// What layOutForPhone builds around the contents of a dialog.
class PhoneFrame final : public QObject {
public:
    PhoneFrame(QDialog* dialog, const QSize& screen) : QObject(dialog), m_dialog(dialog), m_width(screen.width() - 2 * kMargin) {
        QLayout* contents = dialog->layout();
        contents->setSizeConstraint(QLayout::SetDefaultConstraint); // QInputDialog's holds it to one size
        dialog->setMinimumSize(0, 0);
        dialog->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
        QWidget* footer = takeFooter(contents);

        m_page = new QWidget;
        m_page->setLayout(contents); // takes it, and the widgets in it, off the dialog
        contents->setContentsMargins(kMargin, 8, kMargin, 12);
        m_scroll = new QScrollArea(dialog);
        m_scroll->setFrameShape(QFrame::NoFrame);
        m_scroll->setWidgetResizable(true);
        m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        m_scroll->setWidget(m_page);
        thinBar(m_scroll);
        scrollWithFinger(m_scroll);

        auto* outer = new QVBoxLayout(dialog);
        outer->setContentsMargins(0, 0, 0, 0);
        outer->setSpacing(0);
        outer->addWidget(makeHeader());
        // What the window is about stays in sight while its controls scroll.
        m_middle = new QBoxLayout(QBoxLayout::TopToBottom);
        m_middle->setSpacing(0);
        outer->addLayout(m_middle, 1);
        for (QWidget* w : m_page->findChildren<QWidget*>()) {
            if (!w->property("utauPhonePinned").toBool()) continue;
            if (!m_pinned) {
                m_pinned = new QWidget(dialog);
                auto* column = new QVBoxLayout(m_pinned);
                column->setContentsMargins(0, 0, 0, 0);
                column->setSpacing(0);
                m_middle->addWidget(m_pinned);
            }
            w->setParent(m_pinned); // which takes it out of its layout
            m_pinned->layout()->addWidget(w);
            w->show();
            reflow(w, screen.width());
            if (w->sizePolicy().verticalPolicy() == QSizePolicy::Expanding) m_picture = w;
        }
        m_middle->addWidget(m_scroll, 1);
        turn(screen);
        if (footer) outer->addWidget(footer);

        for (QTabWidget* tabs : m_page->findChildren<QTabWidget*>()) {
            if (tabs->count() >= 3 && tabs->parentWidget() == m_page) {
                makeSections(tabs);
                break;
            }
        }
        reflow(m_page, screen.width() - kBar);
        if (auto* column = qobject_cast<QBoxLayout*>(contents); column && !m_tabs && !wantsHeight(m_page)) column->addStretch(1);
        m_page->show();

        // A short one is a card over what it is about, not a whole screen for one field.
        contents->activate();
        const int needed = kHeader + (footer ? footer->sizeHint().height() : 0) +
                           (contents->hasHeightForWidth() ? contents->totalHeightForWidth(screen.width() - 24) : contents->sizeHint().height());
        const bool full = m_tabs || wantsHeight(m_page) || needed > screen.height() * 3 / 5;
        dialog->setProperty(kFull, full);
        m_back->setVisible(full);
        if (!full) dialog->resize(screen.width() - 24, needed + 4);
    }

    /// The phone was turned: what stays in sight goes over the controls, or beside them.
    void turn(const QSize& screen) {
        if (!m_pinned) return;
        const bool wide = screen.width() > screen.height();
        m_middle->setDirection(wide ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom);
        m_pinned->setMinimumWidth(wide ? screen.width() * 2 / 5 : 0);
        m_pinned->setMaximumWidth(wide ? screen.width() * 2 / 5 : QWIDGETSIZE_MAX);
        if (!m_picture) return;
        m_picture->setMinimumHeight(wide ? 0 : screen.height() * 3 / 10);
        m_picture->setMaximumHeight(wide ? QWIDGETSIZE_MAX : screen.height() * 3 / 10);
    }

    bool back() {
        if (!m_tabs || m_list->isVisibleTo(m_page) || !m_fromList) return false;
        showList();
        return true;
    }

private:
    static constexpr int kHeader = 52;

    QWidget* makeHeader() {
        auto* bar = new QWidget(m_dialog);
        bar->setFixedHeight(kHeader);
        auto* row = new QHBoxLayout(bar);
        row->setContentsMargins(4, 4, 12, 4);
        row->setSpacing(4);
        m_back = new QToolButton(bar);
        m_back->setText(QStringLiteral("‹"));
        m_back->setAccessibleName(T("Back"));
        m_back->setToolTip(T("Back"));
        m_back->setFocusPolicy(Qt::NoFocus);
        m_back->setFixedSize(44, 44);
        m_back->setStyleSheet(QStringLiteral("QToolButton { border: none; background: transparent; font-size: 28px; color: %1; }")
                                  .arg(look().ink.name()));
        connect(m_back, &QToolButton::clicked, this, [this]() {
            if (!back()) m_dialog->reject();
        });
        m_title = new QLabel(bar);
        m_title->setFont(uiFont(16, true));
        m_title->setTextFormat(Qt::PlainText);
        row->addWidget(m_back);
        row->addWidget(m_title, 1);
        row->setContentsMargins(4, 4, 12, 4);
        connect(m_dialog, &QWidget::windowTitleChanged, this, [this]() { showTitle(); });
        showTitle();
        return bar;
    }

    void showTitle() {
        QString title = m_dialog->windowTitle();
        title.remove(QStringLiteral(" - UTAU FLOSS"));
        if (m_tabs && !m_list->isVisibleTo(m_page)) title = m_tabs->tabText(m_tabs->currentIndex()).remove(QLatin1Char('&'));
        const int room = m_width - 44;
        m_title->setText(QFontMetrics(m_title->font()).elidedText(title, Qt::ElideRight, room));
        m_title->setIndent(8);
    }

    /// The last row of the window, if it holds its buttons: it stays in sight while the rest scrolls.
    QWidget* takeFooter(QLayout* contents) {
        for (QDialogButtonBox* set : m_dialog->findChildren<QDialogButtonBox*>()) {
            if (set->isHidden()) continue;
            auto* footer = new QWidget(m_dialog);
            auto* column = new QVBoxLayout(footer);
            column->setContentsMargins(kMargin, 8, kMargin, 10);
            column->addWidget(set); // out of the layout it was in
            m_buttons = set;
            set->installEventFilter(this);
            spreadButtons();
            return footer;
        }
        auto* box = qobject_cast<QBoxLayout*>(contents);
        if (!box || box->count() < 2) return nullptr;
        QLayoutItem* last = box->itemAt(box->count() - 1);
        QList<QPushButton*> buttons;
        QList<QWidget*> others;
        if (QLayout* row = last->layout(); row && qobject_cast<QHBoxLayout*>(row)) {
            for (int i = 0; i < row->count(); ++i) {
                QWidget* w = row->itemAt(i)->widget();
                if (row->itemAt(i)->layout()) return nullptr;
                if (auto* b = qobject_cast<QPushButton*>(w)) buttons << b;
                else if (w && !qobject_cast<QLabel*>(w)) return nullptr;
                else if (w) others << w;
            }
        }
        if (buttons.isEmpty()) return nullptr;

        auto* footer = new QWidget(m_dialog);
        auto* column = new QVBoxLayout(footer);
        column->setContentsMargins(kMargin, 8, kMargin, 10);
        column->setSpacing(6);
        for (QWidget* w : others) {
            if (auto* label = qobject_cast<QLabel*>(w)) label->setWordWrap(true);
            column->addWidget(w);
        }
        // The one that finishes, last: under the right thumb.
        std::stable_partition(buttons.begin(), buttons.end(), [](QPushButton* b) { return !b->isDefault(); });
        int wanted = 0;
        for (QPushButton* b : buttons) {
            b->ensurePolished();
            wanted = std::max(wanted, b->sizeHint().width());
        }
        const int across = std::clamp((m_width + 8) / std::max(1, wanted + 8), 1, 4);
        QHBoxLayout* row = nullptr;
        for (int i = 0; i < buttons.size(); ++i) {
            if (i % across == 0) {
                row = new QHBoxLayout;
                row->setSpacing(8);
                column->addLayout(row);
            }
            buttons[i]->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            growForFinger(buttons[i], 44);
            row->addWidget(buttons[i], 1);
        }
        return footer;
    }

    /// The buttons of a QDialogButtonBox, across the whole width. It lays them out again, in its own way,
    /// whenever the style changes.
    void spreadButtons() {
        auto* row = qobject_cast<QBoxLayout*>(m_buttons->layout());
        if (!row) return;
        int wanted = 0;
        for (QPushButton* b : m_buttons->findChildren<QPushButton*>()) {
            b->ensurePolished();
            b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            growForFinger(b, 44);
            if (!b->isHidden()) wanted += b->sizeHint().width() + 8;
        }
        if (wanted > m_width + 8 && m_buttons->orientation() == Qt::Horizontal) {
            m_buttons->setOrientation(Qt::Vertical);
            spreadButtons();
            return;
        }
        for (int i = row->count() - 1; i >= 0; --i) {
            if (row->itemAt(i)->spacerItem()) delete row->takeAt(i);
        }
        row->setSpacing(8);
    }

    bool eventFilter(QObject* watched, QEvent* event) override {
        if (watched == m_buttons && (event->type() == QEvent::StyleChange || event->type() == QEvent::Show)) {
            QTimer::singleShot(0, this, [this]() { spreadButtons(); });
        }
        return QObject::eventFilter(watched, event);
    }

    /// Tabs do not fit side by side: their names go in a list, and each opens over it.
    void makeSections(QTabWidget* tabs) {
        m_tabs = tabs;
        auto* layout = qobject_cast<QBoxLayout*>(m_page->layout());
        if (!layout) {
            m_tabs = nullptr;
            return;
        }
        const int at = layout->indexOf(tabs);
        m_list = new QWidget(m_page);
        auto* column = new QVBoxLayout(m_list);
        column->setContentsMargins(0, 0, 0, 0);
        column->setSpacing(8);
        const int current = tabs->currentIndex();
        const Look& l = look();
        {
            // The pages come out of the tab widget, which measures itself by the tallest of them. It stays,
            // hidden, for whoever listens to it or turns its pages.
            const QSignalBlocker quiet(tabs);
            for (int i = 0; i < tabs->count(); ++i) {
                const QString name = tabs->tabText(i);
                QWidget* page = tabs->widget(i);
                tabs->removeTab(i);
                tabs->insertTab(i, new QWidget, name);
                if (auto* area = qobject_cast<QScrollArea*>(page); area && area->widget()) { // the window scrolls it now
                    page = area->takeWidget();
                    page->setAutoFillBackground(false);
                    area->setParent(m_page);
                    area->hide();
                }
                page->setParent(m_page);
                page->hide();
                m_pages << page;
                auto* key = new QPushButton(name, m_list);
                key->setObjectName(QStringLiteral("phoneSection"));
                auto* arrow = new QLabel(QStringLiteral("›"), key);
                arrow->setAttribute(Qt::WA_TransparentForMouseEvents);
                auto* inside = new QHBoxLayout(key);
                inside->setContentsMargins(0, 0, 16, 0);
                inside->addWidget(arrow, 0, Qt::AlignRight | Qt::AlignVCenter);
                key->setAutoDefault(false);
                key->setMinimumHeight(52);
                key->setStyleSheet(QStringLiteral("QPushButton { text-align: left; padding: 0 16px; font-size: 15px; background: %1; color: %2;"
                                                  " border: 1px solid %3; border-radius: 8px; } QPushButton:pressed { background: %4; }")
                                       .arg(l.control.name(), l.ink.name(), l.border.name(), l.tint.name()));
                connect(key, &QPushButton::clicked, this, [this, i]() {
                    m_fromList = true;
                    if (m_tabs->currentIndex() == i) openSection(i);
                    else m_tabs->setCurrentIndex(i); // openSection follows
                });
                column->addWidget(key);
            }
            tabs->setCurrentIndex(current);
        }
        tabs->hide();
        layout->insertWidget(at, m_list);
        for (int i = 0; i < m_pages.size(); ++i) {
            if (m_pages[i]->layout()) m_pages[i]->layout()->setContentsMargins(0, 0, 0, 0);
            layout->insertWidget(at + 1 + i, m_pages[i]);
        }
        layout->addStretch(1);
        m_fill = layout->count() - 1;
        connect(tabs, &QTabWidget::currentChanged, this, [this](int i) { openSection(i); });
        if (current > 0) openSection(current); // asked for before the window opened
    }

    void openSection(int index) {
        if (index < 0 || index >= m_pages.size()) return;
        if (m_list->isVisibleTo(m_page)) {
            m_beside.clear();
            for (int i = 0; i < m_page->layout()->count(); ++i) {
                QWidget* w = m_page->layout()->itemAt(i)->widget();
                if (w && w != m_list && !m_pages.contains(w) && w->isVisibleTo(m_page)) m_beside << w;
            }
            for (QWidget* w : m_beside) w->hide();
            m_list->hide();
        }
        for (int i = 0; i < m_pages.size(); ++i) m_pages[i]->setVisible(i == index);
        reflow(m_pages[index], m_width - kBar); // it may have made new controls since
        auto* layout = static_cast<QBoxLayout*>(m_page->layout());
        const bool tall = wantsHeight(m_pages[index]);
        layout->setStretch(m_fill, tall ? 0 : 1);
        layout->setStretchFactor(m_pages[index], tall ? 1 : 0);
        m_scroll->verticalScrollBar()->setValue(0);
        showTitle();
    }

    void showList() {
        for (QWidget* page : m_pages) page->hide();
        for (QWidget* w : m_beside) w->show();
        m_list->show();
        static_cast<QBoxLayout*>(m_page->layout())->setStretch(m_fill, 1);
        m_scroll->verticalScrollBar()->setValue(0);
        showTitle();
    }

    QDialog* m_dialog;
    int m_width;
    QDialogButtonBox* m_buttons = nullptr;
    QBoxLayout* m_middle = nullptr;
    QWidget* m_pinned = nullptr;   ///< What stays in sight while the rest scrolls
    QWidget* m_picture = nullptr;  ///< The part of it that takes the room there is
    QWidget* m_page = nullptr;
    QScrollArea* m_scroll = nullptr;
    QToolButton* m_back = nullptr;
    QLabel* m_title = nullptr;
    QTabWidget* m_tabs = nullptr;
    QWidget* m_list = nullptr;
    QList<QWidget*> m_pages;
    QList<QWidget*> m_beside;  ///< What the window shows with the list, and hides with a section
    int m_fill = 0;            ///< Where the stretch after the sections is
    bool m_fromList = false;   ///< The section was chosen here: Back returns to the list
};

PhoneFrame* frameOf(QDialog* dialog) {
    for (QObject* child : dialog->children()) {
        if (auto* frame = dynamic_cast<PhoneFrame*>(child)) return frame;
    }
    return nullptr;
}

} // namespace

bool layOutForPhone(QDialog* dialog, const QSize& screen) {
    if (dialog->property(kLaidOut).toBool()) {
        if (PhoneFrame* frame = frameOf(dialog)) frame->turn(screen);
        return true;
    }
    dialog->sizeHint(); // some of Qt's own make their layout when first asked for a size
    if (!dialog->layout()) return false;
    dialog->setProperty(kLaidOut, true);
    new PhoneFrame(dialog, screen);
    return true;
}

bool phoneDialogBack(QDialog* dialog) {
    PhoneFrame* frame = frameOf(dialog);
    return frame && frame->back();
}

bool fillsPhoneScreen(const QDialog* dialog) { return dialog->property(kFull).toBool(); }

} // namespace utau::ui

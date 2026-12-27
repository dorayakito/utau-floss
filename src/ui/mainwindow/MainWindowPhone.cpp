// SPDX-License-Identifier: GPL-3.0-or-later
// The touch layout for phones (Android). The desktop window keeps its menu bar and toolbar; on a phone
// they give way to large keys: the menu and playback at the top, the edit tools and the modes at the
// bottom, under the thumb, and the side panel hidden until asked for. The parameter lanes are tabs, one
// open at a time (MainWindowLanes.cpp). Everything the keys do is an existing action, so the two layouts
// never disagree.
#include "ui/mainwindow/MainWindow.hpp"
#include "ui/widgets/JunctionBalloon.hpp"
#include "ui/widgets/MetalToolBar.hpp"
#include "ui/widgets/NoteActionBar.hpp"
#include "ui/widgets/PhoneMenu.hpp"
#include "ui/widgets/ToolBarControls.hpp"
#include "ui/app/AppStyle.hpp"
#include "ui/app/PhoneSupport.hpp"
#include "ui/app/Translator.hpp"
#include "ui/pianoroll/PianoRollWidget.hpp"
#include "ui/pianoroll/MinimapWidget.hpp"

#include <QAction>
#include <QApplication>
#include <QFrame>
#include <QResizeEvent>
#include <algorithm>
#include <QCoreApplication>
#if defined(Q_OS_ANDROID)
#include <QJniObject>
#include <QtCore/qnativeinterface.h>
#endif
#include <QButtonGroup>
#include <QComboBox>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPixmap>
#include <QIcon>
#include <QInputMethod>
#include <QMenu>
#include <QMenuBar>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

namespace utau::ui {

namespace {
constexpr int kPhoneBarHeight = 52;  ///< Touch keys need room: a finger covers about 8 mm
constexpr int kPhoneKeyHeight = 40;
constexpr int kPhoneModesHeight = 44;

QToolButton* phoneTextKey(const QString& text, const QString& tip, QWidget* parent) {
    auto* key = new QToolButton(parent);
    key->setText(text);
    key->setToolTip(tip);
    key->setFocusPolicy(Qt::NoFocus);
    key->setMinimumSize(44, kPhoneKeyHeight);
    key->setAutoRaise(false);
    key->setMinimumWidth(key->fontMetrics().horizontalAdvance(text) + 48); // the words are never cut short
    // The same look as the icon keys: a blue frame and tint when checked.
    const Look& l = look();
    key->setStyleSheet(QStringLiteral(
        "QToolButton { background: %1; color: %2; border: 1px solid %3; border-radius: 4px; padding: 0 10px; }"
        "QToolButton:hover { background: %4; }"
        "QToolButton:checked { background: %5; color: %6; border: 2px solid %7; }")
        .arg(l.control.name(), l.ink.name(), l.border.name(), l.hover.name(), l.tint.name(), l.onTint.name(), l.accent.name()));
    return key;
}
} // namespace

bool MainWindow::phoneLayout() {
    return phoneUi();
}

void MainWindow::useDisplayCutout() {
#if defined(Q_OS_ANDROID)
    // Lets the window draw into the camera cut-out on the short edge, instead of leaving a black strip
    // beside it (WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES = 1). Views may only
    // be touched by the Android UI thread, which is not the thread the Qt program runs on.
    QNativeInterface::QAndroidApplication::runOnAndroidMainThread([]() {
        QJniObject activity = QNativeInterface::QAndroidApplication::context();
        if (!activity.isValid()) return;
        QJniObject window = activity.callObjectMethod("getWindow", "()Landroid/view/Window;");
        if (!window.isValid()) return;
        QJniObject attrs = window.callObjectMethod("getAttributes", "()Landroid/view/WindowManager$LayoutParams;");
        if (!attrs.isValid()) return;
        attrs.setField<jint>("layoutInDisplayCutoutMode", 1);
        window.callMethod<void>("setAttributes", "(Landroid/view/WindowManager$LayoutParams;)V", attrs.object());
        // The content view keeps out of the cut-out by default; the Qt surface fills it instead.
        QJniObject decor = window.callObjectMethod("getDecorView", "()Landroid/view/View;");
        QJniObject content = decor.callObjectMethod("findViewById", "(I)Landroid/view/View;", jint(0x01020002)); // android.R.id.content
        if (content.isValid()) {
            content.callMethod<void>("setFitsSystemWindows", "(Z)V", jboolean(false));
            content.callMethod<void>("setPadding", "(IIII)V", jint(0), jint(0), jint(0), jint(0));
        }
    });
#endif
}

void MainWindow::setupPhoneChrome() {
    useDisplayCutout();
    installPhoneSupport(*qApp, [this]() { phoneBack(); });
    // Android may end a program that is out of sight without asking: the recovery copy is written before.
    connect(qApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        if (state == Qt::ApplicationSuspended || state == Qt::ApplicationHidden) onAutosave();
    });
    // The menus stay in the menu bar object (their actions and shortcuts live there); the bar is not shown.
    menuBar()->hide();
    m_toolBar->hide();
    m_toolScroll->hide();
    m_minimap->hide();
    m_sidePanel->hide();
    statusBar()->hide();

    m_phoneTop = makePhoneBar();
    m_phoneTools = makePhoneBar();
    auto* content = new QWidget(this); // the keys' first parent; arrangePhoneKeys moves them to their bar
    content->hide();
    QList<QWidget*>&row1 = m_phoneTopKeys, &tools = m_phoneToolKeys;

    // Menu: every menu of the menu bar, in one panel.
    auto* menuKey = new QToolButton(content);
    // Three bars, drawn: the font of some phones has no glyph for the usual menu sign.
    QPixmap bars(48, 48);
    bars.fill(Qt::transparent);
    {
        QPainter painter(&bars);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(menuKey->palette().buttonText().color(), 4.5, Qt::SolidLine, Qt::RoundCap));
        for (int y : {13, 24, 35}) painter.drawLine(QPointF(11, y), QPointF(37, y));
    }
    menuKey->setIcon(QIcon(bars));
    menuKey->setIconSize(QSize(26, 26));
    menuKey->setToolTip(T("Menu"));
    menuKey->setFocusPolicy(Qt::NoFocus);
    menuKey->setMinimumSize(kPhoneKeyHeight, kPhoneKeyHeight);
    auto* menu = new QMenu(menuKey);
    for (QAction* action : menuBar()->actions()) {
        if (action->menu()) menu->addMenu(action->menu());
    }
    m_phoneTop->addAction(menu->menuAction()); // the shortcuts of a hidden menu bar are off: this keeps them
    connect(menuKey, &QToolButton::clicked, this, [this, menu]() {
        if (!PhoneMenu::current()) new PhoneMenu(menu, T("Menu"), this); // deletes itself
    });
    row1.append(menuKey);

    // Playback and history.
    auto* playKey = new IconKey(IconKey::Icon::Play, false, content);
    playKey->setFixedSize(52, kPhoneKeyHeight);
    playKey->setToolTip(T("Play / Pause"));
    connect(playKey, &QAbstractButton::clicked, this, &MainWindow::onPlayPressed);
    row1.append(playKey);

    auto* stopKey = new IconKey(IconKey::Icon::Stop, false, content);
    stopKey->setFixedSize(52, kPhoneKeyHeight);
    stopKey->setToolTip(T("Stop"));
    connect(stopKey, &QAbstractButton::clicked, this, &MainWindow::onStop);
    row1.append(stopKey);

    auto* undoKey = new IconKey(IconKey::Icon::Undo, false, content);
    undoKey->setFixedSize(46, kPhoneKeyHeight);
    undoKey->setToolTip(T("Undo"));
    connect(undoKey, &QAbstractButton::clicked, this, &MainWindow::onUndo);
    row1.append(undoKey);
    auto* redoKey = new IconKey(IconKey::Icon::Redo, false, content);
    redoKey->setFixedSize(46, kPhoneKeyHeight);
    redoKey->setToolTip(T("Redo"));
    connect(redoKey, &QAbstractButton::clicked, this, &MainWindow::onRedo);
    row1.append(redoKey);

    // The edit tools: the same six as the desktop toolbar, in the same order as m_toolCombo.
    auto* toolGroup = new QButtonGroup(content);
    const IconKey::Icon toolIcons[] = {IconKey::Icon::Arrow, IconKey::Icon::Pencil, IconKey::Icon::PitchCurve,
                                       IconKey::Icon::Eraser, IconKey::Icon::Vibrato, IconKey::Icon::Knife};
    for (int i = 0; i < 6; ++i) {
        auto* key = new IconKey(toolIcons[i], true, content);
        key->setFixedSize(46, kPhoneKeyHeight);
        key->setCheckable(true);
        key->setToolTip(m_toolCombo->itemText(i));
        toolGroup->addButton(key, i);
        tools.append(key);
        connect(key, &QAbstractButton::clicked, this, [this, i]() { m_toolCombo->setCurrentIndex(i); });
    }
    connect(m_toolCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [toolGroup](int idx) {
        if (auto* b = toolGroup->button(idx)) b->setChecked(true);
    });
    if (auto* b = toolGroup->button(m_toolCombo->currentIndex())) b->setChecked(true);

    // What is edited: Notes, Pitch, Transitions, Voice. Follows the desktop mode strip.
    m_phoneModes = new QWidget(m_editorPage);
    m_phoneModes->setFixedHeight(kPhoneModesHeight);
    auto* modeRow = new QHBoxLayout(m_phoneModes);
    modeRow->setContentsMargins(6, 2, 6, 4);
    modeRow->setSpacing(4);
    auto* modeGroup = new QButtonGroup(m_phoneModes);
    const QString modeNames[] = {T("Notes"), QStringLiteral("Pitch"), T("Transitions"), T("Voice")};
    for (int i = 0; i < 4; ++i) {
        auto* key = phoneTextKey(modeNames[i], modeNames[i], m_phoneModes);
        key->setCheckable(true);
        key->setMinimumSize(key->fontMetrics().horizontalAdvance(modeNames[i]) + 12, 36);
        key->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        modeGroup->addButton(key, i);
        connect(key, &QAbstractButton::clicked, this, [this, i]() { chooseMode(i); });
        modeRow->addWidget(key, 1);
    }
    connect(m_modeGroup, &QButtonGroup::idToggled, this, [this, modeGroup](int id, bool on) {
        if (!on) return;
        if (auto* b = modeGroup->button(id)) b->setChecked(true);
        updatePhoneLayout();
    });
    if (auto* b = modeGroup->button(m_editMode)) b->setChecked(true);

    // The resampler list, in Voice (the toolbar is hidden on the phone). It opens inside the window, with
    // rows as tall as a finger.
    m_phoneResampler = phoneTextKey(T("Resampler"), T("Choose the resampler that renders the notes"), content);
    connect(m_phoneResampler, &QAbstractButton::clicked, this, [this]() { showPhoneResamplers(m_phoneResampler); });

    // The side panel (note properties) on demand.
    m_phoneProps = new QToolButton(content);
    m_phoneProps->setIcon(slidersIcon(m_phoneProps->palette().buttonText().color()));
    m_phoneProps->setIconSize(QSize(26, 26));
    m_phoneProps->setToolTip(T("Show or hide the note properties"));
    m_phoneProps->setAccessibleName(T("Properties"));
    m_phoneProps->setFocusPolicy(Qt::NoFocus);
    m_phoneProps->setFixedSize(46, kPhoneKeyHeight);
    m_phoneProps->setCheckable(true);
    connect(m_phoneProps, &QAbstractButton::toggled, this, [this](bool on) {
        m_sidePanel->setVisible(on);
        updatePhoneLayout();
        QTimer::singleShot(0, m_pianoRoll, [this]() { m_pianoRoll->revealSelected(); }); // once it has its new size
    });
    row1.append(m_phoneProps);

    if (auto* layout = qobject_cast<QVBoxLayout*>(m_editorPage->layout())) {
        layout->insertWidget(0, m_phoneTop);
        layout->addWidget(m_phoneTools);
        layout->addWidget(m_phoneModes);
    }
    // The lane tabs share their row with the modes when the phone is on its side.
    QWidget* laneTabs = m_phoneLaneTabs = m_laneBar->parentWidget()->parentWidget(); // the scroll area around the bar
    if (auto* area = qobject_cast<QScrollArea*>(laneTabs)) area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff); // a finger drags them
    if (auto* column = qobject_cast<QVBoxLayout*>(laneTabs->parentWidget()->layout())) {
        column->removeWidget(laneTabs);
        m_phoneLaneRow = new QHBoxLayout;
        m_phoneLaneRow->setContentsMargins(0, 0, 0, 0);
        m_phoneLaneRow->setSpacing(0);
        m_phoneLaneRow->addWidget(m_phoneResampler);
        m_phoneLaneRow->addWidget(laneTabs, 1);
        column->addLayout(m_phoneLaneRow);
    }

    // The status bar's messages, over the notes for as long as it keeps them.
    m_phoneToast = new QLabel(this);
    m_phoneToast->setObjectName(QStringLiteral("phoneToast"));
    m_phoneToast->setWordWrap(true);
    m_phoneToast->setAlignment(Qt::AlignCenter);
    m_phoneToast->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_phoneToast->setStyleSheet(QStringLiteral(
        "QLabel#phoneToast { background: %1; color: %2; border-radius: 8px; padding: 8px 12px; }")
        .arg(look().ink.name(), look().control.name()));
    m_phoneToast->hide();
    auto* toastTimer = new QTimer(this);
    toastTimer->setSingleShot(true);
    toastTimer->setInterval(3000);
    connect(toastTimer, &QTimer::timeout, m_phoneToast, &QWidget::hide);
    connect(statusBar(), &QStatusBar::messageChanged, this, [this, toastTimer](const QString& text) {
        m_phoneToast->setVisible(!text.isEmpty() && m_startupFinished);
        if (text.isEmpty()) return;
        m_phoneToast->setText(text);
        placePhoneToast();
        toastTimer->start();
    });
    connect(m_tabs, &QTabWidget::currentChanged, this, &MainWindow::updatePhoneLayout);
    connect(QGuiApplication::inputMethod(), &QInputMethod::keyboardRectangleChanged, this, &MainWindow::updatePhoneLayout);
    connect(QGuiApplication::inputMethod(), &QInputMethod::visibleChanged, this, &MainWindow::updatePhoneLayout);
    setupNoteActions();
    updatePhoneLayout();
}

void MainWindow::setupNoteActions() {
    m_noteActions = new NoteActionBar(m_pianoRoll);
    connect(m_noteActions, &NoteActionBar::lyricClicked, this, [this]() { m_pianoRoll->editLyric(m_pianoRoll->selectedNoteId()); });
    connect(m_noteActions, &NoteActionBar::duplicateClicked, m_pianoRoll, &PianoRollWidget::duplicateSelected);
    connect(m_noteActions, &NoteActionBar::deleteClicked, m_pianoRoll, &PianoRollWidget::deleteSelectedNote);
    connect(m_noteActions, &NoteActionBar::propertiesClicked, this, [this]() {
        m_sidePanel->setCurrent(0); // the note's page
        m_phoneProps->setChecked(true);
    });
    connect(m_pianoRoll, &PianoRollWidget::viewPainted, this, &MainWindow::placeNoteActions);
}

void MainWindow::placeNoteActions() {
    // Not now: this is called in the middle of a repaint.
    QTimer::singleShot(0, m_noteActions, [this]() {
        QRect note, grid;
        // In Pitch the points to drag are where the bar would be.
        const bool balloon = m_balloon && m_balloon->isVisible(); // it is there too, in Transitions
        bool show = m_editMode != 1 && !balloon && m_pianoRoll->noteAtRest(note, grid);
        if (show) {
            m_noteActions->setKeys(m_pianoRoll->selectedNoteIds().size() > 1, !m_phoneProps->isChecked());
            const QRect place(NoteActionBar::placeFor(note, grid, m_noteActions->size()), m_noteActions->size());
            show = !place.intersects(note); // a low grid has no room for both, and the note comes first
            m_noteActions->move(place.topLeft());
        }
        if (show != m_noteActions->isVisible()) m_noteActions->setVisible(show);
    });
}

void MainWindow::placePhoneToast() {
    const int room = width() - 32;
    m_phoneToast->setFixedWidth(std::min(room, m_phoneToast->fontMetrics().horizontalAdvance(m_phoneToast->text()) + 32));
    m_phoneToast->setFixedHeight(m_phoneToast->heightForWidth(m_phoneToast->width()));
    m_phoneToast->move((width() - m_phoneToast->width()) / 2, kPhoneBarHeight + 40); // clear of the keys and the lanes
    m_phoneToast->raise();
}

QScrollArea* MainWindow::makePhoneBar() {
    // No scroll bar: the finger flicks the keys along, and a bar would take a row of the little screen.
    auto* scroll = new QScrollArea(m_editorPage);
    scroll->setObjectName(QStringLiteral("phoneBar"));
    scroll->setWidget(new QWidget(scroll));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->viewport()->setAutoFillBackground(false);
    scrollWithFinger(scroll);
    scroll->setFixedHeight(kPhoneBarHeight);
    return scroll;
}

void MainWindow::arrangePhoneKeys(QScrollArea* scroll, const QList<QWidget*>& keys, bool spread) {
    // The keys move to the bar's row; the old row's layout goes with its items.
    QWidget* bar = scroll->widget();
    delete bar->layout();
    auto* row = new QHBoxLayout(bar);
    row->setContentsMargins(6, 6, 6, 6);
    row->setSpacing(6);
    for (QWidget* key : keys) {
        if (row->count() > 0 && (spread || key == keys.last())) row->addStretch(1);
        key->setParent(bar);
        row->addWidget(key);
        key->show();
    }
}

void MainWindow::phoneBack() {
    if (m_phoneResamplerPanel && m_phoneResamplerPanel->isVisible()) {
        m_phoneResamplerPanel->hide();
    } else if (m_pages->currentWidget() == m_editorPage && m_phoneProps && m_phoneProps->isChecked()) {
        m_phoneProps->setChecked(false);
    } else if (m_pages->currentWidget() == m_editorPage && m_tabs->currentIndex() != 0) {
        showPage(0);
    } else {
        moveToBackground(); // the project stays open, as it was
    }
}

void MainWindow::updatePhoneLayout() {
    if (!m_phoneTop || !m_phoneLaneRow) return;
    const bool portrait = height() > width();
    const bool sheet = portrait && !m_sidePanel->isHidden();
    const bool turned = static_cast<int>(portrait) != m_phonePortrait;
    if (static_cast<int>(portrait) != m_phonePortrait) {
        m_phonePortrait = portrait;
        if (portrait) {
            arrangePhoneKeys(m_phoneTop, m_phoneTopKeys, false);
            arrangePhoneKeys(m_phoneTools, m_phoneToolKeys, true);
            m_editorPage->layout()->addWidget(m_phoneModes);
        } else {
            QList<QWidget*> all = m_phoneTopKeys;
            all.append(m_phoneToolKeys);
            all.move(m_phoneTopKeys.size() - 1, all.size() - 1); // the side panel's key stays at the end
            arrangePhoneKeys(m_phoneTop, all, false);
            m_phoneLaneRow->insertWidget(0, m_phoneModes);
        }
    }
    // Upright, the note properties are a sheet under the notes; on its side there is room beside them.
    m_sideSplitter->setStacked(portrait);
    if (sheet != m_phoneSheet) {
        m_phoneSheet = sheet;
        showLanes();
    }
    if (turned) QTimer::singleShot(0, m_pianoRoll, [this]() { m_pianoRoll->revealSelected(); });
    // While typing, the keyboard takes the place of the keys at the bottom.
    const bool typing = QGuiApplication::inputMethod()->isVisible();
    const bool notes = m_tabs->currentIndex() == 0;
    m_phoneTools->setVisible(portrait && !typing);
    m_phoneModes->setVisible(!typing);
    m_phoneLaneTabs->setVisible(notes && !sheet && !typing);
    m_phoneResampler->setVisible(m_modeGroup->checkedId() == 3 && !sheet && !typing);
    QMargins margins = m_editorPage->layout()->contentsMargins();
    margins.setBottom(typing ? keyboardOverlap(this) : 0);
    m_editorPage->layout()->setContentsMargins(margins);
    if (typing) QTimer::singleShot(0, this, [this]() { showFocusedField(this); });
}

void MainWindow::showPhoneResamplers(QWidget* anchor) {
    // Rebuilt on every open, so the list and its check always match the toolbar's combo.
    delete m_phoneResamplerPanel;
    m_phoneResamplerPanel = new QFrame(this);
    m_phoneResamplerPanel->setFrameShape(QFrame::StyledPanel);
    m_phoneResamplerPanel->setAutoFillBackground(true);
    auto* layout = new QVBoxLayout(m_phoneResamplerPanel);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(6);
    if (m_resamplerCombo) {
        for (int i = 0; i < m_resamplerCombo->count(); ++i) {
            const QString text = m_resamplerCombo->itemText(i);
            if (text.isEmpty()) continue; // separator
            auto* item = new QPushButton(text, m_phoneResamplerPanel);
            item->setCheckable(true);
            item->setChecked(i == m_resamplerCombo->currentIndex());
            item->setMinimumHeight(kPhoneKeyHeight);
            connect(item, &QPushButton::clicked, this, [this, i]() {
                m_phoneResamplerPanel->hide();
                m_resamplerCombo->setCurrentIndex(i);
                chooseResampler(i);
            });
            layout->addWidget(item);
        }
    }
    auto* close = new QPushButton(T("Close"), m_phoneResamplerPanel);
    close->setMinimumHeight(kPhoneKeyHeight);
    connect(close, &QPushButton::clicked, m_phoneResamplerPanel, &QWidget::hide);
    layout->addWidget(close);

    m_phoneResamplerPanel->adjustSize();
    QPoint at = anchor->mapTo(this, QPoint(0, anchor->height()));
    at.setX(std::clamp(at.x(), 0, std::max(0, width() - m_phoneResamplerPanel->width())));
    at.setY(std::clamp(at.y(), 0, std::max(0, height() - m_phoneResamplerPanel->height())));
    m_phoneResamplerPanel->move(at);
    m_phoneResamplerPanel->show();
    m_phoneResamplerPanel->raise();
}

void MainWindow::resizeEvent(QResizeEvent* event) {
    QMainWindow::resizeEvent(event);
    if (phoneLayout()) updatePhoneLayout();
    if (m_phoneToast && m_phoneToast->isVisible()) placePhoneToast();
}

} // namespace utau::ui

// SPDX-License-Identifier: GPL-3.0-or-later
// The touch layout for phones (Android). The desktop window keeps its menu bar and toolbar; on a phone
// they give way to one bar of large keys, a menu button that holds the menus, and the side panel hidden
// until asked for. Everything the keys do is an existing action, so the two layouts never disagree.
#include "ui/mainwindow/MainWindow.hpp"
#include "ui/widgets/MetalToolBar.hpp"
#include "ui/widgets/ToolBarControls.hpp"
#include "ui/app/AppStyle.hpp"
#include "ui/app/Translator.hpp"
#include "ui/pianoroll/PianoRollWidget.hpp"
#include "ui/pianoroll/MinimapWidget.hpp"

#include <QAction>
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
#include <QMenu>
#include <QMenuBar>
#include <QPushButton>
#include <QScrollArea>
#include <QScroller>
#include <QToolButton>
#include <QVBoxLayout>

namespace utau::ui {

namespace {
constexpr int kPhoneBarHeight = 52;  ///< Touch keys need room: a finger covers about 8 mm
constexpr int kPhoneKeyHeight = 40;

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
#if defined(Q_OS_ANDROID)
    return true;
#else
    return false;
#endif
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
    // The menus stay in the menu bar object (their actions and shortcuts live there); the bar is not shown.
    menuBar()->hide();
    m_toolBar->hide();
    m_toolScroll->hide();
    m_minimap->hide();
    m_sidePanel->hide();

    // Two rows of keys. Landscape: one bar with both rows' keys. Portrait: one bar per row.
    auto* content = new QWidget(this);
    QList<QWidget*> row1, row2;

    // Menu: every menu of the menu bar, as one popup.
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
    menuKey->setPopupMode(QToolButton::InstantPopup);
    auto* menu = new QMenu(menuKey);
    for (QAction* action : menuBar()->actions()) {
        if (action->menu()) menu->addMenu(action->menu());
    }
    menuKey->setMenu(menu);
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
        row1.append(key);
        connect(key, &QAbstractButton::clicked, this, [this, i]() { m_toolCombo->setCurrentIndex(i); });
    }
    connect(m_toolCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [toolGroup](int idx) {
        if (auto* b = toolGroup->button(idx)) b->setChecked(true);
    });
    if (auto* b = toolGroup->button(m_toolCombo->currentIndex())) b->setChecked(true);

    // What is edited: Notes, Pitch, Transitions, Voice. Follows the desktop mode strip.
    auto* modeGroup = new QButtonGroup(content);
    const QString modeNames[] = {T("Notes"), QStringLiteral("Pitch"), T("Transitions"), T("Voice")};
    for (int i = 0; i < 4; ++i) {
        auto* key = phoneTextKey(modeNames[i], modeNames[i], content);
        key->setCheckable(true);
        modeGroup->addButton(key, i);
        connect(key, &QAbstractButton::clicked, this, [this, i]() { chooseMode(i); });
        row2.append(key);
    }
    connect(m_modeGroup, &QButtonGroup::idToggled, this, [modeGroup](int id, bool on) {
        if (on) if (auto* b = modeGroup->button(id)) b->setChecked(true);
    });
    if (auto* b = modeGroup->button(m_editMode)) b->setChecked(true);

    // Zoom of the piano roll, and the side panel (note properties) on demand.
    // The resampler list of the Voice tools (the toolbar is hidden on the phone). It opens inside the window:
    // a Qt popup menu is a separate window, and touches on it land beside the item shown.
    auto* resamplerKey = phoneTextKey(T("Resampler"), T("Choose the resampler that renders the notes"), content);
    connect(resamplerKey, &QAbstractButton::clicked, this, [this, resamplerKey]() { showPhoneResamplers(resamplerKey); });
    row2.append(resamplerKey);

    auto* zoomOut = phoneTextKey(QStringLiteral("\u2212"), T("Zoom out"), content);
    connect(zoomOut, &QAbstractButton::clicked, this, [this]() {
        m_pianoRoll->setHorizontalZoom(m_pianoRoll->horizontalZoom() / 1.25);
    });
    row2.append(zoomOut);
    auto* zoomIn = phoneTextKey(QStringLiteral("+"), T("Zoom in"), content);
    connect(zoomIn, &QAbstractButton::clicked, this, [this]() {
        m_pianoRoll->setHorizontalZoom(m_pianoRoll->horizontalZoom() * 1.25);
    });
    row2.append(zoomIn);

    auto* propsKey = phoneTextKey(T("Properties"), T("Show or hide the note properties"), content);
    propsKey->setCheckable(true);
    connect(propsKey, &QAbstractButton::toggled, this, [this](bool on) {
        m_sidePanel->setVisible(on);
        updatePhoneLayout();
    });
    row2.append(propsKey);

    m_phoneRow1 = row1;
    m_phoneRow2 = row2;
    m_phoneKeys = content;
    m_phoneBar = makePhoneBar(content);
    m_phoneKeys2 = new QWidget(this);
    m_phoneBar2 = makePhoneBar(m_phoneKeys2);
    m_phoneBar2->hide();
    if (auto* layout = qobject_cast<QVBoxLayout*>(m_editorPage->layout())) {
        layout->insertWidget(0, m_phoneBar);
        layout->insertWidget(1, m_phoneBar2);
    }
    updatePhoneLayout();
}

QScrollArea* MainWindow::makePhoneBar(QWidget* keys) {
    // No scroll bar: the finger flicks the keys along, and a bar would take a row of the little screen.
    auto* scroll = new QScrollArea(m_editorPage);
    scroll->setObjectName(QStringLiteral("phoneBar"));
    scroll->setWidget(keys);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->viewport()->setAutoFillBackground(false);
    QScroller::grabGesture(scroll->viewport(), QScroller::LeftMouseButtonGesture);
    scroll->setFixedHeight(kPhoneBarHeight);
    return scroll;
}

void MainWindow::arrangePhoneKeys(QWidget* bar, const QList<QWidget*>& keys) {
    // The keys are re-parented into the bar's new row; the old row's layout goes with its items.
    delete bar->layout();
    auto* row = new QHBoxLayout(bar);
    row->setContentsMargins(6, 6, 6, 6);
    row->setSpacing(6);
    for (QWidget* key : keys) {
        key->setParent(bar);
        row->addWidget(key);
        key->show();
    }
    row->addStretch(1);
    bar->setMinimumSize(0, 0);
    bar->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
    bar->setFixedSize(row->sizeHint().width(), kPhoneBarHeight);
}

void MainWindow::updatePhoneLayout() {
    if (!m_phoneBar || !m_phoneKeys || !m_phoneKeys2) return;
    const bool portrait = height() > width();
    if (portrait != m_phoneSplit) {
        m_phoneSplit = portrait;
        if (portrait) {
            arrangePhoneKeys(m_phoneKeys, m_phoneRow1);
            arrangePhoneKeys(m_phoneKeys2, m_phoneRow2);
        } else {
            QList<QWidget*> all = m_phoneRow1;
            all.append(m_phoneRow2);
            arrangePhoneKeys(m_phoneKeys, all);
        }
        m_phoneBar2->setVisible(portrait);
        m_phoneBar->setWidgetResizable(false);
        m_phoneBar2->setWidgetResizable(false);
    }
    // Portrait with the note properties open: they take the whole width, and the piano roll waits.
    if (QWidget* left = m_tabs ? m_tabs->parentWidget() : nullptr) {
        left->setVisible(!(portrait && m_sidePanel && !m_sidePanel->isHidden()));
    }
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
}

} // namespace utau::ui

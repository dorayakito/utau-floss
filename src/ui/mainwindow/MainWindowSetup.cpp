// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/mainwindow/MainWindow.hpp"
#include "ui/widgets/ToolBarControls.hpp"
#include "ui/app/Translator.hpp"
#include "ui/widgets/PhoneMenu.hpp"
#include "ui/widgets/OtoEditorWidget.hpp"
#include "ui/widgets/MetalToolBar.hpp"
#include "ui/pianoroll/ArrangementWidget.hpp"
#include "ui/pianoroll/MinimapWidget.hpp"
#include "ui/pianoroll/PianoRollWidget.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QHBoxLayout>
#include <QScrollArea>
#include <QLineEdit>
#include <QMenu>
#include <QStackedWidget>
#include <QButtonGroup>
#include <QPushButton>
#include <QShortcut>
#include <QStatusBar>
#include <QTabWidget>
#include <QVBoxLayout>


namespace utau::ui {

void MainWindow::setupCentralUi() {
    auto* central = new QWidget(this);
    auto* centralV = new QVBoxLayout(central);
    centralV->setContentsMargins(0, 0, 0, 0);
    centralV->setSpacing(0);
    // The toolbar keeps its width: on a narrow window it scrolls sideways instead of pushing the
    // whole window wider than the screen.
    auto* toolScroll = thinHorizontalScroll(m_toolBar, central);
    m_toolScroll = toolScroll;
    toolScroll->viewport()->installEventFilter(this); // the toolbar rearranges itself to the width it gets
    centralV->addWidget(toolScroll);
    updateToolBarLayout(); // first arrangement; the viewport's resize keeps it right after that

    // Two pages, without tabs of their own: the modes in the toolbar switch them.
    m_tabs = new QTabWidget(this);
    m_tabs->setDocumentMode(true);
    m_tabs->tabBar()->hide();
    m_pianoRoll = new PianoRollWidget(this);
    m_pianoRoll->setShowWaves(m_settings.showWaves);
    connect(m_pianoRoll, &PianoRollWidget::noteSelected, this, &MainWindow::onNoteSelected);
    connect(m_pianoRoll, &PianoRollWidget::noteMenuRequested, this, &MainWindow::showNoteContextMenu);
    connect(m_pianoRoll, &PianoRollWidget::notesChanged, this, &MainWindow::onNotesChanged);
    connect(m_pianoRoll, &PianoRollWidget::noteAuditionRequested, this, &MainWindow::onNoteAuditionRequested);
    connect(m_pianoRoll, &PianoRollWidget::keyAuditionRequested, this, &MainWindow::onKeyAuditionRequested);
    connect(m_pianoRoll, &PianoRollWidget::auditionReleased, this, &MainWindow::releaseHeldAudition);
    connect(m_pianoRoll, &PianoRollWidget::playheadMoved, this, [this](int tick) {
        if (!m_playing) {
            m_playStartTick = tick;
            return;
        }
        // While playing, moving the playhead moves the sound with it.
        haltPlayback();
        m_pianoRoll->setPlayheadTick(tick);
        onPlayToggle();
    });
    connect(m_pianoRoll, &PianoRollWidget::loopMarked, this, &MainWindow::setLoopRegion);
    m_pianoRoll->setFingerInput(phoneLayout());
    // Before any layout asks: the desktop's minimum is wider than a phone, and cut everything at the right.
    if (phoneLayout()) m_pianoRoll->setMinimumSize(200, 120);

    m_otoEditor = new OtoEditorWidget(this);
    connect(m_otoEditor, &OtoEditorWidget::entryChanged, this, &MainWindow::onOtoEntryEdited);
    connect(m_otoEditor, &OtoEditorWidget::auditionRequested, this, &MainWindow::onOtoAuditionRequested);
    connect(m_otoEditor, &OtoEditorWidget::saveRequested, this, &MainWindow::onOtoSaveRequested);
    connect(m_otoEditor, &OtoEditorWidget::frqEdited, this, &MainWindow::onOtoFrqEdited);
    connect(m_otoEditor, &OtoEditorWidget::generateAllFrqRequested, this, [this](int method) { generateAllFrq(method); });
    // Generate FRQ: the open WAV, or the WAVs of every alias selected in the sheet.
    connect(m_otoEditor, &OtoEditorWidget::generateFrqClicked, this, [this](int method) {
        const QList<int> entries = selectedBankEntries();
        std::set<std::string> wavs;
        for (int e : entries) {
            if (e >= 0 && e < static_cast<int>(m_voicebank.entries.size())) wavs.insert(m_voicebank.entries[static_cast<size_t>(e)].wavFile);
        }
        if (wavs.size() > 1) generateAllFrq(method, std::vector<std::string>(wavs.begin(), wavs.end()));
        else m_otoEditor->generateFrq();
    });
    qApp->installEventFilter(this); // keys on the voice bank page go to it (see eventFilter)

    auto* rollPage = new QWidget(m_tabs);
    // Opaque: otherwise each frame also paints the frame of the tabs behind the piano roll, which is
    // slow on macOS and never seen.
    rollPage->setAutoFillBackground(true);
    auto* rollLayout = new QVBoxLayout(rollPage);
    rollLayout->setContentsMargins(0, 0, 0, 0);
    rollLayout->setSpacing(0);
    m_minimap = new MinimapWidget(m_pianoRoll, rollPage);
    m_minimap->setVisible(m_settings.showMinimap);
    m_minimap->setMapHeight(m_settings.minimapHeight);
    connect(m_minimap, &MinimapWidget::heightChosen, this, [this](int h) {
        m_settings.minimapHeight = h;
        m_settings.save();
    });
    connect(m_minimap, &MinimapWidget::hideRequested, this, [this]() { m_minimapAct->setChecked(false); });
    connect(m_pianoRoll, &PianoRollWidget::phonemesDragged, this, [this]() {
        const auto timings = m_synth.computeNoteTimings(m_project, activeNotesForEngine(), activeCache(), true);
        showCrossfades(timings); // a longer consonant moves the transition before it
        showPhonemes(timings);
    });
    connect(m_pianoRoll, &PianoRollWidget::voiceMenuRequested, this, &MainWindow::showVoiceMenu);
    m_pianoRoll->setToneLabeler([this](const core::Note& n) { return toneLabel(n); });
    connect(m_pianoRoll, &PianoRollWidget::crossfadeMenuRequested, this, [this](int noteId, const QPoint& pos) {
        QMenu menu(this);
        fillCrossfadeMenu(&menu, noteId);
        execMenu(menu, pos, this, T("Crossfade"));
    });
    createArrangement(rollPage);
    rollLayout->addWidget(m_arrangement);
    rollLayout->addWidget(m_minimap);
    rollLayout->addWidget(m_pianoRoll, 1);
    m_tabs->addTab(rollPage, T("Piano Roll"));
    // On a short window the voice bank page scrolls; even hidden, its height would count.
    m_bankPageIndex = m_tabs->addTab(thinVerticalScroll(buildBankPage(), m_tabs), T("Voice bank"));
    auto* leftColumn = new QWidget(this);
    auto* leftLayout = new QVBoxLayout(leftColumn);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->setSpacing(0);
    leftLayout->addWidget(m_tabs, 1);
    QWidget* laneBar = thinHorizontalScroll(buildLaneBar(leftColumn), leftColumn);
    leftLayout->addWidget(laneBar);
    laneBar->setVisible(phoneLayout());
    connect(m_tabs, &QTabWidget::currentChanged, this, [this, laneBar](int idx) {
        laneBar->setVisible(idx == 0 && phoneLayout()); // the voice bank page has no lanes
        if (!phoneLayout()) m_addLaneBtn->setVisible(idx == 0);
        m_modeGroup->button(idx == 0 ? m_editMode : 3)->setChecked(true);
        m_pageRollBtn->setChecked(idx == 0);
        m_pageBankBtn->setChecked(idx == 1);
    });
    if (!phoneLayout()) leftColumn->setMinimumWidth(420); // a phone has less than that across
    buildSidePanel();
    m_sideSplitter = new SideSplitter(leftColumn, m_sidePanel, central);
    centralV->addWidget(m_sideSplitter, 1);
    // The window opens on the start page; the editor is the other page, shown once a project is open.
    m_editorPage = central;
    m_startPage = new StartPage(this);
    m_startPage->setRecent(m_settings.recentProjects);
    refreshStartBanks();
    connect(m_startPage, &StartPage::newProject, this, &MainWindow::onNewProject);
    connect(m_startPage, &StartPage::openBank, this, &MainWindow::openStartBank);
    connect(m_startPage, &StartPage::validateBank, this, &MainWindow::validateStartBank);
    connect(m_startPage, &StartPage::chooseBankFolder, this, &MainWindow::chooseBankFolder);
    connect(m_startPage, &StartPage::openFile, this, &MainWindow::onOpenProject);
    connect(m_startPage, &StartPage::importOpenUtau, this, &MainWindow::onImportUstx);
    connect(m_startPage, &StartPage::openRecent, this, &MainWindow::openProjectPath);
    m_pages = new QStackedWidget(this);
    // Page 0, the start page, scrolls on a short window: even hidden, its height would count.
    m_pages->addWidget(thinVerticalScroll(m_startPage, m_pages));
    m_pages->addWidget(m_editorPage);
    setCentralWidget(m_pages);
    m_pages->setCurrentIndex(0);
    if (!phoneLayout()) { // the start page has no lanes to add
        m_addLaneBtn->hide();
        connect(m_pages, &QStackedWidget::currentChanged, this, [this]() {
            m_addLaneBtn->setVisible(m_pages->currentWidget() == m_editorPage && m_tabs->currentIndex() == 0);
        });
    }
    statusBar()->setFixedHeight(34);
    statusBar()->setSizeGripEnabled(false);
}

void MainWindow::setupShortcuts() {
    auto bindPr = [this](const QKeySequence& seq, auto fn) {
        auto* sc = new QShortcut(seq, m_pianoRoll, nullptr, nullptr, Qt::WidgetWithChildrenShortcut);
        connect(sc, &QShortcut::activated, this, fn);
    };
    auto* spaceSc = new QShortcut(QKeySequence(Qt::Key_Space), this, nullptr, nullptr, Qt::WindowShortcut);
    connect(spaceSc, &QShortcut::activated, this, [this]() {
        if (auto* fw = QApplication::focusWidget()) {
            if (qobject_cast<QLineEdit*>(fw) || fw->inherits("QTextEdit") || fw->inherits("QPlainTextEdit")) {
                return;
            }
        }
        // The oto editor is inside the voice bank page: Space plays its sample there.
        if (m_tabs->currentWidget() && m_tabs->currentWidget()->isAncestorOf(m_otoEditor)) {
            m_otoEditor->audition();
            return;
        }
        onPlayPressed();
    });
    bindPr(QKeySequence(Qt::Key_1), [this]() { m_toolCombo->setCurrentIndex(0); });
    bindPr(QKeySequence(Qt::Key_2), [this]() { m_toolCombo->setCurrentIndex(1); });
    bindPr(QKeySequence(Qt::Key_B), [this]() { m_toolCombo->setCurrentIndex(1); });
    bindPr(QKeySequence(Qt::Key_3), [this]() { m_toolCombo->setCurrentIndex(2); });
    bindPr(QKeySequence(Qt::Key_P), [this]() { m_toolCombo->setCurrentIndex(2); });
    bindPr(QKeySequence(Qt::Key_4), [this]() { m_toolCombo->setCurrentIndex(3); });
    bindPr(QKeySequence(Qt::Key_5), [this]() { m_toolCombo->setCurrentIndex(4); });
    bindPr(QKeySequence(Qt::Key_6), [this]() { m_toolCombo->setCurrentIndex(5); });
    bindPr(QKeySequence(Qt::Key_K), [this]() { m_toolCombo->setCurrentIndex(5); });
    bindPr(QKeySequence(Qt::Key_M), [this]() { m_mode2Check->toggle(); });
    bindPr(QKeySequence(Qt::Key_G), [this]() { applyMode2PointsToSelected(); });
    bindPr(QKeySequence(Qt::SHIFT | Qt::Key_G), [this]() { clearPitchOnSelected(); });
    // The junction keys of the component guide: [ and ] go through the emendas, L loops one.
    bindPr(QKeySequence(Qt::Key_BracketLeft), [this]() { stepJunction(-1); });
    bindPr(QKeySequence(Qt::Key_BracketRight), [this]() { stepJunction(1); });
    bindPr(QKeySequence(Qt::Key_L), [this]() {
        if (m_looping) stopAudition(); else startLoop();
    });
    // Ctrl+1 to Ctrl+4 switch between Notes, Pitch, Transitions and Voice from any part of the window.
    for (int mode = 0; mode < 4; ++mode) {
        auto* sc = new QShortcut(QKeySequence(Qt::CTRL | (Qt::Key_1 + mode)), this, nullptr, nullptr, Qt::WindowShortcut);
        connect(sc, &QShortcut::activated, this, [this, mode]() { chooseMode(mode); });
    }
}

} // namespace utau::ui

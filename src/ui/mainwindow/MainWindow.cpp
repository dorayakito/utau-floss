// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/mainwindow/MainWindow.hpp"
#include "ui/app/DiscordPresence.hpp"
#include "ui/widgets/OtoEditorWidget.hpp"
#include <QSplitter>
#include <QTableView>
#include <QAbstractSpinBox>
#include <QLineEdit>
#include <QAbstractItemView>
#include <QKeyEvent>
#include "ui/fx/EffectsWindow.hpp"
#include "ui/fx/Vst3Catalog.hpp"
#include "audio/resamplers/NeuralResampler.hpp"
#include "ui/app/FeatureManager.hpp"
#include "ui/app/Translator.hpp"
#include "ui/app/FileDialogs.hpp"
#include "core/model/Vibrato.hpp"
#include "core/lyrics/JapanesePhonemizer.hpp"
#include "core/formats/ProjectImport.hpp"
#include "tainah.h"
#include "ui/dialogs/ColorThemeEditor.hpp"
#include "core/system/StringUtils.hpp"
#include "ui/pianoroll/ArrangementWidget.hpp"
#include "ui/pianoroll/MinimapWidget.hpp"
#include "ui/pianoroll/PianoRollWidget.hpp"
#include "ui/pianoroll/RenderProgressOverlay.hpp"
#include "ui/widgets/MetalToolBar.hpp"
#include "ui/widgets/ToolBarControls.hpp"

#include <QApplication>
#include <QHBoxLayout>
#include <QScrollArea>
#include <QCloseEvent>
#include <QStyleHints>
#include <QDateTime>
#include <QStackedWidget>
#include <QFileInfo>
#include <QLocale>
#include <QPushButton>
#include <QLabel>
#include <QInputDialog>
#include <QMenu>
#include <QMenuBar>
#include <QSignalBlocker>
#include <QMessageBox>
#include <QStatusBar>
#include <QGuiApplication>
#include <QScreen>
#include <QTimer>
#include <QWindow>

#include <unordered_map>
#include <unordered_set>
#include <algorithm>
#include <cmath>
#include <vector>

namespace utau::ui {

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent) {
    resize(1440, 900);

    m_settings = AppSettings::load();

    setAcceptDrops(true); // audio, projects and voicebank archives can be dropped here (MainWindowDrop.cpp)
    m_playTimer = new QTimer(this);
    m_playTimer->setTimerType(Qt::PreciseTimer);
    m_playTimer->setInterval(16);
    connect(m_playTimer, &QTimer::timeout, this, &MainWindow::onPlaybackTick);

    loadLanes();
    setupMenuBar();
    setupToolBar();
    setupCentralUi();
    setupJunctions();
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    // "Automatic" follows the light or dark mode of the system.
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, [this]() {
        if (m_settings.colorTheme.isEmpty()) applyColorTheme();
    });
#endif
    setupRenderProgressBar();
    setupPhonemizers();
    m_pianoRoll->setEnvelopeLink(m_settings.envelopeLink);
    m_pianoRoll->setFollowContinuous(m_settings.followContinuous);
    m_pianoRoll->setFollowVertical(m_settings.followVertical);
    m_pianoRoll->setFollowSmoothing(PianoRollWidget::followTauForLevel(m_settings.followSmoothing));
    m_pianoRoll->setShowAliases(m_settings.showAliases);
    m_pianoRoll->setAliasSource([this](const QString& text, const core::Note& note, const std::string& previous, bool related) {
        std::vector<PianoRollWidget::AliasChoice> out;
        for (const auto& s : activeCache().suggestAliases(text.toStdString(), note.noteNum, previous, related, related ? 400 : 60, note.voiceColor)) {
            out.push_back({QString::fromStdString(s.alias), QString::fromStdString(s.wavFile)});
        }
        if (related && out.empty()) statusBar()->showMessage(T("The voicebank has no alias related to \"%1\".").arg(text));
        return out;
    });
    setupShortcuts();
    m_discord = new DiscordPresence(this);
    auto* discordTimer = new QTimer(this); // the counts (notes, layers) change while editing
    discordTimer->setInterval(15000);
    connect(discordTimer, &QTimer::timeout, this, &MainWindow::updateDiscord);
    discordTimer->start();
    applySettings();
    if (phoneLayout()) setupPhoneChrome();
    m_singersWarning = scanSingersFolder();
    loadDemoProject();

    // The window shows first; the last voicebank, the file given to open and the audio device follow,
    // once it has been painted (finishStartup).
    installEventFilter(this);
    QTimer::singleShot(1000, this, &MainWindow::finishStartup); // in case no paint comes (a hidden window)
}

void MainWindow::finishStartup() {
    if (m_startupFinished) return;
    m_startupFinished = true;
    removeEventFilter(this);
    if (!m_settings.lastVoicebankDir.isEmpty() && QFileInfo::exists(m_settings.lastVoicebankDir)) {
        loadVoicebankDirectory(m_settings.lastVoicebankDir);
        const int idx = m_singerCombo->findData(m_settings.lastVoicebankDir);
        if (idx >= 0) {
            m_singerCombo->blockSignals(true);
            m_singerCombo->setCurrentIndex(idx);
            m_singerCombo->blockSignals(false);
        }
    }

    statusBar()->showMessage(!m_singersWarning.isEmpty() ? m_singersWarning
        : T("Ready. Engine: %1 | Press F1 for shortcuts.").arg(QString::fromStdString(m_synth.resamplerName())));
    // The audio system takes over a tenth of a second to open: do it now, not when play is pressed.
    QTimer::singleShot(600, this, [this]() { if (!m_playing) m_player.prepareDevice(audio::SynthEngine::kDefaultSampleRate, 2); });
    m_pianoRoll->setFocus(Qt::OtherFocusReason);
    const QStringList args = QApplication::arguments();
    offerCrashReport();
    offerRecovery();
    // A recovered project is not replaced by the file given to open.
    if (!m_isDirty && args.size() > 1 && core::isImportableFile(args.back().toStdString())) openProjectPath(args.back());
}

void MainWindow::setupRenderProgressBar() {
    // Floating panel over the piano roll (classic UTAU render dialog style)
    m_renderOverlay = new RenderProgressOverlay(this);
    m_renderOverlay->hide();

    m_renderBarHideTimer = new QTimer(this);
    m_renderBarHideTimer->setSingleShot(true);
    m_renderBarHideTimer->setInterval(500);
    connect(m_renderBarHideTimer, &QTimer::timeout, this, [this]() {
        m_renderOverlay->hide();
        m_renderProgress.total.store(0, std::memory_order_relaxed);
    });
}

void MainWindow::updateRenderProgress() {
    if (!m_renderOverlay) return;
    const int total = m_renderProgress.total.load(std::memory_order_relaxed);
    if (total <= 0) {
        if (!m_renderBarHideTimer->isActive()) m_renderOverlay->hide();
        return;
    }
    const int done = std::clamp(m_renderProgress.done.load(std::memory_order_relaxed), 0, total);
    m_renderOverlay->setProgress(QString::fromStdString(m_renderProgress.currentAlias()), done, total);
    m_renderOverlay->placeAtTopCenter(m_pianoRoll, m_pianoRoll->rect());
    if (done >= total) {
        if (!m_renderBarHideTimer->isActive()) m_renderBarHideTimer->start();
    } else {
        m_renderBarHideTimer->stop();
    }
    m_renderOverlay->show();
    m_renderOverlay->raise();
}

MainWindow::~MainWindow() {
    stopRenderThread();
    m_player.stop();
    // The plugins' windows go before the plugins (m_trackFx), which go before the child widgets would.
    delete m_effectsWindow;
    m_trackFx.clear();
}

void MainWindow::stopRenderThread() {
    waitAudition();
    stopWork();
    m_renderCancel.store(true, std::memory_order_release);
    if (m_renderThread.joinable()) {
        m_renderThread.join();
    }
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if (maybeSaveChanges()) {
        m_settings.save();
        saveLanes(); // favorites, lanes per mode and heights, as they are at the moment of closing
        m_recovery.clear(); // closed on purpose: saved, or the changes were given up
        event->accept();
    } else {
        event->ignore();
    }
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
    // The first paint of the window: what startup left for later can run now.
    if (watched == this && event->type() == QEvent::Paint && !m_startupFinished) {
        QTimer::singleShot(0, this, &MainWindow::finishStartup);
    }
    // Ctrl+A in a list that can select several rows selects its rows, not the notes: in a side panel
    // or in a tool window (those get the main window's shortcuts too). The voice bank page has its own
    // rule below.
    if (event->type() == QEvent::ShortcutOverride && static_cast<QKeyEvent*>(event)->matches(QKeySequence::SelectAll)) {
        auto* view = qobject_cast<QAbstractItemView*>(QApplication::focusWidget());
        const bool many = view && (view->selectionMode() == QAbstractItemView::ExtendedSelection ||
                                   view->selectionMode() == QAbstractItemView::MultiSelection);
        if (many && view != m_bankTable) {
            event->accept(); // delivered as a key press: the view selects all its rows
            return true;
        }
    }
    // On the voice bank page the keys belong to what has the focus there (the alias sheet, the
    // oto editor), not to the piano roll's menu shortcuts. Ctrl+S and the like stay global.
    if (event->type() == QEvent::ShortcutOverride && m_tabs && m_tabs->currentIndex() == m_bankPageIndex) {
        QWidget* focus = QApplication::focusWidget();
        QWidget* page = m_tabs->widget(m_bankPageIndex);
        if (focus && page && (focus == page || page->isAncestorOf(focus))) {
            auto* key = static_cast<QKeyEvent*>(event);
            const auto mods = key->modifiers() & ~Qt::KeypadModifier;
            const bool typing = qobject_cast<QLineEdit*>(focus) || qobject_cast<QAbstractSpinBox*>(focus) || focus->inherits("QTextEdit");
            if (key->matches(QKeySequence::SelectAll) && !typing && m_bankTable) {
                m_bankTable->selectAll(); // every alias, wherever the focus is on the page
                event->accept();
                return true;
            }
            // The sheet's own keys: delete and duplicate the selected aliases.
            const bool onSheet = m_bankTable && !typing && (focus == m_bankTable || m_bankTable->isAncestorOf(focus));
            if (onSheet && (key->matches(QKeySequence::Delete) || (key->key() == Qt::Key_Backspace && mods == Qt::NoModifier))) {
                event->accept();
                QTimer::singleShot(0, this, [this]() { deleteBankEntries(selectedBankEntries()); });
                return true;
            }
            if (onSheet && key->key() == Qt::Key_D && mods == Qt::ControlModifier) {
                event->accept();
                QTimer::singleShot(0, this, [this]() { duplicateBankEntries(selectedBankEntries()); });
                return true;
            }
            if (key->matches(QKeySequence::SelectAll) || key->matches(QKeySequence::Copy) || key->matches(QKeySequence::Cut) ||
                key->matches(QKeySequence::Paste) || key->matches(QKeySequence::Undo) || key->matches(QKeySequence::Redo) ||
                key->matches(QKeySequence::Delete) || mods == Qt::NoModifier || mods == Qt::ShiftModifier) {
                event->accept(); // delivered as a key press to the focused widget
                return true;
            }
        }
    }
    if (watched == m_vbIconLabel && event->type() == QEvent::MouseButtonPress) {
        showVoicebankProfile();
        return true;
    }
    if (watched == m_bankPageWidget && event->type() == QEvent::Resize && m_bankSplit) {
        // The sheet beside the editor needs room for both; below that, one above the other.
        const auto o = m_bankPageWidget->width() < 820 ? Qt::Vertical : Qt::Horizontal;
        if (m_bankSplit->orientation() != o) {
            m_bankSplit->setOrientation(o);
            // Stacked, the sheet keeps a few rows in sight; the page scrolls instead of squeezing it.
            if (m_bankTable) m_bankTable->setMinimumHeight(o == Qt::Vertical ? 220 : 0);
            // A new share at each turn: the sheet keeps room for rows above the editor, and 3:2 beside it.
            const int total = o == Qt::Vertical ? m_bankSplit->height() : m_bankSplit->width();
            const int sheet = total * (o == Qt::Vertical ? 2 : 3) / 5;
            m_bankSplit->setSizes({sheet, total - sheet});
        }
    }
    if (watched == menuBar() && event->type() == QEvent::Resize) placeFileLabel();
    if (m_toolScroll && watched == m_toolScroll->viewport() && event->type() == QEvent::Resize) updateToolBarLayout();
    return QMainWindow::eventFilter(watched, event);
}


void MainWindow::placeFileLabel() {
    const QSize size = m_fileLabel->sizeHint();
    const auto menus = menuBar()->actions();
    const int end = menus.isEmpty() ? 0 : menuBar()->actionGeometry(menus.back()).right();
    const int left = std::max(end + 16, menuBar()->width() * 780 / 1440 - size.width() / 2);
    m_fileLabel->setGeometry(left, 0, std::max(0, std::min(size.width(), menuBar()->width() - left)), menuBar()->height());
}

void MainWindow::applyColorTheme() {
    showColorTheme(findColorTheme(m_settings.colorTheme), m_settings.colorTheme.isEmpty());
    m_shownColorTheme = m_settings.colorTheme;
}

void MainWindow::showColorTheme(const core::ColorTheme& theme, bool automatic) {
    applyLook(*qApp, theme, automatic);
    m_pianoRoll->setColorTheme(theme);
    refreshLayersList(); // the active row is tinted by hand
    m_shownColorTheme = automatic ? QString() : QString::fromStdString(theme.name);
}

bool MainWindow::neuralResamplerReady() const {
    return m_features && m_features->isInstalled("neural-resampler") && m_features->isInstalled("pc-nsf-hifigan") &&
           m_features->isInstalled("fcpe");
}

void MainWindow::installResampler(int mode) {
    waitAudition(); // it may be singing with the one being replaced
    m_installedResampler = mode;
    // Kept while it is the choice: its server takes seconds to load the models.
    // Started again when the video card choice changes: the server reads it when it starts.
    const audio::HifisamplerResampler::Device device{m_settings.useGpu, m_settings.gpuIndex};
    if (mode != 5 || !m_features->isInstalled("hifisampler") || (m_hifisampler && !(m_hifisampler->device() == device))) {
        m_hifisampler.reset();
    }
    if (mode == 5 && m_features->isInstalled("hifisampler") && !m_hifisampler) {
        m_hifisampler = std::make_shared<audio::HifisamplerResampler>(
            m_features->installDir("hifisampler").toStdString(), static_cast<std::uint64_t>(m_settings.diskCacheMb) * 1024 * 1024,
            device);
    }
    m_neuralInUse = mode == 6 && neuralResamplerReady();
    if (m_hifisampler) {
        m_synth.setResampler(m_hifisampler);
    } else if (m_neuralInUse) {
        m_synth.setResampler(std::make_shared<audio::NeuralResampler>(
            m_features->installDir("neural-resampler").toStdString(),
            (m_features->installDir("pc-nsf-hifigan") + "/pc_nsf_hifigan.onnx").toStdString(),
            (m_features->installDir("fcpe") + "/fcpe.onnx").toStdString(),
            static_cast<std::uint64_t>(m_settings.diskCacheMb) * 1024 * 1024));
    } else if (mode == 2 && !m_settings.externalResamplerPath.isEmpty()) {
        m_synth.setResampler(std::make_shared<audio::ExternalResampler>(m_settings.externalResamplerPath.toStdString()));
    } else if (mode == 1) {
        m_synth.setResampler(std::make_shared<audio::BuiltinResampler>());
    } else if (mode == 3) {
        m_synth.setResampler(std::make_shared<audio::W4uResampler>());
    } else if (mode == 4) {
        m_synth.setResampler(std::make_shared<audio::MacresResampler>());
    } else {
        m_synth.setResampler(std::make_shared<audio::TainahResampler>());
    }
    m_synth.clearCache();
}

/// Data of the last item of the resampler list: it adds an external resampler instead of choosing one.
constexpr int kAddExternalResampler = -1;

void MainWindow::chooseResampler(int index) {
    const int mode = m_resamplerCombo->itemData(index).toInt();
    if (mode == kAddExternalResampler) {
        const QString file = utau::ui::getOpenFileName(this, T("Select External Resampler"));
        if (file.isEmpty()) {
            refreshResamplerCombo(); // back to the one in use
            return;
        }
        m_settings.externalResamplers.removeAll(file);
        m_settings.externalResamplers.prepend(file);
        while (m_settings.externalResamplers.size() > 12) m_settings.externalResamplers.removeLast();
        m_settings.externalResamplerPath = file;
        m_settings.resamplerMode = 2;
    } else if (mode == 2) {
        m_settings.externalResamplerPath = m_resamplerCombo->itemData(index, Qt::UserRole + 1).toString();
        m_settings.resamplerMode = 2;
    } else {
        m_settings.resamplerMode = mode;
    }
    m_settings.save();
    applySettings(); // refreshes the list too
    showLanes();     // the flag lanes depend on the resampler
    statusBar()->showMessage(T("Resampler: %1").arg(QString::fromStdString(m_synth.resamplerName())));
}

void MainWindow::refreshResamplerCombo() {
    if (!m_resamplerCombo) return;
    const QSignalBlocker blocker(m_resamplerCombo);
    m_resamplerCombo->clear();
    m_resamplerCombo->addItem(T("Tainah (WORLD)"), 0);
    m_resamplerCombo->addItem(T("world4utau (w4u)"), 3);
    m_resamplerCombo->addItem(T("macres"), 4);
    m_resamplerCombo->addItem(T("TD-PSOLA"), 1);
    if (m_settings.resamplerMode == 5 || (m_features && m_features->isInstalled("hifisampler"))) {
        m_resamplerCombo->addItem(T("hifisampler"), 5);
    }
    if (m_settings.resamplerMode == 6 || neuralResamplerReady()) m_resamplerCombo->addItem(T("neural-resampler"), 6);
    int current = -1;
    for (const QString& path : m_settings.externalResamplers) {
        m_resamplerCombo->addItem(T("External: %1").arg(QFileInfo(path).fileName()), 2);
        const int index = m_resamplerCombo->count() - 1;
        m_resamplerCombo->setItemData(index, path, Qt::UserRole + 1);
        m_resamplerCombo->setItemData(index, path, Qt::ToolTipRole);
        if (m_settings.resamplerMode == 2 && path == m_settings.externalResamplerPath) current = index;
    }
    m_resamplerCombo->insertSeparator(m_resamplerCombo->count());
    m_resamplerCombo->addItem(T("Add external resampler..."), -1);
    if (m_settings.resamplerMode != 2) current = m_resamplerCombo->findData(m_settings.resamplerMode);
    m_resamplerCombo->setCurrentIndex(std::max(0, current));
}

void MainWindow::applySettings() {
    audio::detail::setRenderThreadLimit(static_cast<unsigned>(std::max(0, m_settings.renderThreads)));
    applyColorTheme();
    stopAudioWork();
    m_synth.setF0Method(m_settings.f0Method);
    m_synth.setMaxPsolaStretch(m_settings.maxPsolaStretch);
    m_synth.setMinCrossfadeMs(m_settings.minCrossfadeMs);
    m_synth.setOptimizeCrossfades(m_settings.optimizeCrossfades);
    if (m_optimizeAct) m_optimizeAct->setChecked(m_settings.optimizeCrossfades);
    for (const auto& sync : m_settingSyncs) sync(); // their handlers apply what changed
    if (m_pianoRoll) m_pianoRoll->setFollowSmoothing(PianoRollWidget::followTauForLevel(m_settings.followSmoothing));
    if (m_pianoRoll) refreshCrossfades();
    if (m_vbCache.autoReleases() != m_settings.phonemizerReleases || m_vbCache.autoBreaths() != m_settings.phonemizerBreaths) {
        m_vbCache.setAutoEndings(m_settings.phonemizerReleases, m_settings.phonemizerBreaths);
        m_synth.clearCache();
        if (m_pianoRoll) refreshCrossfades();
    }
    if (m_vbCache.autoStarts() != m_settings.phonemizerStarts) {
        m_vbCache.setAutoStarts(m_settings.phonemizerStarts);
        for (auto& [dir, voice] : m_layerVoices) voice->cache.setAutoStarts(m_settings.phonemizerStarts);
        m_synth.clearCache();
        if (m_pianoRoll) refreshCrossfades();
    }
    m_synth.setNoteCacheLimitMb(m_settings.noteCacheMb);
    lt_cache_set_disk_limit(static_cast<uint64_t>(m_settings.diskCacheMb) * 1024 * 1024);
    m_player.setOutputDevice(m_settings.audioDevice.toStdString());
    m_player.setStreamPrimeSec(m_settings.streamPrimeSec);
    applyMidiKeyboard();
#ifdef Q_OS_ANDROID
    m_discord->setEnabled(false); // see SettingsDialog: Discord on Android has no socket to connect to
#else
    m_discord->setEnabled(m_settings.discordPresence);
#endif
    updateDiscord();

    if (!m_autosaveTimer) {
        m_autosaveTimer = new QTimer(this);
        connect(m_autosaveTimer, &QTimer::timeout, this, &MainWindow::onAutosave);
    }
    m_autosaveTimer->stop();
    if (m_settings.autosaveMinutes > 0) {
        m_autosaveTimer->setInterval(m_settings.autosaveMinutes * 60 * 1000);
        m_autosaveTimer->start();
    }
    installResampler(m_settings.resamplerMode);
    refreshResamplerCombo();
    showLanes(); // the flags depend on the resampler

    if (m_settings.wavtoolMode == 1 && !m_settings.externalWavtoolPath.isEmpty()) {
        m_synth.setWavtool(std::make_shared<audio::ExternalWavtool>(m_settings.externalWavtoolPath.toStdString()));
    } else if (m_settings.wavtoolMode == 2) {
        m_synth.setWavtool(std::make_shared<audio::ClassicWavtool>());
    } else {
        m_synth.setWavtool(std::make_shared<audio::BuiltinWavtool>());
    }
    scheduleAnalysis();
}

void MainWindow::applyMode2PointsToSelected() {
    auto* n = m_pianoRoll->findNoteById(m_pianoRoll->selectedNoteId());
    if (!n) return;
    const core::Note* prev = nullptr;
    for (const auto& candidate : m_pianoRoll->notes()) {
        if (candidate.startTick < n->startTick && (!prev || candidate.startTick > prev->startTick)) {
            prev = &candidate;
        }
    }
    core::Note updated = *n;
    core::ensureDefaultMode2Points(updated, prev);
    m_pianoRoll->updateNote(updated);
}

void MainWindow::applyAutoVibratoToSelected() {
    auto notes = m_pianoRoll->notes();
    const auto& sel = m_pianoRoll->selectedNoteIds();
    for (auto& n : notes) {
        if (sel.count(n.id) > 0 || n.id == m_pianoRoll->selectedNoteId()) {
            n.vibratoLengthPct = 65.0;
            n.vibratoPeriodMs = 175.0;
            n.vibratoDepthCents = 38.0;
        }
    }
    m_pianoRoll->setNotes(std::move(notes));
    onNotesChanged();
    statusBar()->showMessage(T("Auto vibrato applied to selected notes."));
}

void MainWindow::updateModeBars() {
    // Each mode has its own tools in the second row; the Notes ones are also the default for Voice.
    for (QWidget* w : m_noteBarItems) w->setVisible(m_editMode == 0);
    for (QWidget* w : m_pitchBarItems) w->setVisible(m_editMode == 1);
    for (QWidget* w : m_transitionBarItems) w->setVisible(m_editMode == 2);
    for (QWidget* w : m_voiceBarItems) w->setVisible(m_editMode == 3);
    updateToolBarLayout(); // the second row is wider or narrower in each mode
}

void MainWindow::updateToolBarLayout() {
    if (!m_toolScroll || !m_toolRight || !m_toolSearch || !m_toolRow1 || !m_toolRow2 || m_updatingToolBar) return;
    m_updatingToolBar = true;
    const int available = m_toolScroll->viewport()->width();
    // Arrangements from roomiest to tightest; the first that fits the viewport is kept.
    // If none fits, the tightest one stays and the thin scrollbar covers the rest.
    const auto apply = [&](bool inRow2, bool compact) {
        if (inRow2 != m_toolRightInRow2) {
            (m_toolRightInRow2 ? m_toolRow2 : m_toolRow1)->removeWidget(m_toolRight);
            (inRow2 ? m_toolRow2 : m_toolRow1)->addWidget(m_toolRight);
            m_toolRightInRow2 = inRow2;
        }
        m_toolSearch->setCompact(compact);
        // Nested layouts cache their minimum sizes: drop them all, or the compact search is not counted.
        m_toolRight->updateGeometry();
        if (m_toolRight->layout()) m_toolRight->layout()->invalidate();
        m_toolRow1->invalidate();
        m_toolRow2->invalidate();
        m_toolBar->layout()->invalidate();
        m_toolBar->layout()->activate();
        return m_toolBar->layout()->minimumSize().width() <= available;
    };
    if (!apply(false, false)) {
        if (!apply(false, true)) {
            if (!apply(true, false)) apply(true, true);
        }
    }
    m_updatingToolBar = false;
}

void MainWindow::setAutoVcv(bool on) {
    stopAudioWork();
    m_vbCache.setAutoVcv(on);
    for (auto& [dir, voice] : m_layerVoices) voice->cache.setAutoVcv(on);
    if (m_autoVcvBtn) m_autoVcvBtn->setChecked(on);
    m_synth.clearCache();
    refreshCrossfades();
    statusBar()->showMessage(on ? T("Auto VCV enabled.") : T("Auto VCV disabled (exact alias mode)."));
}

void MainWindow::setAutoEndings(bool releases, bool breaths) {
    stopAudioWork();
    m_settings.phonemizerReleases = releases;
    m_settings.phonemizerBreaths = breaths;
    m_settings.save();
    m_vbCache.setAutoEndings(releases, breaths);
    for (auto& [dir, voice] : m_layerVoices) voice->cache.setAutoEndings(releases, breaths);
    m_synth.clearCache();
    refreshCrossfades();
    statusBar()->showMessage(T("End of phrases: automatic R %1, automatic breath %2.")
                                 .arg(releases ? T("on") : T("off"), breaths ? T("on") : T("off")));
}

void MainWindow::setAutoStarts(bool on) {
    stopAudioWork();
    m_settings.phonemizerStarts = on;
    m_settings.save();
    m_vbCache.setAutoStarts(on);
    for (auto& [dir, voice] : m_layerVoices) voice->cache.setAutoStarts(on);
    m_synth.clearCache();
    refreshCrossfades();
    statusBar()->showMessage(T("Start of phrases: lead-in from silence (\"- k\") %1.").arg(on ? T("on") : T("off")));
}

void MainWindow::updateDurationLabel() {
    if (!m_durationBtn) return;
    // The piano roll is built after the toolbar; until then its default, 1/4, is the one shown.
    const int ticks = m_pianoRoll ? m_pianoRoll->defaultNoteLengthTicks() : core::kTicksPerBeat;
    // A fraction of the whole note: a quarter is 1/4, a whole note is 1.
    const double whole = static_cast<double>(ticks) / (core::kTicksPerBeat * 4.0);
    const QString text = whole >= 1.0 ? QStringLiteral("1") : QStringLiteral("1/%1").arg(qRound(1.0 / whole));
    m_durationBtn->setText(text + QStringLiteral("  ▾"));
}

void MainWindow::updatePhonemizerLabel() {
    if (!m_phonemizerBtn) return;
    const QString current = QString::fromStdString(m_project.phonemizer);
    m_phonemizerBtn->setText((current.isEmpty() ? T("Automatic") : current) + QStringLiteral("  ▾"));
}

void MainWindow::clearPitchOnSelected() {
    auto* n = m_pianoRoll->findNoteById(m_pianoRoll->selectedNoteId());
    if (!n) return;
    core::Note updated = *n;
    updated.pitchPoints.clear();
    updated.pitchBend.clear();
    m_pianoRoll->updateNote(updated);
}

void MainWindow::applyEnvelopeTool(EnvelopeTool tool) {
    auto notes = m_pianoRoll->notes();
    if (notes.empty()) return;
    // One note is always selected (the first one, after opening a file), so a single note does not
    // say the user wants to limit the edit: that takes two or more.
    std::unordered_set<int> selected(m_pianoRoll->selectedNoteIds().begin(), m_pianoRoll->selectedNoteIds().end());
    if (selected.size() < 2) selected.clear();
    const auto timings = [&]() { return m_synth.computeNoteTimings(m_project, core::withLayerPhonemizer(notes, m_project.activeTrack()), activeCache()); };

    QString message;
    switch (tool) {
    case EnvelopeTool::Acpt:
        message = T("ACPT: preutterance, overlap and STP written to %1 note(s).")
                      .arg(audio::applyAutoParameters(notes, timings(), selected));
        break;
    case EnvelopeTool::P2P3:
        message = T("P2P3: %1 crossfade(s) shaped.")
                      .arg(audio::shapeCrossfades(notes, timings(), audio::CrossfadePoints::P2P3, selected));
        break;
    case EnvelopeTool::P1P4:
        message = T("P1P4: %1 crossfade(s) shaped.")
                      .arg(audio::shapeCrossfades(notes, timings(), audio::CrossfadePoints::P1P4, selected));
        break;
    case EnvelopeTool::Opt: {
        audio::clearTimingParameters(notes, selected);
        // Worked out from the oto.ini lengths, not from ones the automatic option already optimized.
        const auto plain = m_synth.computeNoteTimings(m_project, core::withLayerPhonemizer(notes, m_project.activeTrack()),
                                                      activeCache(), false, false);
        audio::setCrossfadeLengths(notes, plain, audio::CrossfadeLength::Balanced, 0.0, selected);
        audio::shapeCrossfades(notes, timings(), audio::CrossfadePoints::P2P3, selected);
        message = crossfadeSummary(notes, selected);
        break;
    }
    case EnvelopeTool::Reset:
        for (auto& n : notes) {
            if (selected.empty() || selected.count(n.id)) n.envelope = core::Envelope{};
        }
        audio::clearTimingParameters(notes, selected);
        message = T("Envelopes and crossfades reset to default.");
        break;
    }
    m_pianoRoll->replaceNotes(std::move(notes)); // keeps the selection, for the next button
    onNotesChanged();
    statusBar()->showMessage(message);
}

QString MainWindow::crossfadeSummary(const std::vector<core::Note>& notes, const std::unordered_set<int>& selected) {
    int count = 0;
    double low = 1e9, high = 0.0;
    for (const auto& t : m_synth.computeNoteTimings(m_project, core::withLayerPhonemizer(notes, m_project.activeTrack()), activeCache())) {
        if (t.prevNoteId < 0 || t.prevNoteId == t.noteId || t.crossfadeInSec <= 0.0) continue;
        if (!selected.empty() && !selected.count(t.noteId)) continue;
        ++count;
        low = std::min(low, t.crossfadeInSec * 1000.0);
        high = std::max(high, t.crossfadeInSec * 1000.0);
    }
    if (count == 0) return T("No crossfade here: the notes must touch each other.");
    return T("%1 crossfade(s), from %2 to %3 ms.").arg(count).arg(std::lround(low)).arg(std::lround(high));
}

void MainWindow::changeCrossfades(audio::CrossfadeLength mode, double value, int onlyNoteId) {
    auto notes = m_pianoRoll->notes();
    if (notes.empty()) return;
    std::unordered_set<int> selected(m_pianoRoll->selectedNoteIds().begin(), m_pianoRoll->selectedNoteIds().end());
    if (onlyNoteId >= 0 && (selected.size() < 2 || !selected.count(onlyNoteId))) selected = {onlyNoteId};
    else if (selected.size() < 2) selected.clear();
    const auto timings = [&]() { return m_synth.computeNoteTimings(m_project, core::withLayerPhonemizer(notes, m_project.activeTrack()), activeCache()); };
    audio::setCrossfadeLengths(notes, timings(), mode, value, selected);
    if (m_settings.envelopeLink) {
        // The envelopes follow the new lengths, as when dragging one.
        auto changed = timings();
        std::erase_if(changed, [&](const audio::NoteTiming& t) { return !selected.empty() && !selected.count(t.noteId); });
        audio::shapeCrossfades(notes, changed, audio::CrossfadePoints::P2P3);
    }
    const QString message = crossfadeSummary(notes, selected);
    m_pianoRoll->replaceNotes(std::move(notes));
    onNotesChanged();
    statusBar()->showMessage(message);
}

void MainWindow::applyEnvelopePreset(audio::EnvelopePreset preset) {
    auto notes = m_pianoRoll->notes();
    const std::unordered_set<int> selected(m_pianoRoll->selectedNoteIds().begin(), m_pianoRoll->selectedNoteIds().end());
    const int count = audio::applyEnvelopePreset(notes, preset, core::tempoMapOf(m_project), selected);
    if (count == 0) {
        statusBar()->showMessage(T("Select the notes first."));
        return;
    }
    m_pianoRoll->replaceNotes(std::move(notes));
    onNotesChanged();
    statusBar()->showMessage(T("Envelope shape applied to %1 note(s).").arg(count));
}

void MainWindow::fillCrossfadeMenu(QMenu* menu, int onlyNoteId) {
    using Length = audio::CrossfadeLength;
    const auto add = [&](QMenu* to, const QString& text, Length mode, double value = 0.0) {
        to->addAction(text, this, [this, mode, value, onlyNoteId]() { changeCrossfades(mode, value, onlyNoteId); });
    };
    menu->addAction(m_optimizeAct); // on or off for the whole song
    add(menu, T("Automatic (no set length)"), Length::Automatic);
    menu->addSeparator();
    add(menu, T("Longer (+10 ms)"), Length::Change, 10.0);
    add(menu, T("Shorter (-10 ms)"), Length::Change, -10.0);
    add(menu, T("Hard Cut (5 ms)"), Length::Fixed, 5.0);
    auto* fixed = menu->addMenu(T("Fixed Length"));
    for (int ms : {15, 30, 50, 80, 120}) add(fixed, T("%1 ms").arg(ms), Length::Fixed, ms);
    fixed->addSeparator();
    fixed->addAction(T("Other..."), this, [this, onlyNoteId]() {
        bool ok = false;
        const double ms = QInputDialog::getDouble(this, T("Fixed Length"), T("Crossfade length (ms):"), 60.0, 5.0, 500.0, 0, &ok);
        if (ok) changeCrossfades(audio::CrossfadeLength::Fixed, ms, onlyNoteId);
    });
    auto* percent = menu->addMenu(T("Part of the Shorter Note"));
    for (int pct : {10, 20, 30, 40, 50}) add(percent, QStringLiteral("%1%").arg(pct), Length::Percent, pct);

    menu->addSeparator();
    auto* shape = menu->addMenu(T("Envelope of the Selected Notes"));
    using Preset = audio::EnvelopePreset;
    const std::pair<QString, Preset> presets[] = {
        {T("Flat"), Preset::Flat},           {T("Soft Attack"), Preset::SoftAttack},
        {T("Soft Ending"), Preset::SoftEnding}, {T("Crescendo"), Preset::Crescendo},
        {T("Decrescendo"), Preset::Decrescendo}, {T("Accent"), Preset::Accent}};
    for (const auto& [name, preset] : presets) {
        shape->addAction(name, this, [this, p = preset]() { applyEnvelopePreset(p); });
    }
}

void MainWindow::applyBatchLyrics() {
    const std::vector<std::string> words = core::splitLyrics(m_batchLyricEdit->text().toStdString());
    if (words.empty()) return;
    auto notes = m_pianoRoll->notes();
    if (notes.empty()) {
        int tick = 0, id = 1;
        const int len = m_lengthCombo ? m_lengthCombo->currentData().toInt() : 480;
        for (const auto& word : words) {
            core::Note n;
            n.id = id++;
            n.startTick = tick;
            n.lengthTicks = len;
            n.noteNum = 60;
            n.lyric = word;
            notes.push_back(n);
            tick += len;
        }
        m_pianoRoll->setNotes(std::move(notes));
        onNotesChanged();
        return;
    }
    const auto& selected = m_pianoRoll->selectedNoteIds();
    std::vector<core::Note*> targets;
    for (auto& n : notes) {
        if (selected.empty() || selected.count(n.id) > 0) targets.push_back(&n);
    }
    std::stable_sort(targets.begin(), targets.end(),
                     [](const core::Note* a, const core::Note* b) { return a->startTick < b->startTick; });
    const size_t count = std::min(words.size(), targets.size());
    for (size_t i = 0; i < count; ++i) {
        if (!words[i].empty()) targets[i]->lyric = words[i];
    }
    m_pianoRoll->replaceNotes(std::move(notes)); // keeps the selection, to go on editing
    onNotesChanged();
    statusBar()->showMessage(words.size() > count
        ? T("Lyrics written to %1 note(s); %2 left over: select more notes.").arg(count).arg(words.size() - count)
        : T("Lyrics written to %1 note(s).").arg(count));
}

void MainWindow::syncBatchLyrics() {
    const auto& selected = m_pianoRoll->selectedNoteIds();
    if (selected.empty()) {
        // Lyrics typed with nothing selected are meant for the whole layer: keep them.
        if (!m_batchLyricEdit->isModified()) m_batchLyricEdit->clear();
        return;
    }
    std::vector<const core::Note*> notes;
    for (const auto& n : m_pianoRoll->notes()) {
        if (selected.count(n.id) > 0) notes.push_back(&n);
    }
    std::stable_sort(notes.begin(), notes.end(),
                     [](const core::Note* a, const core::Note* b) { return a->startTick < b->startTick; });
    std::vector<std::string> lyrics;
    for (const auto* n : notes) lyrics.push_back(n->lyric);
    m_batchLyricEdit->setText(QString::fromStdString(core::joinLyrics(lyrics)));
    m_batchLyricEdit->setCursorPosition(0);
}

void MainWindow::onOpenSettings() { openSettingsAt({}); }

void MainWindow::openSettingsAt(const QString& tab) {
    SettingsDialog dlg(m_settings, m_features->isInstalled("hifisampler"), neuralResamplerReady(), this);
    if (!tab.isEmpty()) dlg.showTab(tab);
    connect(&dlg, &SettingsDialog::applied, this, [this, &dlg]() { takeSettings(dlg.settings()); });
    bool previewed = false;
    connect(&dlg, &SettingsDialog::colorThemePreview, this,
            [this, &previewed](const core::ColorTheme& theme, bool automatic) {
                previewed = true;
                showColorTheme(theme, automatic);
            });
    if (dlg.exec() != QDialog::Accepted) {
        if (previewed) applyColorTheme(); // a previewed theme (or edited colors) goes away
        return;
    }
    takeSettings(dlg.settings());
}

void MainWindow::takeSettings(const AppSettings& chosen) {
    const bool vstFoldersChanged =
        chosen.vst3Folders != m_settings.vst3Folders || chosen.vst3SystemFolders != m_settings.vst3SystemFolders;
    m_settings = chosen;
    m_settings.save();
    applySettings();
    if (vstFoldersChanged) {
        Vst3Catalog::instance().setFolders(m_settings.vst3Folders, m_settings.vst3SystemFolders);
        Vst3Catalog::instance().refresh(false);
    }
    if (!scanSingersFolder().isEmpty()) return; // the warning matters more than the summary below
    statusBar()->showMessage(T("Settings saved. Resampler: %1 | Wavtool: %2")
                                 .arg(QString::fromStdString(m_synth.resamplerName()))
                                 .arg(QString::fromStdString(m_synth.wavtoolName())));
}

void MainWindow::onPlayToggle() {
    if (m_playing) {
        onPause();
        return;
    }

    stopAudition();
    syncActiveTrackFromRoll();
    bool hasAnyNotes = false;
    for (const auto& t : m_project.tracks) {
        if (!t.notes.empty()) {
            hasAnyNotes = true;
            break;
        }
    }
    if (!hasAnyNotes) {
        statusBar()->showMessage(T("No notes to play."));
        return;
    }

    stopRenderThread();
    syncLayerVoices(); // the singers and phonemizers the layers name, before the render reads them
    syncTrackEffects(true);
    // A loop is rendered from its start, and played from the playhead when that is inside it.
    const int head = m_pianoRoll->playheadTick();
    const bool looping = m_loopOn && m_loopTo > m_loopFrom;
    const int resume = looping && (head < m_loopFrom || head >= m_loopTo) ? m_loopFrom : head;
    m_playStartTick = looping ? m_loopFrom : head;
    m_pianoRoll->setPlayheadTick(resume);
    m_lastPlaybackTick = resume;
    pushClicksToPlayer();
    const audio::StreamSetup setup = playbackSetup(resume, looping ? m_loopFrom : 0, looping ? m_loopTo : 0,
                                                   std::exchange(m_countInNext, false) && m_settings.countIn);
    if (!m_player.startStream(audio::SynthEngine::kDefaultSampleRate, 2, setup)) {
        QMessageBox::warning(this, T("Audio Error"), T("Failed to initialize audio device (PulseAudio/PipeWire/ALSA)."));
        return;
    }

    pushBackingToPlayer(); // from the tick where this playback starts
    startLayerMix();
    m_playing = true;
    m_playKey->setIconKind(IconKey::Icon::Pause);
    m_pianoRoll->setPlaybackActive(true);
    // One playhead step per frame of the screen (60 Hz, 120 Hz...), so the motion has no beat.
    const QScreen* screen = windowHandle() ? windowHandle()->screen() : QGuiApplication::primaryScreen();
    const double hz = screen ? screen->refreshRate() : 60.0;
    m_playTimer->setInterval(std::clamp(static_cast<int>(1000.0 / std::max(30.0, hz)), 4, 16));
    m_playTimer->start();
    updateDiscord();
    if (m_settings.followPlayhead) m_pianoRoll->followPlayhead(true);
    m_renderCancel.store(false, std::memory_order_release);
    // Comparar A/B: B plays with its own resampler and project flags; A is the current choice.
    const int wantedResampler = m_voiceCompareB ? m_settings.abResamplerMode : m_settings.resamplerMode;
    if (wantedResampler != m_installedResampler) installResampler(wantedResampler);
    core::Project projSnap = m_project;
    if (m_voiceCompareB) {
        projSnap.globalFlags = m_settings.abFlags.toStdString();
        for (auto& track : projSnap.tracks) track.globalFlags = projSnap.globalFlags;
    }
    const int startTick = m_playStartTick;
    m_renderProgress.reset();
    m_renderThread = std::thread([this, projSnap, startTick]() {
        m_synth.renderLayersStreaming(
            projSnap, m_vbCache, startTick, m_renderCancel,
            [this](size_t frames, const std::vector<std::span<const float>>& voices) {
                if (!m_renderCancel.load(std::memory_order_acquire)) m_player.pushLayerSamples(frames, voices);
            },
            &m_renderProgress, [this](const core::Track& track) -> audio::VoicebankCache& { return cacheForTrack(track); });
        m_player.finishStream();
    });
    statusBar()->showMessage(T("Playing (%1)...").arg(QString::fromStdString(m_synth.resamplerName())));
}

int MainWindow::currentPlaybackTick() const {
    const double elapsedSec = m_player.currentFrame() / std::max(1, m_player.sampleRate());
    const core::TempoMap tempo = core::tempoMapOf(m_project);
    return static_cast<int>(tempo.ticksAt(tempo.secondsAt(m_playStartTick) + elapsedSec));
}

void MainWindow::haltPlayback() {
    stopAudition();
    m_playing = false;
    m_playKey->setIconKind(IconKey::Icon::Play);
    m_pianoRoll->setPlaybackActive(false);
    m_playTimer->stop();
    updateDiscord();
    stopRenderThread();
    m_player.stop();
    m_renderBarHideTimer->stop();
    m_renderOverlay->hide();
    m_renderProgress.reset();
    resumeWork();
    updateSingerLook(); // back to the selected note
}

void MainWindow::onPause() {
    if (!m_playing) return;
    const int tick = currentPlaybackTick(); // read before the device is stopped
    haltPlayback();
    m_playStartTick = tick;
    m_pianoRoll->setPlayheadTick(tick);
    const double sec = core::tempoMapOf(m_project).secondsAt(tick);
    statusBar()->showMessage(T("Paused at %1:%2")
                                 .arg(static_cast<int>(sec) / 60)
                                 .arg(QString::number(std::fmod(sec, 60.0), 'f', 2).rightJustified(5, '0')));
}

void MainWindow::onStop() {
    haltPlayback();
    m_playStartTick = 0;
    m_pianoRoll->setPlayheadTick(0);
    if (m_settings.followPlayhead) m_pianoRoll->followPlayhead(true);
    statusBar()->showMessage(T("Stopped."));
}

void MainWindow::updateDiscord() {
    if (!m_discord || !m_discord->isEnabled()) return;
    PresenceOptions options;
    options.showProject = m_settings.discordShowProject;
    options.showSinger = m_settings.discordShowSinger;
    options.showStats = m_settings.discordShowStats;
    options.showResampler = m_settings.discordShowResampler;
    options.showButton = m_settings.discordShowButton;
    options.timer = m_settings.discordTimer;
    m_discord->setOptions(options);

    PresenceInfo info;
    if (m_exporting) info.activity = PresenceActivity::Exporting;
    else if (m_pages && m_pages->currentWidget() != m_editorPage) info.activity = PresenceActivity::Start;
    else if (m_otoEditor && m_otoEditor->isVisible()) info.activity = PresenceActivity::EditingBank;
    else if (m_playing) info.activity = PresenceActivity::Playing;
    else info.activity = PresenceActivity::Editing;

    info.project = m_projectPath.isEmpty() ? QString() : QFileInfo(m_projectPath).fileName();
    if (m_discordProjectPath != m_projectPath) { // another project: its own "since"
        m_discordProjectPath = m_projectPath;
        m_discordProjectSince = QDateTime::currentSecsSinceEpoch();
    }
    info.projectSinceSecs = m_discordProjectSince;
    const core::Voicebank& vb = voicebankForTrack(m_project.activeTrack());
    info.singer = QString::fromStdString(vb.name);
    int endTick = 0;
    for (const core::Track& track : m_project.tracks) {
        info.notes += static_cast<int>(track.notes.size());
        for (const core::Note& note : track.notes) endTick = std::max(endTick, note.startTick + note.lengthTicks);
    }
    info.layers = static_cast<int>(m_project.tracks.size());
    info.bpm = m_project.tempo;
    info.resampler = QString::fromStdString(m_synth.resamplerName());
    if (info.activity == PresenceActivity::Playing) {
        const core::TempoMap tempo = core::tempoMapOf(m_project);
        info.positionSec = tempo.secondsAt(currentPlaybackTick());
        info.lengthSec = tempo.secondsAt(endTick);
    }
    const QString language = m_settings.language.isEmpty() ? QLocale::system().name() : m_settings.language;
    info.portuguese = language.startsWith(QLatin1String("pt"));
    m_discord->setInfo(info);
}

void MainWindow::onPlaybackTick() {
    if (!m_player.isPlaying()) {
        onStop();
        return;
    }
    updateLayerMix(); // whatever changed it: a knob, a button, undo
    updateRenderProgress();
    const int tick = currentPlaybackTick();
    m_pianoRoll->setPlayheadTick(tick);
    // Back at the loop's start the view has to jump there, not only follow on.
    const bool wrapped = tick < std::exchange(m_lastPlaybackTick, tick);
    if (m_settings.followPlayhead && !m_minimap->isDragging() && !m_arrangement->isDragging()) m_pianoRoll->followPlayhead(wrapped);
    m_arrangement->syncWithRoll();
    m_minimap->syncWithRoll(); // now, so that both are drawn in the same frame
    updateSingerLook();
}

void MainWindow::onNoteSelected(int noteId) {
    syncInspectorFromNote(noteId);
    updateSingerLook();
}

void MainWindow::refreshCrossfades() {
    if (!m_pianoRoll) return;
    std::unordered_map<int, PianoRollWidget::NoteAlias> aliases;
    const bool hasVoice = !activeCache().isEmpty();
    m_noteTimings.clear();
    // Locating the sounds of a whole song takes a while the first time: the analysis does that.
    const bool phonemes = m_phonemesReady && (m_pianoRoll->hasLane(PianoRollWidget::ParamMode::Phonemes) ||
                                              m_pianoRoll->hasLane(PianoRollWidget::ParamMode::PhonemesVc));
    if (!hasVoice) m_pianoRoll->setPhonemes({}, {});
    const auto timings = m_synth.computeNoteTimings(m_project, activeNotesForEngine(), activeCache(), phonemes);
    if (phonemes) showPhonemes(timings);
    m_sungAliases.clear();
    // A note with a transition comes twice: its own sound is the last one.
    if (hasVoice) {
        for (const auto& t : timings) m_sungAliases[t.noteId] = {t.alias, t.wavFile};
    }
    for (const auto& t : timings) {
        if (hasVoice) {
            // A note with a VC transition comes twice: the transition, then the note itself.
            auto& a = aliases[t.noteId];
            const auto* note = t.sampled ? nullptr : m_pianoRoll->findNoteById(t.noteId);
            const QString name = QString::fromStdString(note ? note->lyric : t.alias);
            // The folder prefix of multi-pitch banks ("F4_か" in F4/) would fill short notes.
            QString shortName = name;
            const QString prefix = QString::fromStdString(t.wavFile).section('/', 0, 0) + '_';
            if (name.startsWith(prefix) && name.size() > prefix.size()) shortName = name.mid(prefix.size());
            a.label = shortName; // under the note only its own; the transition is in the details
            a.detail += (a.detail.isEmpty() ? QString() : QStringLiteral("\n")) +
                (t.sampled ? QStringLiteral("%1  (%2)").arg(name, QString::fromStdString(t.wavFile))
                           : T("Not in the voicebank: the built-in vowel sings it"));
            a.missing = a.missing || !t.sampled;
            for (int id : t.tiedNoteIds) aliases[id] = {QStringLiteral("…"), T("Holds %1").arg(name), false};
        }
        auto [timing, added] = m_noteTimings.try_emplace(t.noteId);
        if (added) timing->second.overlapMs = (t.crossfadeInSec > 0.0 ? t.crossfadeInSec : t.overlapSec) * 1000.0;
        if (!t.ending) timing->second.preutterMs = t.preutterSec * 1000.0;
    }
    showCrossfades(timings);
    showEnvelopes(timings);
    showGhosts(timings);
    m_pianoRoll->setNoteAliases(std::move(aliases));
    syncAliasLabel();
    syncTimingFields();
    scheduleAnalysis();
    updateSingerLook(); // a lyric or a color may have changed
}

void MainWindow::showCrossfades(const std::vector<audio::NoteTiming>& timings) {
    const core::TempoMap tempo = core::tempoMapOf(m_project);
    std::vector<PianoRollWidget::Crossfade> out;
    for (const auto& t : timings) {
        // Between a transition and its own syllable there is nothing to edit.
        if (t.prevNoteId < 0 || t.prevNoteId == t.noteId || t.crossfadeInSec <= 0.0) continue;
        PianoRollWidget::Crossfade xf;
        xf.prevNoteId = t.prevNoteId;
        xf.nextNoteId = t.noteId;
        xf.startTick = tempo.ticksAt(t.actualStartSec);
        xf.endTick = tempo.ticksAt((t.actualStartSec + t.crossfadeInSec));
        xf.explicitLength = t.explicitOverlap;
        out.push_back(xf);
    }
    m_pianoRoll->setCrossfades(std::move(out));
}

void MainWindow::showEnvelopes(const std::vector<audio::NoteTiming>& timings) {
    const core::TempoMap tempo = core::tempoMapOf(m_project);
    std::vector<PianoRollWidget::EnvelopeLine> lines;
    for (const auto& t : timings) {
        std::vector<int> ids{t.noteId};
        ids.insert(ids.end(), t.tiedNoteIds.begin(), t.tiedNoteIds.end());
        double from = tempo.ticksAt(t.actualStartSec);
        for (size_t i = 0; i < ids.size(); ++i) {
            const core::Note* note = m_pianoRoll->findNoteById(ids[i]);
            const core::Note* next = i + 1 < ids.size() ? m_pianoRoll->findNoteById(ids[i + 1]) : nullptr;
            if (!note) continue;
            const double start = note->startTick;
            const double to = next ? next->startTick : tempo.ticksAt(t.actualEndSec);
            PianoRollWidget::EnvelopeLine line{note->id, {}, from - start, to - start};
            for (const auto& pt : t.envelope) {
                line.points.emplace_back(tempo.ticksAt((t.actualStartSec + pt.timeMs / 1000.0)) - start, pt.value);
            }
            lines.push_back(std::move(line));
            from = to;
        }
    }
    m_pianoRoll->setEnvelopeLines(std::move(lines));
}

void MainWindow::showGhosts(const std::vector<audio::NoteTiming>& timings) {
    const core::TempoMap tempo = core::tempoMapOf(m_project);
    std::vector<PianoRollWidget::Ghost> ghosts;
    for (size_t k = 0; k + 1 < timings.size(); ++k) {
        const auto& t = timings[k];
        // Two items for one note: the first is the transition that comes into it.
        if (timings[k + 1].noteId != t.noteId) continue;
        const core::Note* note = m_pianoRoll->findNoteById(t.noteId);
        if (!note) continue;
        const double start = note->startTick;
        ghosts.push_back({t.noteId, QString::fromStdString(t.alias), tempo.ticksAt(t.actualStartSec) - start,
                          tempo.ticksAt(t.actualEndSec) - start, !t.sampled});
    }
    m_pianoRoll->setGhosts(std::move(ghosts));
    syncNoteExtras(); // the automatic transition shown in the Note page
}

void MainWindow::showPhonemes(const std::vector<audio::NoteTiming>& timings) {
    const core::TempoMap tempo = core::tempoMapOf(m_project);
    std::vector<PianoRollWidget::Phoneme> sounds;
    std::vector<PianoRollWidget::PhonemeHandle> handles;
    for (const auto& t : timings) {
        // A sample before the note's own (a VC transition) goes to the Phonemes (VC) lane, as the engine
        // lays it out: from its end, towards the note.
        const bool vc = !t.ending && t.part % 100 != 0;
        for (const auto& s : t.phonemes) {
            sounds.push_back({t.noteId, s.kind, QString::fromStdString(s.label), s.lead,
                              tempo.ticksAt(s.startSec), tempo.ticksAt(s.endSec), vc});
        }
        for (const auto& h : t.handles) {
            handles.push_back({t.noteId, h.kind, tempo.ticksAt(h.timeSec), tempo.ticksAt(h.edgeSec), h.naturalMs, h.part, vc});
        }
    }
    m_pianoRoll->setPhonemes(std::move(sounds), std::move(handles));
}

void MainWindow::toggleVibratoOnSelection() {
    const auto& selected = m_pianoRoll->selectedNoteIds();
    if (selected.empty()) {
        statusBar()->showMessage(T("Select notes to add vibrato."));
        return;
    }
    std::vector<core::Note> notes = m_pianoRoll->notes();
    const bool allOn = std::all_of(notes.begin(), notes.end(), [&selected](const core::Note& n) {
        return selected.count(n.id) == 0 || core::hasVibrato(n);
    });
    for (auto& n : notes) {
        if (selected.count(n.id)) core::setVibrato(n, !allOn);
    }
    m_pianoRoll->replaceNotes(std::move(notes)); // keeps the selection
    onNotesChanged(); // one undo step
}

void MainWindow::onNoteAuditionRequested(const core::Note& note) {
    if (m_playing || !m_settings.auditionOnClick) return;
    if (note.lyric == "R" || note.lyric == "r" || note.lyric.empty()) return;
    core::Note preview = note;
    if (core::isContinuationLyric(note.lyric)) {
        // Play the vowel this note is holding.
        std::vector<core::Note> sorted = m_pianoRoll->notes();
        std::stable_sort(sorted.begin(), sorted.end(),
                         [](const core::Note& a, const core::Note& b) { return a.startTick < b.startTick; });
        size_t i = 0;
        while (i < sorted.size() && sorted[i].id != note.id) ++i;
        while (core::isTiedToPrevious(sorted, i, core::tempoMapOf(m_project))) --i;
        if (i < sorted.size()) {
            const std::string vowel = core::extractTrailingVowel(sorted[i].lyric);
            preview.lyric = vowel.empty() ? sorted[i].lyric : vowel;
        }
    }
    // Held: it sounds until the button is let go (releaseHeldAudition), and a drag to another pitch
    // plays the new one.
    auditionNote(preview, kHeldAuditionMs, true);
}

void MainWindow::releaseHeldAudition() {
    if (!m_holdingAudition) return;
    m_holdingAudition = false;
    // A quick click still sounds a moment, as before.
    const int gen = ++m_auditionGeneration;
    const qint64 left = std::max<qint64>(0, kShortAuditionMs - m_auditionClock.elapsed());
    QTimer::singleShot(static_cast<int>(left), this, [this, gen]() {
        if (gen == m_auditionGeneration && !m_playing) m_player.fadeOutBuffer(60.0);
    });
}

void MainWindow::auditionNote(const core::Note& note, double maxMs, bool held) {
    if (m_playing || note.lyric == "R" || note.lyric == "r" || note.lyric.empty()) return;
    stopAudition();
    ++m_auditionGeneration;
    // Only while the button is down: a release that came first (a quick click) leaves it short.
    held = held && (QGuiApplication::mouseButtons() & Qt::LeftButton);
    if (held) {
        if (!m_holdingAudition) m_auditionClock.start();
        m_holdingAudition = true;
    }
    auto& track = m_project.activeTrack();
    core::Note sung = note;
    if (sung.phonemizer.empty()) sung.phonemizer = track.phonemizer;
    requestAudition({sung, {}, &cacheForTrack(track), maxMs, held ? maxMs : 0.0, held, m_auditionGeneration});
}

void MainWindow::requestAudition(AuditionJob job) {
    // Only what the preview reads of the project: its tempo and flags, not the notes.
    job.project = m_project;
    for (auto& t : job.project.tracks) t.notes.clear();
    if (m_settings.resamplerMode == 2) stopWork(); // an external program may not run twice at once
    std::lock_guard lock(m_auditionMutex);
    m_auditionPending = std::move(job);
    if (m_auditionRunning) return; // the worker takes it when it is done with the one it has
    if (m_auditionThread.joinable()) m_auditionThread.join(); // finished: it cleared m_auditionRunning
    m_auditionRunning = true;
    m_auditionThread = std::thread([this]() {
        for (;;) {
            AuditionJob next;
            {
                std::lock_guard lock(m_auditionMutex);
                if (!m_auditionPending) {
                    m_auditionRunning = false;
                    return;
                }
                next = std::move(*m_auditionPending);
                m_auditionPending.reset();
            }
            auto rendered = m_synth.renderNotePreview(next.note, next.project, *next.cache, next.maxMs, next.minMs);
            QMetaObject::invokeMethod(this, [this, gen = next.generation, held = next.held,
                                             samples = std::move(rendered.samples), rate = rendered.sampleRate]() mutable {
                if (m_settings.resamplerMode == 2) resumeWork();
                if (gen != m_auditionGeneration || m_playing) return; // a newer click, or the song plays
                m_player.playBuffer(std::move(samples), rate);
                // Let go before it was ready (a quick click): it still sounds only a moment.
                if (held && !m_holdingAudition) {
                    QTimer::singleShot(kShortAuditionMs, this, [this, gen]() {
                        if (gen == m_auditionGeneration && !m_playing) m_player.fadeOutBuffer(60.0);
                    });
                }
            }, Qt::QueuedConnection);
        }
    });
}

void MainWindow::waitAudition() {
    {
        std::lock_guard lock(m_auditionMutex);
        m_auditionPending.reset();
    }
    if (m_auditionThread.joinable()) m_auditionThread.join();
    ++m_auditionGeneration; // what it posted is not played
}

void MainWindow::onKeyAuditionRequested(int midiNote) {
    if (m_playing || !m_settings.auditionOnClick) return;
    core::Note n;
    n.noteNum = midiNote;
    n.lyric = "a";
    n.lengthTicks = 240;
    stopAudition();
    n.phonemizer = m_project.activeTrack().phonemizer;
    ++m_auditionGeneration;
    const bool held = QGuiApplication::mouseButtons() & Qt::LeftButton;
    if (held) {
        m_auditionClock.start();
        m_holdingAudition = true;
    }
    requestAudition({n, {}, &activeCache(), held ? kHeldAuditionMs : 200.0, held ? kHeldAuditionMs : 0.0, held,
                     m_auditionGeneration});
}

} // namespace utau::ui

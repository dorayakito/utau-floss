// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// The menu bar, and the commands it gives to the command palette.
#include "ui/mainwindow/MainWindow.hpp"
#include "UtauVersion.hpp"
#include "ui/dialogs/ColorThemeEditor.hpp"
#include "ui/app/PhoneSupport.hpp"
#include "ui/dialogs/CommandPalette.hpp"
#include "ui/app/RedoKey.hpp"
#include "ui/app/Translator.hpp"
#include "ui/widgets/MetalToolBar.hpp"
#include "ui/pianoroll/MinimapWidget.hpp"
#include "ui/pianoroll/PianoRollWidget.hpp"

#include <QTimer>
#include <QPushButton>
#include <QVBoxLayout>
#include <QTextBrowser>
#include <QDialogButtonBox>
#include <QDialog>
#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QActionGroup>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QHash>
#include <QInputDialog>
#include <QRegularExpression>
#include <QStatusBar>

#include <vector>
#include <functional>

namespace utau::ui {

void MainWindow::setupMenuBar() {
    // In the window, over the toolbar, with the name of the file.
    menuBar()->setNativeMenuBar(false);
    menuBar()->setFixedHeight(28);
    menuBar()->setFont(uiFont(12.5));
    m_fileLabel = new QLabel(menuBar());
    m_fileLabel->setFont(uiFont(12.5));
    m_fileLabel->setObjectName("dim");
    m_fileLabel->setAttribute(Qt::WA_TransparentForMouseEvents);
    menuBar()->installEventFilter(this);
    buildFileMenu();
    buildEditMenu();
    buildViewMenu();
    buildPlaybackMenu();
    buildNotesMenu();
    buildVoiceMenu();
    buildToolsMenu();
    buildFeaturesMenu();
    buildHelpMenu();
}

void MainWindow::buildFileMenu() {
    // Projects first, then what comes in and goes out, so the files a song is made of sit together.
    auto* fileMenu = menuBar()->addMenu(T("&File"));
    fileMenu->addAction(T("&New Project"), QKeySequence::New, this, &MainWindow::onNewProject);
    fileMenu->addAction(T("&Open Project..."), QKeySequence::Open, this, &MainWindow::onOpenProject);
    m_recentMenu = fileMenu->addMenu(T("&Recent Projects"));
    refreshRecentMenu();
    fileMenu->addSeparator();
    fileMenu->addAction(T("&Save Project"), QKeySequence::Save, this, &MainWindow::onSaveProject);
    fileMenu->addAction(T("Save &As..."), QKeySequence::SaveAs, this, &MainWindow::onSaveProjectAs);
    fileMenu->addSeparator();
    fileMenu->addAction(T("&Import Project (UtaFormatix formats)..."), this, &MainWindow::onImportUstx);
    fileMenu->addAction(T("Import &Instrumental..."), this, &MainWindow::onImportBacking);
    fileMenu->addAction(T("&Export Audio..."), QKeySequence(Qt::CTRL | Qt::Key_E), this, &MainWindow::onExportWav);
    fileMenu->addSeparator();
    fileMenu->addAction(T("E&xit"), QKeySequence::Quit, this, &QWidget::close);
}

void MainWindow::buildEditMenu() {
    auto* editMenu = menuBar()->addMenu(T("&Edit"));
    editMenu->addAction(T("&Undo"), QKeySequence::Undo, this, &MainWindow::onUndo);
    editMenu->addAction(T("&Redo"), this, &MainWindow::onRedo)->setShortcuts(redoShortcuts());
    editMenu->addSeparator();
    editMenu->addAction(T("Cu&t"), QKeySequence::Cut, this, [this]() { m_pianoRoll->cutSelected(); });
    editMenu->addAction(T("&Copy"), QKeySequence::Copy, this, [this]() { m_pianoRoll->copySelected(); });
    editMenu->addAction(T("&Paste"), QKeySequence::Paste, this, [this]() { m_pianoRoll->pasteClipboard(); });
    editMenu->addAction(T("&Duplicate"), QKeySequence(Qt::CTRL | Qt::Key_D), this, [this]() { m_pianoRoll->duplicateSelected(); });
    editMenu->addAction(T("&Delete Selected"), QKeySequence::Delete, this, [this]() { m_pianoRoll->deleteSelectedNote(); });
    editMenu->addSeparator();
    editMenu->addAction(T("Select &All"), QKeySequence::SelectAll, this, [this]() { m_pianoRoll->selectAll(); });
    editMenu->addSeparator();
    m_stepInputAct = editMenu->addAction(T("Step Input from MIDI Keyboard"));
    m_stepInputAct->setCheckable(true);
    m_stepInputAct->setToolTip(T("Each key of the MIDI keyboard writes a note at the playhead"));
    connect(m_stepInputAct, &QAction::toggled, this, [this](bool on) {
        if (!on) {
            statusBar()->showMessage(T("Step input off."));
        } else if (m_settings.midiKeyboard.isEmpty()) {
            statusBar()->showMessage(T("Step input on. Choose the keyboard in Settings > Audio."));
        } else {
            statusBar()->showMessage(T("Step input on: each key writes a note at the playhead."));
        }
    });
}

void MainWindow::buildViewMenu() {
    // How the window looks: zoom, colors, and the panels around the piano roll.
    auto* viewMenu = menuBar()->addMenu(T("&View"));
    viewMenu->addAction(T("Zoom In"), QKeySequence::ZoomIn, this, [this]() {
        m_pianoRoll->setHorizontalZoom(m_pianoRoll->horizontalZoom() * 1.25);
    });
    viewMenu->addAction(T("Zoom Out"), QKeySequence::ZoomOut, this, [this]() {
        m_pianoRoll->setHorizontalZoom(m_pianoRoll->horizontalZoom() / 1.25);
    });
    viewMenu->addSeparator();
    auto* themeMenu = viewMenu->addMenu(T("Theme"));
    // Hovering a theme shows it for a moment; closing the menu without a choice brings the saved one back.
    m_themePreviewTimer = new QTimer(this);
    m_themePreviewTimer->setSingleShot(true);
    m_themePreviewTimer->setInterval(40); // sweeping down the list does not restyle the window at every row
    connect(m_themePreviewTimer, &QTimer::timeout, this, [this]() {
        if (m_themePreviewName != m_shownColorTheme)
            showColorTheme(findColorTheme(m_themePreviewName), m_themePreviewName.isEmpty());
    });
    connect(themeMenu, &QMenu::aboutToHide, this, [this]() {
        m_themePreviewTimer->stop();
        // Later, so a theme that was clicked is saved first and stays.
        QTimer::singleShot(0, this, [this]() {
            if (m_shownColorTheme != m_settings.colorTheme) applyColorTheme();
        });
    });
    connect(themeMenu, &QMenu::aboutToShow, this, [this, themeMenu]() {
        themeMenu->clear();
        const auto add = [&](const QString& title, const QString& name) {
            auto* act = themeMenu->addAction(QString(title).replace('&', "&&"), this, [this, name]() {
                m_themePreviewTimer->stop();
                m_settings.colorTheme = name;
                m_settings.save();
                if (m_shownColorTheme != name) applyColorTheme();
            });
            act->setCheckable(true);
            act->setChecked(m_settings.colorTheme == name);
            connect(act, &QAction::hovered, this, [this, name]() {
                m_themePreviewName = name;
                m_themePreviewTimer->start();
            });
        };
        add(T("Automatic (light/dark from system)"), QString());
        const auto themes = allColorThemes();
        for (const bool dark : {false, true}) {
            themeMenu->addSeparator();
            themeMenu->addAction(dark ? T("Dark themes") : T("Light themes"))->setEnabled(false); // a heading
            for (const auto& theme : themes) {
                if (theme.isDark() == dark) add(colorThemeTitle(theme), QString::fromStdString(theme.name));
            }
        }
    });
    themeMenu->addAction(T("Automatic (light/dark from system)")); // some platforms do not open an empty menu
    addPortraitMenu(viewMenu);
    viewMenu->addSeparator();
    auto* minimapAct = viewMenu->addAction(T("Minimap"));
    m_minimapAct = minimapAct;
    minimapAct->setCheckable(true);
    minimapAct->setChecked(m_settings.showMinimap);
    followSetting(minimapAct, &AppSettings::showMinimap);
    connect(minimapAct, &QAction::toggled, this, [this](bool on) {
        m_settings.showMinimap = on;
        m_settings.save();
        syncArrangement();
    });
    auto* aliasAct = viewMenu->addAction(T("Aliases Under Notes"));
    aliasAct->setCheckable(true);
    aliasAct->setChecked(m_settings.showAliases);
    followSetting(aliasAct, &AppSettings::showAliases);
    connect(aliasAct, &QAction::toggled, this, [this](bool on) {
        m_settings.showAliases = on;
        m_settings.save();
        m_pianoRoll->setShowAliases(on);
    });
    auto* arrangementAct = viewMenu->addAction(T("Layers above the piano roll"));
    arrangementAct->setCheckable(true);
    arrangementAct->setChecked(m_settings.showArrangement);
    followSetting(arrangementAct, &AppSettings::showArrangement);
    connect(arrangementAct, &QAction::toggled, this, [this](bool on) {
        m_settings.showArrangement = on;
        m_settings.save();
        syncArrangement();
    });
    viewMenu->addSeparator();
    viewMenu->addAction(T("Layer Effects..."), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F), this,
                        [this]() { openEffects(m_project.activeTrackIndex); });
    viewMenu->addAction(T("Previous Layer"), QKeySequence(Qt::ALT | Qt::Key_Up), this, [this]() { stepLayer(-1); });
    viewMenu->addAction(T("Next Layer"), QKeySequence(Qt::ALT | Qt::Key_Down), this, [this]() { stepLayer(1); });
}

void MainWindow::buildPlaybackMenu() {
    // Playing, and how the view keeps up with the playhead.
    auto* playMenu = menuBar()->addMenu(T("&Playback"));
    // Their keys (Space) are bound in the piano roll.
    playMenu->addAction(T("Play / Pause"), this, &MainWindow::onPlayPressed);
    playMenu->addAction(T("Stop"), this, &MainWindow::onStop);
    addTransportActions(playMenu);
    playMenu->addSeparator();
    auto* followAct = playMenu->addAction(T("Follow Playhead"));
    followAct->setCheckable(true);
    followAct->setChecked(m_settings.followPlayhead);
    followSetting(followAct, &AppSettings::followPlayhead);
    followAct->setShortcut(QKeySequence(Qt::Key_F));
    connect(followAct, &QAction::toggled, this, [this](bool on) {
        m_settings.followPlayhead = on;
        m_settings.save();
        if (on && m_playing) m_pianoRoll->followPlayhead(true);
        statusBar()->showMessage(on ? T("Follow playhead: on") : T("Follow playhead: off"));
    });
    auto* continuousAct = playMenu->addAction(T("Continuous Scroll"));
    continuousAct->setCheckable(true);
    continuousAct->setChecked(m_settings.followContinuous);
    followSetting(continuousAct, &AppSettings::followContinuous);
    continuousAct->setToolTip(T("Off: scroll a page at a time"));
    connect(continuousAct, &QAction::toggled, this, [this](bool on) {
        m_settings.followContinuous = on;
        m_settings.save();
        m_pianoRoll->setFollowContinuous(on);
        if (m_playing && m_settings.followPlayhead) m_pianoRoll->followPlayhead(true);
    });
    auto* verticalAct = playMenu->addAction(T("Follow vertically"));
    verticalAct->setCheckable(true);
    verticalAct->setChecked(m_settings.followVertical);
    followSetting(verticalAct, &AppSettings::followVertical);
    verticalAct->setToolTip(T("Scroll up and down to keep the sounding note in view during playback"));
    connect(verticalAct, &QAction::toggled, this, [this](bool on) {
        m_settings.followVertical = on;
        m_settings.save();
        m_pianoRoll->setFollowVertical(on);
        if (m_playing && m_settings.followPlayhead) m_pianoRoll->followPlayhead(true);
    });
    // How fast the camera glides after the playhead, in the order of the settings.
    auto* smoothMenu = playMenu->addMenu(T("Camera smoothness"));
    auto* smoothGroup = new QActionGroup(smoothMenu);
    m_followActs = {followAct, continuousAct, verticalAct, smoothMenu->menuAction()};
    smoothGroup->setExclusive(true);
    const QStringList names = {T("Instant"), T("Smooth"), T("Very smooth"), T("Slow")};
    for (int i = 0; i < names.size(); ++i) {
        auto* act = smoothMenu->addAction(names[i]);
        act->setCheckable(true);
        act->setChecked(m_settings.followSmoothing == i);
        smoothGroup->addAction(act);
        m_settingSyncs.push_back([this, act, i]() { if (m_settings.followSmoothing == i) act->setChecked(true); });
        connect(act, &QAction::triggered, this, [this, i]() {
            m_settings.followSmoothing = i;
            m_settings.save();
            m_pianoRoll->setFollowSmoothing(PianoRollWidget::followTauForLevel(i));
        });
    }
}

void MainWindow::askBatchLyrics() {
    bool ok = false;
    const QString text = QInputDialog::getText(this, T("Lyrics in Batch"),
        T("Lyrics of the selected notes, in order (quote lyrics with spaces):"),
        QLineEdit::Normal, m_batchLyricEdit->text(), &ok);
    if (!ok) return;
    m_batchLyricEdit->setText(text);
    applyBatchLyrics();
}

void MainWindow::buildNotesMenu() {
    // What is done to the notes: how they are drawn, their lyrics, pitch, vibrato and envelopes.
    auto* notesMenu = menuBar()->addMenu(T("&Notes"));
    auto* mode2Act = notesMenu->addAction(T("Mode2"), this, [this]() { m_mode2Check->toggle(); });
    mode2Act->setCheckable(true);
    connect(notesMenu, &QMenu::aboutToShow, this, [this, mode2Act]() { mode2Act->setChecked(m_mode2Check->isChecked()); });
    auto* lengthMenu = notesMenu->addMenu(T("Default Note Length"));
    connect(lengthMenu, &QMenu::aboutToShow, this, [this, lengthMenu]() {
        lengthMenu->clear();
        for (int i = 0; i < m_lengthCombo->count(); ++i) {
            auto* act = lengthMenu->addAction(m_lengthCombo->itemText(i), this, [this, i]() { m_lengthCombo->setCurrentIndex(i); });
            act->setCheckable(true);
            act->setChecked(i == m_lengthCombo->currentIndex());
        }
    });
    notesMenu->addSeparator();
    notesMenu->addAction(T("Lyrics in Batch..."), this, &MainWindow::askBatchLyrics);
    notesMenu->addAction(T("Auto &Vibrato (Selected)"), this, &MainWindow::applyAutoVibratoToSelected);
    // Their keys (G, Shift+G) are bound in the piano roll.
    notesMenu->addAction(T("Add Mode2 Nodes (G)"), this, &MainWindow::applyMode2PointsToSelected);
    notesMenu->addAction(T("Clear Pitch (Shift+G)"), this, &MainWindow::clearPitchOnSelected);
    notesMenu->addSeparator();
    auto* envMenu = notesMenu->addMenu(T("&Envelopes"));
    envMenu->addAction(T("Write Automatic Parameters (ACPT)"), this, [this]() { applyEnvelopeTool(EnvelopeTool::Acpt); });
    envMenu->addAction(T("Crossfade with P2 and P3 (P2P3)"), this, [this]() { applyEnvelopeTool(EnvelopeTool::P2P3); });
    envMenu->addAction(T("Crossfade with P1 and P4 (P1P4)"), this, [this]() { applyEnvelopeTool(EnvelopeTool::P1P4); });
    envMenu->addAction(T("Optimize Crossfades (OPT)"), this, [this]() { applyEnvelopeTool(EnvelopeTool::Opt); });
    m_optimizeAct = new QAction(T("Optimize for the Note Lengths"), this);
    m_optimizeAct->setCheckable(true);
    m_optimizeAct->setChecked(m_settings.optimizeCrossfades);
    m_optimizeAct->setToolTip(T("Each crossfade without a set length follows the lengths of its two notes, at every edit."));
    connect(m_optimizeAct, &QAction::triggered, this, [this](bool on) {
        m_settings.optimizeCrossfades = on;
        m_settings.save();
        stopAudioWork();
        m_synth.setOptimizeCrossfades(on);
        refreshCrossfades();
        resumeWork();
        statusBar()->showMessage(on ? T("Crossfades follow the note lengths.") : T("Crossfades follow the oto.ini."));
    });
    fillCrossfadeMenu(envMenu->addMenu(T("Crossfade")));
    envMenu->addSeparator();
    envMenu->addAction(T("Reset Envelopes"), this, [this]() { applyEnvelopeTool(EnvelopeTool::Reset); });
    notesMenu->addSeparator();
    notesMenu->addAction(T("Global Flags..."), this, [this]() {
        bool ok = false;
        const QString text = QInputDialog::getText(this, T("Global Flags"),
            T("Flags applied to the whole project, e.g. g10B20:"), QLineEdit::Normal, m_globalFlagsEdit->text(), &ok);
        if (ok) m_globalFlagsEdit->setText(text);
    });
}

void MainWindow::buildVoiceMenu() {
    // The voicebank, and how lyrics become its aliases.
    auto* voiceMenu = menuBar()->addMenu(T("Voi&ce"));
    voiceMenu->addAction(T("Load &Voicebank Folder..."), this, &MainWindow::onLoadVoicebankDir);
    voiceMenu->addAction(T("Load &oto.ini..."), this, &MainWindow::onLoadOtoIni);
    voiceMenu->addSeparator();
    auto* phonemizerMenu = voiceMenu->addMenu(T("P&honemizer"));
    connect(phonemizerMenu, &QMenu::aboutToShow, this, [this, phonemizerMenu]() { fillPhonemizerMenu(phonemizerMenu); });
    phonemizerMenu->addAction(T("Automatic (built-in)")); // some platforms do not open an empty menu
    auto* autoVcvAct = voiceMenu->addAction(T("Auto &VCV (Romaji / Hiragana)"));
    autoVcvAct->setCheckable(true);
    autoVcvAct->setChecked(m_vbCache.autoVcv());
    connect(autoVcvAct, &QAction::toggled, this, [this](bool checked) { setAutoVcv(checked); });
    voiceMenu->addAction(T("Voice &Color Map..."), this, &MainWindow::openPrefixMapDialog);
    connect(voiceMenu, &QMenu::aboutToShow, this, [this, autoVcvAct]() {
        autoVcvAct->setEnabled(m_project.phonemizer.empty()); // a phonemizer decides by itself
    });
}

void MainWindow::buildToolsMenu() {
    auto* toolsMenu = menuBar()->addMenu(T("&Tools"));
    m_pluginsMenu = toolsMenu->addMenu(T("&Plugins"));
    if (phoneUi()) m_pluginsMenu->menuAction()->setVisible(false); // programs for a computer
    refreshPluginsMenu();
    toolsMenu->addSeparator();
    auto* clearCacheAct = toolsMenu->addAction(T("Clear Cache"), this, &MainWindow::clearAllCaches);
    connect(toolsMenu, &QMenu::aboutToShow, this, [this, clearCacheAct]() {
        const double mb = cacheUsageBytes() / (1024.0 * 1024.0);
        clearCacheAct->setText(T("Clear &Cache (%1 MB)").arg(mb, 0, 'f', mb < 10 ? 1 : 0));
    });
    toolsMenu->addSeparator();
    toolsMenu->addAction(T("&Settings..."), QKeySequence(Qt::CTRL | Qt::Key_Comma), this, &MainWindow::onOpenSettings);
}

namespace {

/// The list behind Help > Keyboard Shortcuts, one table per subject.
QString shortcutsHtml() {
    QString html;
    const auto section = [&html](const QString& title, std::initializer_list<std::pair<QString, QString>> rows) {
        html += QStringLiteral("<h3>%1</h3><table cellspacing='0' cellpadding='3' width='100%'>").arg(title.toHtmlEscaped());
        for (const auto& [keys, what] : rows) {
            html += QStringLiteral("<tr><td width='38%'><b>%1</b></td><td width='62%'>%2</td></tr>")
                        .arg(keys.toHtmlEscaped(), what.toHtmlEscaped());
        }
        html += QStringLiteral("</table>");
    };
    section(T("Files"), {
        {QStringLiteral("Ctrl+N"),
         T("New project")},
        {QStringLiteral("Ctrl+O"),
         T("Open project")},
        {QStringLiteral("Ctrl+S / Ctrl+Shift+S"),
         T("Save / Save As")},
        {QStringLiteral("Ctrl+E"),
         T("Export audio")},
        {QStringLiteral("Ctrl+Q"),
         T("Quit")},
    });
    section(T("Editing"), {
        {QStringLiteral("Ctrl+Z"),
         T("Undo")},
        {QStringLiteral("Ctrl+Y / Ctrl+Shift+Z"),
         T("Redo")},
        {QStringLiteral("Ctrl+X / C / V"),
         T("Cut / Copy / Paste")},
        {QStringLiteral("Ctrl+D"),
         T("Duplicate")},
        {QStringLiteral("Ctrl+A"),
         T("Select all")},
        {QStringLiteral("Delete / Backspace"),
         T("Delete the selected notes")},
    });
    section(T("Tools"), {
        {QStringLiteral("1"),
         T("Arrow: select, move, Mode2 points")},
        {QStringLiteral("2 / B"),
         T("Pencil: draw notes")},
        {QStringLiteral("3 / P"),
         T("Pitch pencil (Mode1)")},
        {QStringLiteral("4"),
         T("Eraser")},
        {QStringLiteral("5"),
         T("Vibrato brush (Alt removes)")},
        {QStringLiteral("6 / K"),
         T("Knife: cut a note in two")},
        {QStringLiteral("M"),
         T("Turn Mode2 on or off")},
        {QStringLiteral("G / Shift+G"),
         T("Add Mode2 points / Clear pitch")},
        {QStringLiteral("Ctrl+1 / 2 / 3 / 4"),
         T("Notes, Pitch, Transitions and Voice modes")},
    });
    section(T("Notes"), {
        {T("Up / Down"),
         T("Transpose one semitone (with Shift, one octave)")},
        {T("Left / Right"),
         T("Select the previous or next note (Shift extends)")},
        {T("Alt + Left / Right"),
         T("Move in time by the snap (with Shift, one beat)")},
        {T("Ctrl + Left / Right"),
         T("Shorten or lengthen by the snap")},
        {T("Shift + drag an edge"),
         T("Resize only that note, detached from its neighbors")},
        {T("Shift + click"),
         T("Select every note from the last one clicked to this one")},
        {T("Ctrl + click"),
         T("Add or remove a note from the selection")},
    });
    section(T("Lyrics"), {
        {T("Enter / F2 / Double-click"),
         T("Edit the lyric on the note")},
        {QStringLiteral("Tab / Shift+Tab"),
         T("Lyric of the next / previous note")},
        {T("Up / Down, PgUp / PgDown"),
         T("Go through the suggestions")},
        {QStringLiteral("V"),
         T("Voicebank aliases related to the note")},
        {QStringLiteral("Esc"),
         T("Cancel")},
    });
    section(T("Playback and view"), {
        {T("Space"),
         T("Play / Stop")},
        {QStringLiteral("Home"),
         T("Playhead to the start")},
        {QStringLiteral("F"),
         T("Follow the playhead")},
        {QStringLiteral("[ / ]"),
         T("Previous / next junction")},
        {QStringLiteral("L"),
         T("Loop the junction")},
        {T("Ctrl + Scroll"),
         T("Horizontal zoom")},
        {T("Alt + Scroll"),
         T("Row height")},
        {T("Shift + Scroll"),
         T("Scroll sideways")},
        {QStringLiteral("X"),
         T("Turn solid note colors on or off")},
    });
    section(T("Layers, search and settings"), {
        {T("Alt + Up / Down"),
         T("Edit the previous / next layer")},
        {QStringLiteral("Ctrl+Shift+F"),
         T("Effects of the layer")},
        {QStringLiteral("Ctrl+K"),
         T("Search commands")},
        {QStringLiteral("Ctrl+,"),
         T("Settings")},
        {QStringLiteral("F1"),
         T("Open the Help window")},
        {T("Shift + drag a knob"),
         T("Fine adjustment; double-click restores the default")},
    });
    section(T("Oto editor, voice bank and Showcase"), {
        {QStringLiteral("Q / W / E / R / T"),
         T("Hold over the waveform to mark offset, consonant, overlap, preutterance or cutoff")},
        {T("Space"),
         T("Play, in the oto editor and in the Showcase")},
        {QStringLiteral("Delete / Ctrl+D"),
         T("Alias sheet: delete / duplicate")},
        {QStringLiteral("Enter / Shift+Enter"),
         T("Alias sheet: go down / up a row")},
    });
    return html;
}

}  // namespace

void MainWindow::buildHelpMenu() {
    auto* helpMenu = menuBar()->addMenu(T("&Help"));
    auto* shortcuts = helpMenu->addAction(T("Keyboard &Shortcuts"), QKeySequence::HelpContents, this, [this]() {
        // A scrollable window: the list is taller than a small screen
        QDialog dialog(this);
        dialog.setObjectName(QStringLiteral("shortcutsDialog"));
        dialog.setWindowTitle(T("Keyboard Shortcuts - UTAU FLOSS"));
        auto* layout = new QVBoxLayout(&dialog);
        auto* text = new QTextBrowser(&dialog);
        text->setHtml(shortcutsHtml());
        layout->addWidget(text);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
        buttons->button(QDialogButtonBox::Close)->setText(T("Close"));
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        layout->addWidget(buttons);
        dialog.resize(640, 640);
        dialog.exec();
    });
    if (phoneUi()) shortcuts->setVisible(false);
    helpMenu->addAction(T("Report a Bug..."), this, &MainWindow::reportBug);
    helpMenu->addAction(T("Copy Problem Report"), this, &MainWindow::copyProblemReport);
    helpMenu->addAction(T("About UTAU FLOSS"), [this]() {
        QMessageBox::about(
            this, T("About UTAU FLOSS"),
            T("<p><b>UTAU FLOSS %1</b></p>"
            "<p>A Free/Libre and Open Source (FLOSS) version of UTAU built natively for Linux and macOS, "
            "faithful to the classic legacy UTAU workflow and interface.</p>"
            "<p>Copyright © 2026 VictorSviartkliff. Free software, distributed under the "
            "<a href=\"https://www.gnu.org/licenses/gpl-3.0.html\">GNU General Public License, version 3</a>, "
            "with absolutely no warranty.</p>"
            "<p><b>Credits &amp; Third-Party Libraries:</b><br>"
            "• <b>Tainah</b> by Studio Pomar (built in natively, LGPL-3.0): "
            "<a href=\"https://github.com/studiopomar/Tainah-rt\">github.com/studiopomar/Tainah-rt</a><br>"
            "• <b>world4utau</b> by Ameya (GPL-3.0, built in natively): "
            "<a href=\"https://github.com/studiopomar/w4u-rt\">github.com/studiopomar/w4u-rt</a><br>"
            "• <b>macres</b> by titinko, from tn_fnds (GPL-3.0, built in natively): "
            "<a href=\"https://github.com/studiopomar/macres-rt\">github.com/studiopomar/macres-rt</a><br>"
            "• <b>libpyin</b> and <b>libgvps</b> by Kanru Hua (BSD, F0 estimation in macres): "
            "<a href=\"https://github.com/Sleepwalking\">github.com/Sleepwalking</a><br>"
            "• <b>r8brain-free-src</b> by Aleksey Vaneev (MIT, sample rate conversion): "
            "<a href=\"https://github.com/avaneev/r8brain-free-src\">github.com/avaneev/r8brain-free-src</a><br>"
            "• <b>wavtool-yawu</b> by StarBrilliant (m13253, LGPL-3.0): "
            "<a href=\"https://github.com/m13253/wavtool-yawu\">github.com/m13253/wavtool-yawu</a><br>"
            "• <b>miniaudio</b> by David Reid (mackron, MIT-0 / Unlicense): "
            "<a href=\"https://github.com/mackron/miniaudio\">github.com/mackron/miniaudio</a><br>"
            "• <b>Qt 6</b> by The Qt Company (LGPL-3.0 / GPL-3.0): "
            "<a href=\"https://www.qt.io/\">qt.io</a><br>"
            "• <b>UTAU Colours 2023</b> by HowlingFoxRouko, based on <b>utaucolors</b> by Ameya-P "
            "(color theme format; UTAU FLOSS reads and writes its theme lists): "
            "<a href=\"https://github.com/HowlingFoxRouko/UtauColours2023\">github.com/HowlingFoxRouko/UtauColours2023</a><br>"
            "• <b>yaml-cpp</b> by Jesse Beder (MIT, .ustx import): "
            "<a href=\"https://github.com/jbeder/yaml-cpp\">github.com/jbeder/yaml-cpp</a><br>"
            "• <b>UtauV</b> (MIT, fork of OpenUtau): the harmony generator and the AutoPitch pipeline are ported "
            "from it: <a href=\"https://github.com/emeraldsingers/UtauV\">github.com/emeraldsingers/UtauV</a><br>"
            "• <b>AutoPitch Curve</b> model by asoqwer: downloaded from the UtauV package list when installed "
            "in Features<br>"
            "• <b>ONNX Runtime</b> by Microsoft (MIT): runs the AutoPitch model, downloaded when installed: "
            "<a href=\"https://github.com/microsoft/onnxruntime\">github.com/microsoft/onnxruntime</a><br>"
            "• <b>UTAU</b> by Ameya/Ayame (classic .ust / oto.ini format inspiration): "
            "<a href=\"https://utau2008.xrea.jp/\">utau2008.xrea.jp</a></p>").arg(QStringLiteral(UTAU_VERSION)));
    });
}

QHash<QString, QAction*> MainWindow::menuCommands() const {
    QHash<QString, QAction*> out;
    const std::function<void(const QList<QAction*>&)> collect = [&](const QList<QAction*>& actions) {
        for (QAction* act : actions) {
            if (act->menu()) {
                collect(act->menu()->actions());
                continue;
            }
            QString name = act->text();
            name = name.remove('&').remove(QStringLiteral("…")).remove(QStringLiteral("...")).trimmed();
            if (act->isSeparator() || name.isEmpty() || out.contains(name)) continue;
            out.insert(name, act);
        }
    };
    collect(menuBar()->actions());
    return out;
}

void MainWindow::runCommand(const QString& name) {
    const auto commands = menuCommands();
    for (auto it = commands.cbegin(); it != commands.cend(); ++it) {
        if (it.key().compare(name, Qt::CaseInsensitive) != 0) continue;
        m_pianoRoll->setFocus(Qt::OtherFocusReason);
        it.value()->trigger();
        return;
    }
    statusBar()->showMessage(T("No command matches \"%1\".").arg(name));
}

void MainWindow::openCommandPalette() {
    m_palette->setItems(paletteItems());
    m_palette->open();
}

std::vector<CommandPalette::Item> MainWindow::paletteItems() {
    std::vector<CommandPalette::Item> items;

    // Commands: the menu entries, by name, with their shortcut. The recent projects, plugins and
    // features are lists of files and tools, not commands.
    const auto commands = menuCommands();
    QStringList names = commands.keys();
    names.sort(Qt::CaseInsensitive);
    for (const QString& name : names) {
        QAction* act = commands.value(name);
        QObject* owner = act->parent();
        if (owner == m_recentMenu || owner == m_pluginsMenu || owner == m_featuresMenu) continue;
        // Values such as "10%" or "120 ms" are the choices of a menu, not commands.
        if (!name.contains(QRegularExpression(QStringLiteral("\\p{L}{3}")))) continue;
        CommandPalette::Item item;
        item.group = T("Commands");
        item.rank = 0;
        item.title = name;
        item.hint = act->shortcut().toString(QKeySequence::NativeText);
        item.run = [this, act]() {
            m_pianoRoll->setFocus(Qt::OtherFocusReason);
            act->trigger();
        };
        items.push_back(std::move(item));
    }

    // Junctions with a problem: each goes to its place in the piano roll, in the Transitions mode.
    if (m_analysis) {
        for (const auto& r : m_analysis->reports) {
            const auto kind = shownKind(r);
            if (kind == audio::JunctionKind::Good) continue;
            const QString problem = kind == audio::JunctionKind::Timbre ? T("timbre jump") : kind == audio::JunctionKind::Volume ? T("volume jump")
                : kind == audio::JunctionKind::Pitch ? T("pitch jump") : T("no sample");
            const double sec = r.input.noteSec;
            CommandPalette::Item item;
            item.group = T("Junctions");
            item.rank = 1;
            item.title = T("Go to %1").arg(junctionTitle(r));
            item.detail = QStringLiteral("%1 ms, %2").arg(qRound(r.input.crossfadeSec * 1000.0)).arg(problem);
            item.hint = QStringLiteral("%1:%2").arg(static_cast<int>(sec) / 60).arg(static_cast<int>(sec) % 60, 2, 10, QLatin1Char('0'));
            const int noteId = r.input.noteId;
            item.run = [this, noteId]() {
                setEditMode(2);
                selectJunction(noteId, true);
            };
            items.push_back(std::move(item));
        }
    }

    // Settings: the ones a person looks for by name, each opening its tab.
    const std::pair<const char*, const char*> settings[] = {
        {"Language", "Appearance"}, {"Interface scale", "Appearance"}, {"Show waves", "Appearance"},
        {"Minimum crossfade", "Rendering"}, {"Resampler and wavtool", "Rendering"},
        {"Audio device", "Playback"}, {"MIDI Keyboard", "Playback"}, {"Following the Playhead", "Playback"},
        {"Link envelopes", "Editor"}, {"Autosave", "Editor"}, {"Undo steps", "Editor"},
        {"Singers folder", "Paths"}, {"VST3 folders", "Paths"},
        {"Video card", "Advanced"}, {"Cache", "Advanced"}, {"Compare A/B", "Advanced"}, {"Discord", "Advanced"},
        {"Updates", "Updates"},
    };
    for (const auto& [name, tab] : settings) {
        CommandPalette::Item item;
        item.group = T("Settings");
        item.rank = 2;
        item.title = T(name);
        item.detail = T("Settings › %1").arg(T(tab));
        item.run = [this, tab]() { openSettingsAt(QString::fromLatin1(tab)); };
        items.push_back(std::move(item));
    }
    return items;
}

} // namespace utau::ui

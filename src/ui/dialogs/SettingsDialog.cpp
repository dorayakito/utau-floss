// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/dialogs/SettingsDialog.hpp"
#include "ui/dialogs/UpdatesPanel.hpp"
#include "core/system/Gpus.hpp"
#include "core/system/UtauPlugin.hpp"
#include "ui/app/MidiKeyboard.hpp"
#include "ui/app/PhoneSupport.hpp"
#include "ui/app/Translator.hpp"
#include "ui/dialogs/ColorThemeEditor.hpp"

#include "audio/playback/AudioPlayer.hpp"
#include "audio/fx/Vst3Host.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include "ui/app/FileDialogs.hpp"
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTabWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <thread>

namespace utau::ui {

AppSettings AppSettings::load() {
    QSettings qs("utau-rt", "utau-rt");
    AppSettings s;
    s.resamplerMode = qs.value("engine/resamplerMode", 0).toInt();
    s.externalResamplerPath = qs.value("engine/externalResamplerPath").toString();
    s.externalResamplers = qs.value("engine/externalResamplerList").toStringList();
    if (!s.externalResamplerPath.isEmpty() && !s.externalResamplers.contains(s.externalResamplerPath)) {
        s.externalResamplers.prepend(s.externalResamplerPath); // chosen before the list existed
    }
    s.renderThreads = std::clamp(qs.value("engine/renderThreads", 0).toInt(), 0, 32);
    s.useGpu = qs.value("engine/useGpu", s.useGpu).toBool();
    s.gpuIndex = qs.value("engine/gpuIndex", -1).toInt();
    s.wavtoolMode = qs.value("engine/wavtoolMode", 0).toInt();
    s.externalWavtoolPath = qs.value("engine/externalWavtoolPath").toString();
    s.f0Method = qs.value("engine/f0Method", 2).toInt();
    s.maxPsolaStretch = qs.value("engine/maxPsolaStretch", 1.5).toDouble();
    // The old key was always written, with 30 as its default: only another value was a choice.
    const double oldMinimum = qs.value("engine/minCrossfadeMs", 30.0).toDouble();
    s.minCrossfadeMs = qs.value("engine/otoCrossfadeFloorMs", oldMinimum == 30.0 ? 0.0 : oldMinimum).toDouble();
    s.phonemizerReleases = qs.value("phonemizer/autoReleases", true).toBool();
    s.phonemizerBreaths = qs.value("phonemizer/autoBreaths", true).toBool();
    s.phonemizerStarts = qs.value("phonemizer/autoStarts", true).toBool();
    s.noteCacheMb = qs.value("cache/noteMb", 128).toInt();
    s.diskCacheMb = qs.value("cache/diskMb", 1000).toInt();
    s.audioDevice = qs.value("audio/device").toString();
    s.streamPrimeSec = qs.value("audio/streamPrimeSec", 1.5).toDouble();
    s.midiKeyboard = qs.value("midi/keyboard").toString();
    s.defaultTempo = qs.value("general/defaultTempo", 120.0).toDouble();
    s.defaultFlags = qs.value("general/defaultFlags").toString();
    s.auditionOnClick = qs.value("general/auditionOnClick", true).toBool();
    s.followPlayhead = qs.value("view/followPlayhead", true).toBool();
    s.metronome = qs.value("audio/metronome", false).toBool();
    s.countIn = qs.value("audio/countIn", false).toBool();
    s.showMinimap = qs.value("view/minimap", true).toBool();
    s.showArrangement = qs.value("view/arrangement", true).toBool();
    s.showPortrait = qs.value("view/portrait", true).toBool();
    s.portraitOpacity = std::clamp(qs.value("view/portraitOpacity", -1).toInt(), -1, 100);
    s.portraitFollowsColor = qs.value("view/portraitFollowsColor", true).toBool();
    s.portraitTransition = std::clamp(qs.value("view/portraitTransition", 1).toInt(), 0, 4);
    s.arrangementHeight = std::clamp(qs.value("view/arrangementHeight", 0).toInt(), 0, 2000);
    s.minimapHeight = std::clamp(qs.value("view/minimapHeight", 34).toInt(), 34, 160);
    s.showWaves = qs.value("view/waves", true).toBool();
    s.showAliases = qs.value("view/aliases", true).toBool();
    s.followContinuous = qs.value("view/followContinuous", true).toBool();
    s.followVertical = qs.value("view/followVertical", true).toBool();
    s.followSmoothing = std::clamp(qs.value("view/followSmoothing", 1).toInt(), 0, 3);
    s.envelopeLink = qs.value("edit/envelopeLink", true).toBool();
    s.optimizeCrossfades = qs.value("engine/optimizeCrossfades", true).toBool();
    s.undoSteps = qs.value("edit/undoSteps", 128).toInt();
    s.autosaveMinutes = qs.value("edit/autosaveMinutes", 5).toInt();
    s.abResamplerMode = qs.value("compare/resamplerMode", 4).toInt();
    s.abFlags = qs.value("compare/flags", QStringLiteral("g-8 B20 P86")).toString();
    s.colorTheme = qs.value("ui/colorTheme", QString()).toString() /* empty = automatic */;
    // Once, with the redesigned window: the colors and the thin map it was drawn with.
    if (qs.value("ui/layoutVersion", 1).toInt() < 2) {
        s.colorTheme = QStringLiteral("UTAU-RT");
        s.minimapHeight = 34;
        qs.setValue("ui/colorTheme", s.colorTheme);
        qs.setValue("view/minimapHeight", s.minimapHeight);
        qs.setValue("ui/layoutVersion", 2);
    }
    s.language = qs.value("ui/language").toString();
    s.uiScalePercent = qs.value("ui/scalePercent", 0).toInt();
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
    if (s.uiScalePercent < 100) s.uiScalePercent = 0; // no longer offered: back to the system's
#endif
    s.antialiasing = qs.value("ui/antialiasing", 4).toInt();
    s.discordPresence = qs.value("discord/presence", false).toBool();
    s.discordShowProject = qs.value("discord/showProject", true).toBool();
    s.discordShowSinger = qs.value("discord/showSinger", true).toBool();
    s.discordShowStats = qs.value("discord/showStats", true).toBool();
    s.discordShowResampler = qs.value("discord/showResampler", false).toBool();
    s.discordShowButton = qs.value("discord/showButton", true).toBool();
    s.discordTimer = std::clamp(qs.value("discord/timer", 1).toInt(), 0, 2);
    s.singersDir = qs.value("paths/singersDir").toString();
    s.vst3Folders = qs.value("paths/vst3Folders").toStringList();
    s.vst3SystemFolders = qs.value("paths/vst3SystemFolders", true).toBool();
    s.lastVoicebankDir = qs.value("paths/lastVoicebankDir").toString();
    s.recentProjects = qs.value("files/recentProjects").toStringList();
    return s;
}

void AppSettings::save() const {
    QSettings qs("utau-rt", "utau-rt");
    qs.setValue("engine/resamplerMode", resamplerMode);
    qs.setValue("engine/externalResamplerPath", externalResamplerPath);
    qs.setValue("engine/externalResamplerList", externalResamplers);
    qs.setValue("engine/renderThreads", renderThreads);
    qs.setValue("engine/useGpu", useGpu);
    qs.setValue("engine/gpuIndex", gpuIndex);
    qs.setValue("engine/wavtoolMode", wavtoolMode);
    qs.setValue("engine/externalWavtoolPath", externalWavtoolPath);
    qs.setValue("engine/f0Method", f0Method);
    qs.setValue("engine/maxPsolaStretch", maxPsolaStretch);
    qs.setValue("engine/otoCrossfadeFloorMs", minCrossfadeMs);
    qs.setValue("phonemizer/autoReleases", phonemizerReleases);
    qs.setValue("phonemizer/autoBreaths", phonemizerBreaths);
    qs.setValue("phonemizer/autoStarts", phonemizerStarts);
    qs.setValue("cache/noteMb", noteCacheMb);
    qs.setValue("cache/diskMb", diskCacheMb);
    qs.setValue("audio/device", audioDevice);
    qs.setValue("audio/streamPrimeSec", streamPrimeSec);
    qs.setValue("midi/keyboard", midiKeyboard);
    qs.setValue("general/defaultTempo", defaultTempo);
    qs.setValue("general/defaultFlags", defaultFlags);
    qs.setValue("general/auditionOnClick", auditionOnClick);
    qs.setValue("view/followPlayhead", followPlayhead);
    qs.setValue("audio/metronome", metronome);
    qs.setValue("audio/countIn", countIn);
    qs.setValue("view/minimap", showMinimap);
    qs.setValue("view/arrangement", showArrangement);
    qs.setValue("view/portrait", showPortrait);
    qs.setValue("view/portraitOpacity", portraitOpacity);
    qs.setValue("view/portraitFollowsColor", portraitFollowsColor);
    qs.setValue("view/portraitTransition", portraitTransition);
    qs.setValue("view/arrangementHeight", arrangementHeight);
    qs.setValue("view/minimapHeight", minimapHeight);
    qs.setValue("view/waves", showWaves);
    qs.setValue("view/aliases", showAliases);
    qs.setValue("view/followContinuous", followContinuous);
    qs.setValue("view/followVertical", followVertical);
    qs.setValue("view/followSmoothing", followSmoothing);
    qs.setValue("edit/envelopeLink", envelopeLink);
    qs.setValue("engine/optimizeCrossfades", optimizeCrossfades);
    qs.setValue("edit/undoSteps", undoSteps);
    qs.setValue("edit/autosaveMinutes", autosaveMinutes);
    qs.setValue("compare/resamplerMode", abResamplerMode);
    qs.setValue("compare/flags", abFlags);
    qs.setValue("ui/colorTheme", colorTheme);
    qs.setValue("ui/language", language);
    qs.setValue("ui/scalePercent", uiScalePercent);
    qs.setValue("ui/antialiasing", antialiasing);
    qs.setValue("discord/presence", discordPresence);
    qs.setValue("discord/showProject", discordShowProject);
    qs.setValue("discord/showSinger", discordShowSinger);
    qs.setValue("discord/showStats", discordShowStats);
    qs.setValue("discord/showResampler", discordShowResampler);
    qs.setValue("discord/showButton", discordShowButton);
    qs.setValue("discord/timer", discordTimer);
    qs.setValue("paths/singersDir", singersDir);
    qs.setValue("paths/vst3Folders", vst3Folders);
    qs.setValue("paths/vst3SystemFolders", vst3SystemFolders);
    qs.setValue("paths/lastVoicebankDir", lastVoicebankDir);
    qs.setValue("files/recentProjects", recentProjects);
}

void AppSettings::addRecentProject(const QString& path) {
    if (path.isEmpty()) return;
    recentProjects.removeAll(path);
    recentProjects.prepend(path);
    while (recentProjects.size() > 8) {
        recentProjects.removeLast();
    }
}

namespace {
/// Takes a choice out of the list, unless it is the one in use.
void dropChoice(QComboBox* combo, int data) {
    const int i = combo->findData(data);
    if (i >= 0 && i != combo->currentIndex()) combo->removeItem(i);
}
} // namespace

SettingsDialog::SettingsDialog(const AppSettings& current, bool hifisampler, bool neuralResampler, QWidget* parent)
    : QDialog(parent), m_base(current), m_neural(neuralResampler) {
    setWindowTitle(T("Settings - UTAU FLOSS"));
    if (!phoneUi()) setMinimumWidth(560);

    auto* root = new QVBoxLayout(this);

    auto* tabs = new QTabWidget(this);
    m_tabs = tabs;
    m_tabNames = {"Appearance", "Rendering", "Playback", "Editor", "Paths", "Advanced", "Updates"};
    tabs->addTab(buildAppearanceTab(current), T("Appearance"));
    tabs->addTab(buildRenderingTab(current, hifisampler), T("Rendering"));
    tabs->addTab(buildPlaybackTab(current), T("Playback"));
    tabs->addTab(buildEditorTab(current), T("Editor"));
    tabs->addTab(buildPathsTab(current), T("Paths"));
    tabs->addTab(buildAdvancedTab(current, hifisampler), T("Advanced"));
    tabs->addTab(new UpdatesPanel(this), T("Updates"));
    root->addWidget(tabs);

    // OK, Cancel, Apply, in this order on every system (a QDialogButtonBox would reorder them per platform).
    auto* ok = new QPushButton(T("OK"), this);
    auto* cancel = new QPushButton(T("Cancel"), this);
    auto* apply = new QPushButton(T("Apply"), this);
    ok->setDefault(true);
    connect(ok, &QPushButton::clicked, this, [this]() {
        m_themeEditor->commit(); // user themes are saved only on OK or Apply
        accept();
    });
    // Apply keeps the dialog open, so a theme (or anything else) can be tried and changed again.
    connect(apply, &QPushButton::clicked, this, [this]() {
        m_themeEditor->commit();
        emit applied();
    });
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    auto* buttonRow = new QHBoxLayout();
    buttonRow->addStretch(1);
    buttonRow->addWidget(ok);
    buttonRow->addWidget(cancel);
    buttonRow->addWidget(apply);
    root->addLayout(buttonRow);
}

QWidget* SettingsDialog::buildAppearanceTab(const AppSettings& current) {
    auto* page = new QWidget(this);
    auto* root = new QVBoxLayout(page);

    auto* langRow = new QFormLayout();
    m_languageCombo = new QComboBox(page);
    int count = 0;
    const LanguageInfo* langs = languages(count);
    for (int i = 0; i < count; ++i) {
        const QString code = QString::fromUtf8(langs[i].code);
        m_languageCombo->addItem(code.isEmpty() ? T("System") : QString::fromUtf8(langs[i].nativeName), code);
    }
    m_languageCombo->setCurrentIndex(std::max(0, m_languageCombo->findData(current.language)));
    auto* restartNote = new QLabel(T("Applies after restart."), page);
    restartNote->setEnabled(false);
    auto* langLine = new QHBoxLayout();
    langLine->addWidget(m_languageCombo);
    langLine->addWidget(restartNote, 1);
    langRow->addRow(T("Language:"), langLine);
    root->addLayout(langRow);

    auto* lookRow = new QHBoxLayout();
    // Interface: how big it is and how smooth the piano roll's edges are. Both are read when the program starts.
    auto* uiGroup = new QGroupBox(T("Interface"), page);
    auto* uiForm = new QFormLayout(uiGroup);
    m_scaleCombo = new QComboBox(uiGroup);
    m_scaleCombo->addItem(T("Automatic (system)"), 0);
#if !(defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID))
    for (const int percent : {75, 90}) m_scaleCombo->addItem(QString("%1%").arg(percent), percent);
#endif
    for (const int percent : {100, 110, 125, 150, 175, 200}) m_scaleCombo->addItem(QString("%1%").arg(percent), percent);
    if (m_scaleCombo->findData(current.uiScalePercent) < 0) m_scaleCombo->addItem(QString("%1%").arg(current.uiScalePercent), current.uiScalePercent);
    m_scaleCombo->setCurrentIndex(std::max(0, m_scaleCombo->findData(current.uiScalePercent)));
    m_scaleCombo->setToolTip(T("Size of the whole interface. Lower it on a small screen, raise it on a large one or a high-resolution display."));
    m_aaCombo = new QComboBox(uiGroup);
    m_aaCombo->addItem(T("Off (fastest)"), 0);
    m_aaCombo->addItem("2x", 2);
    m_aaCombo->addItem("4x", 4);
    m_aaCombo->addItem("8x", 8);
    m_aaCombo->setCurrentIndex(std::max(0, m_aaCombo->findData(current.antialiasing)));
    m_aaCombo->setToolTip(T("Smooth edges of the piano roll. Off is lighter on a slow graphics card."));
    const auto withNote = [&](QWidget* field) {
        auto* line = new QHBoxLayout();
        auto* note = new QLabel(T("Applies after restart."), uiGroup);
        note->setEnabled(false);
        line->addWidget(field, 1);
        line->addWidget(note);
        return line;
    };
    uiForm->addRow(T("Interface scale:"), withNote(m_scaleCombo));
    uiForm->addRow(T("Piano roll antialiasing:"), withNote(m_aaCombo));
    lookRow->addWidget(uiGroup, 1);

    auto* showGroup = new QGroupBox(T("Shown in the Piano Roll"), page);
    auto* showLayout = new QVBoxLayout(showGroup);
    const auto shown = [&](const char* text, bool on) {
        auto* box = new QCheckBox(T(text), showGroup);
        box->setChecked(on);
        showLayout->addWidget(box);
        return box;
    };
    m_minimapCheck = shown("Minimap", current.showMinimap);
    m_layersCheck = shown("Layers above the piano roll", current.showArrangement);
    m_aliasesCheck = shown("Aliases Under Notes", current.showAliases);
    m_wavesCheck = shown("Show waves", current.showWaves);
    m_portraitCheck = shown("Singer Portrait", current.showPortrait);
    lookRow->addWidget(showGroup, 1);
    root->addLayout(lookRow);

    m_themeEditor = new ColorThemeEditor(current.colorTheme, page);
    root->addWidget(m_themeEditor, 1);
    connect(m_themeEditor, &ColorThemeEditor::previewRequested, this, &SettingsDialog::colorThemePreview);
    return page;
}

QWidget* SettingsDialog::buildRenderingTab(const AppSettings& current, bool hifisampler) {
    auto* page = new QWidget(this);
    auto* root = new QVBoxLayout(page);

    auto* engGroup = new QGroupBox(T("Engine"), page);
    auto* engForm = new QFormLayout(engGroup);

    m_resampCombo = new QComboBox(engGroup);
    m_resampCombo->addItem(T("Tainah (WORLD)"), 0);
    m_resampCombo->addItem(T("world4utau (w4u)"), 3);
    m_resampCombo->addItem(T("macres"), 4);
    m_resampCombo->addItem(T("TD-PSOLA"), 1);
    if (hifisampler) m_resampCombo->addItem(T("hifisampler"), 5);
    if (m_neural) m_resampCombo->addItem(T("neural-resampler"), 6);
    m_resampCombo->addItem(T("External"), 2);
    m_resampCombo->setCurrentIndex(std::max(0, m_resampCombo->findData(current.resamplerMode)));

    auto* resRow = new QHBoxLayout();
    m_resampPathEdit = new QLineEdit(current.externalResamplerPath, engGroup);
    auto* resBrowse = new QPushButton(T("Browse..."), engGroup);
    resRow->addWidget(m_resampPathEdit, 1);
    resRow->addWidget(resBrowse);
    connect(resBrowse, &QPushButton::clicked, [this]() {
        const QString f = utau::ui::getOpenFileName(this, T("Select External Resampler"));
        if (!f.isEmpty()) m_resampPathEdit->setText(f);
    });
    auto syncResEnabled = [this, resBrowse]() {
        const bool ext = (m_resampCombo->currentData().toInt() == 2);
        m_resampPathEdit->setEnabled(ext);
        resBrowse->setEnabled(ext);
    };
    connect(m_resampCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), syncResEnabled);
    syncResEnabled();

    m_f0Combo = new QComboBox(engGroup);
    m_f0Combo->addItem(T("DIO (fast)"), 2);
    m_f0Combo->addItem(T("Harvest (accurate)"), 1);
    m_f0Combo->setCurrentIndex(current.f0Method == 1 ? 1 : 0);

    m_wtCombo = new QComboBox(engGroup);
    m_wtCombo->addItem(T("wavtool-yawu (smooth transitions)"), 0);
    m_wtCombo->addItem(T("wavtool-yawu (classic envelopes)"), 2);
    m_wtCombo->addItem(T("External"), 1);
    m_wtCombo->setCurrentIndex(std::max(0, m_wtCombo->findData(current.wavtoolMode)));

    auto* wtRow = new QHBoxLayout();
    m_wtPathEdit = new QLineEdit(current.externalWavtoolPath, engGroup);
    auto* wtBrowse = new QPushButton(T("Browse..."), engGroup);
    wtRow->addWidget(m_wtPathEdit, 1);
    wtRow->addWidget(wtBrowse);
    connect(wtBrowse, &QPushButton::clicked, [this]() {
        const QString f = utau::ui::getOpenFileName(this, T("Select External Wavtool"));
        if (!f.isEmpty()) m_wtPathEdit->setText(f);
    });
    auto syncWtEnabled = [this, wtBrowse]() {
        const bool ext = (m_wtCombo->currentData().toInt() == 1);
        m_wtPathEdit->setEnabled(ext);
        wtBrowse->setEnabled(ext);
    };
    connect(m_wtCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), syncWtEnabled);
    syncWtEnabled();

    engForm->addRow(T("Resampler:"), m_resampCombo);
    engForm->addRow(T("Path:"), resRow);
    engForm->addRow(T("F0 method:"), m_f0Combo);
    engForm->addRow(T("Wavtool:"), m_wtCombo);
    engForm->addRow(T("Path:"), wtRow);
    root->addWidget(engGroup);

    auto* stretchGroup = new QGroupBox(T("Notes"), page);
    auto* stretchForm = new QFormLayout(stretchGroup);

    m_maxStretchSpin = new QDoubleSpinBox(stretchGroup);
    m_maxStretchSpin->setRange(0.0, 4.0);
    m_maxStretchSpin->setSingleStep(0.1);
    m_maxStretchSpin->setDecimals(2);
    m_maxStretchSpin->setSuffix(" x");
    m_maxStretchSpin->setSpecialValueText(T("No limit"));
    m_maxStretchSpin->setValue(std::clamp(current.maxPsolaStretch, 0.0, 4.0));
    m_maxStretchSpin->setToolTip(T("Longer stretches use Tainah."));

    m_minCrossfadeSpin = new QDoubleSpinBox(stretchGroup);
    m_minCrossfadeSpin->setRange(0.0, 120.0);
    m_minCrossfadeSpin->setSingleStep(5.0);
    m_minCrossfadeSpin->setDecimals(0);
    m_minCrossfadeSpin->setSuffix(" ms");
    m_minCrossfadeSpin->setSpecialValueText(T("From oto.ini"));
    m_minCrossfadeSpin->setValue(std::clamp(current.minCrossfadeMs, 0.0, 120.0));
    m_minCrossfadeSpin->setToolTip(T("Lengthens overlaps of the oto.ini that are shorter than this."));

    stretchForm->addRow(T("PSOLA stretch limit:"), m_maxStretchSpin);
    stretchForm->addRow(T("Min crossfade:"), m_minCrossfadeSpin);
    m_optimizeCheck = new QCheckBox(T("Optimize for the Note Lengths"), stretchGroup);
    m_optimizeCheck->setChecked(current.optimizeCrossfades);
    m_optimizeCheck->setToolTip(T("Each crossfade without a set length follows the lengths of its two notes, at every edit."));
    stretchForm->addRow(T("Crossfade:"), m_optimizeCheck);

    m_releasesCheck = new QCheckBox(T("Automatic R at the end of phrases"), stretchGroup);
    m_releasesCheck->setChecked(current.phonemizerReleases);
    m_releasesCheck->setToolTip(T("The phonemizer ends each phrase with a release such as \"a R\" or \"a -\"."));
    m_breathsCheck = new QCheckBox(T("Automatic breath at the end of phrases"), stretchGroup);
    m_breathsCheck->setChecked(current.phonemizerBreaths);
    m_breathsCheck->setToolTip(T("The phonemizer ends each phrase with a breath such as \"a BR\" or \"息\", when the voicebank has one."));
    stretchForm->addRow(T("Phonemizer:"), m_releasesCheck);
    stretchForm->addRow(QString(), m_breathsCheck);
    m_startsCheck = new QCheckBox(T("Automatic \"- C\" at the start of phrases"), stretchGroup);
    m_startsCheck->setChecked(current.phonemizerStarts);
    m_startsCheck->setToolTip(T("Each phrase starts with a lead-in from silence into its consonant, such as \"- k\" or \"-k\", when the voicebank has one."));
    stretchForm->addRow(QString(), m_startsCheck);
    root->addWidget(stretchGroup);

    auto* wineLabel = new QLabel(
#if defined(_WIN32)
        T("Windows runs .exe tools directly."),
#else
        !core::findWine().empty() ? T("Wine found: .exe tools work.")
                                  : T("Wine not found: .exe tools need it."),
#endif
        page);
    wineLabel->setEnabled(false);
    root->addWidget(wineLabel);
    if (phoneUi()) { // no programs of others run there
        wineLabel->hide();
        dropChoice(m_resampCombo, 2);
        dropChoice(m_wtCombo, 1);
        for (QLayout* row : {static_cast<QLayout*>(resRow), static_cast<QLayout*>(wtRow)}) engForm->setRowVisible(row, false);
    }
    root->addStretch(1);
    return page;
}

QWidget* SettingsDialog::buildAdvancedTab(const AppSettings& current, bool hifisampler) {
    auto* page = new QWidget(this);
    auto* root = new QVBoxLayout(page);

    auto* perfGroup = new QGroupBox(T("Performance"), page);
    auto* perfForm = new QFormLayout(perfGroup);
    // How many notes render at once, said in cores of the processor: 0 is automatic, which uses
    // them all up to 8 (as NoteRenderQueue does).
    const int cores = std::clamp(static_cast<int>(std::thread::hardware_concurrency()), 1, 32);
    const int automatic = std::min(cores, 8);
    const int chosen = std::clamp(current.renderThreads, 0, 32);
    m_threadsCombo = new QComboBox(perfGroup);
    m_threadsCombo->addItem(automatic == 1 ? T("Automatic (recommended): 1 core")
                                           : T("Automatic (recommended): %1 cores").arg(automatic), 0);
    m_threadsCombo->addItem(T("1 core: lightest on the computer"), 1);
    for (int n = 2; n < std::max(cores, chosen); ++n) m_threadsCombo->addItem(T("%1 cores").arg(n), n);
    if (cores > 1) m_threadsCombo->addItem(T("All %1 cores: fastest").arg(cores), cores);
    if (chosen > cores) m_threadsCombo->addItem(T("%1 cores").arg(chosen), chosen);
    m_threadsCombo->setCurrentIndex(std::max(0, m_threadsCombo->findData(chosen)));
    m_threadsCombo->setToolTip(T("Each core renders one note at a time. More cores render faster; fewer leave the computer free for the editor and other programs while it plays."));
    perfForm->addRow(T("Processor cores for rendering:"), m_threadsCombo);
    auto* coresNote = new QLabel(cores == 1 ? T("Your processor has 1 core.")
                                            : T("Your processor has %1 cores.").arg(cores), perfGroup);
    coresNote->setObjectName("dim");
    perfForm->addRow(QString(), coresNote);

    // The video card, for hifisampler: the only engine that gains from it.
    const std::vector<core::Gpu> gpus = core::listGpus();
    m_gpuCheck = new QCheckBox(T("Use my video card to speed up UTAU FLOSS"), perfGroup);
    m_gpuCheck->setChecked(current.useGpu && !gpus.empty());
    m_gpuCheck->setEnabled(!gpus.empty());
    perfForm->addRow(m_gpuCheck);
    m_gpuCombo = new QComboBox(perfGroup);
    if (gpus.size() > 1) m_gpuCombo->addItem(T("Automatic (the system chooses)"), -1);
    for (const core::Gpu& gpu : gpus) m_gpuCombo->addItem(QString::fromStdString(gpu.name), gpu.index);
    if (gpus.empty()) m_gpuCombo->addItem(T("None found"), -1);
    m_gpuCombo->setCurrentIndex(std::max(0, m_gpuCombo->findData(current.gpuIndex)));
    m_gpuCombo->setEnabled(m_gpuCheck->isChecked() && gpus.size() > 1);
    connect(m_gpuCheck, &QCheckBox::toggled, m_gpuCombo, [this, many = gpus.size() > 1](bool on) {
        m_gpuCombo->setEnabled(on && many);
    });
    perfForm->addRow(T("Video card:"), m_gpuCombo);
#if defined(__APPLE__)
    QString gpuText = T("Speeds up hifisampler. The other resamplers use the processor, which is faster for them. On a Mac the processor is usually faster for hifisampler too, so this is off at first.");
#elif defined(_WIN32)
    QString gpuText = T("Speeds up hifisampler. The other resamplers use the processor, which is faster for them.");
#else
    QString gpuText = gpus.empty() ? T("No NVIDIA card was found: on Linux hifisampler only speeds up on NVIDIA cards.")
                                   : T("Speeds up hifisampler. The other resamplers use the processor, which is faster for them.");
#endif
    if (!hifisampler) gpuText += QStringLiteral(" ") + T("Install hifisampler in Features to use it.");
    auto* gpuNote = new QLabel(gpuText, perfGroup);
    gpuNote->setObjectName("dim");
    gpuNote->setWordWrap(true);
    perfForm->addRow(QString(), gpuNote);
    if (phoneUi()) { // hifisampler does not run there
        for (QWidget* w : {static_cast<QWidget*>(m_gpuCheck), static_cast<QWidget*>(m_gpuCombo), static_cast<QWidget*>(gpuNote)}) {
            perfForm->setRowVisible(w, false);
        }
    }
    root->addWidget(perfGroup);

    // Comparar A/B plays the song again with this resampler and these flags (B).
    auto* abGroup = new QGroupBox(T("Compare A/B"), page);
    auto* abForm = new QFormLayout(abGroup);
    m_abResamplerCombo = new QComboBox(abGroup);
    m_abResamplerCombo->addItem(T("Tainah (WORLD)"), 0);
    m_abResamplerCombo->addItem(T("world4utau (w4u)"), 3);
    m_abResamplerCombo->addItem(T("macres"), 4);
    m_abResamplerCombo->addItem(T("TD-PSOLA"), 1);
    if (hifisampler || current.abResamplerMode == 5) m_abResamplerCombo->addItem(T("hifisampler"), 5);
    if (m_neural || current.abResamplerMode == 6) m_abResamplerCombo->addItem(T("neural-resampler"), 6);
    m_abResamplerCombo->setCurrentIndex(std::max(0, m_abResamplerCombo->findData(current.abResamplerMode)));
    m_abFlagsEdit = new QLineEdit(current.abFlags, abGroup);
    m_abFlagsEdit->setPlaceholderText(QStringLiteral("g-8 B20 P86"));
    abForm->addRow(T("Resampler B:"), m_abResamplerCombo);
    abForm->addRow(T("Flags B:"), m_abFlagsEdit);
    root->addWidget(abGroup);

    auto* discordGroup = new QGroupBox(T("Discord"), page);
    auto* discordLayout = new QVBoxLayout(discordGroup);
    m_discordCheck = new QCheckBox(T("Show what I am doing on my Discord profile"), discordGroup);
    m_discordCheck->setChecked(current.discordPresence);
    m_discordCheck->setToolTip(T("Shows the name of the open project, the singer and whether it is playing. Needs the Discord app open on this computer. Nothing is sent over the internet by UTAU FLOSS."));
    discordLayout->addWidget(m_discordCheck);
    const auto option = [&](const QString& label, bool on, const QString& tip) {
        auto* box = new QCheckBox(label, discordGroup);
        box->setChecked(on);
        box->setToolTip(tip);
        discordLayout->addWidget(box);
        return box;
    };
    m_discordProjectCheck = option(T("Show the project's file name"), current.discordShowProject,
                                   T("Off: it says \"Editing a project\" and the name stays on this computer."));
    m_discordSingerCheck = option(T("Show the singer"), current.discordShowSinger, T("The voicebank of the layer you are editing."));
    m_discordStatsCheck = option(T("Show the notes, layers and tempo"), current.discordShowStats, T("For example: 128 notes · 2 layers · 120 BPM."));
    m_discordResamplerCheck = option(T("Show the resampler"), current.discordShowResampler, T("The engine that renders the voice, for example Tainah."));
    m_discordButtonCheck = option(T("Show buttons to the website and the download"), current.discordShowButton, T("Other people see them on your profile. You do not see your own buttons."));
    m_discordTimerCombo = new QComboBox(discordGroup);
    m_discordTimerCombo->addItem(T("No timer"), 0);
    m_discordTimerCombo->addItem(T("Time since the program started"), 1);
    m_discordTimerCombo->addItem(T("Time since the project was opened"), 2);
    m_discordTimerCombo->setCurrentIndex(std::max(0, m_discordTimerCombo->findData(current.discordTimer)));
    auto* timerForm = new QFormLayout();
    timerForm->addRow(T("Timer:"), m_discordTimerCombo);
    discordLayout->addLayout(timerForm);
    auto* discordNote = new QLabel(T("While playing, the timer counts down what is left of the song. Off by default: the Discord app must be open on this computer."), discordGroup);
    discordNote->setObjectName("dim");
    discordNote->setWordWrap(true);
    discordLayout->addWidget(discordNote);
    const auto syncDiscord = [this]() {
        const bool on = m_discordCheck->isChecked();
        for (QWidget* w : {static_cast<QWidget*>(m_discordProjectCheck), static_cast<QWidget*>(m_discordSingerCheck),
                           static_cast<QWidget*>(m_discordStatsCheck), static_cast<QWidget*>(m_discordResamplerCheck),
                           static_cast<QWidget*>(m_discordButtonCheck), static_cast<QWidget*>(m_discordTimerCombo)}) w->setEnabled(on);
    };
    connect(m_discordCheck, &QCheckBox::toggled, this, syncDiscord);
    syncDiscord();
    root->addWidget(discordGroup);
    // The Discord app on a phone has no local socket for other programs to talk to: nothing to turn on.
    if (phoneUi()) discordGroup->hide();

    auto* cacheGroup = new QGroupBox(T("Cache"), page);
    auto* cacheForm = new QFormLayout(cacheGroup);

    m_noteCacheSpin = new QSpinBox(cacheGroup);
    m_noteCacheSpin->setRange(16, 2048);
    m_noteCacheSpin->setSuffix(" MB");
    m_noteCacheSpin->setValue(std::clamp(current.noteCacheMb, 16, 2048));


    m_diskCacheSpin = new QSpinBox(cacheGroup);
    m_diskCacheSpin->setRange(16, 8192);
    m_diskCacheSpin->setSuffix(" MB");
    m_diskCacheSpin->setValue(std::clamp(current.diskCacheMb, 16, 8192));


    cacheForm->addRow(T("Notes (memory):"), m_noteCacheSpin);
    cacheForm->addRow(T("Analysis (disk):"), m_diskCacheSpin);
    root->addWidget(cacheGroup);
    root->addStretch(1);
    return page;
}

QWidget* SettingsDialog::buildPlaybackTab(const AppSettings& current) {
    auto* page = new QWidget(this);
    auto* root = new QVBoxLayout(page);

    auto* outGroup = new QGroupBox(T("Output"), page);
    auto* outForm = new QFormLayout(outGroup);

    m_deviceCombo = new QComboBox(outGroup);
    m_deviceCombo->addItem(T("System default"), QString());
    for (const std::string& name : audio::AudioPlayer::outputDevices()) {
        m_deviceCombo->addItem(QString::fromStdString(name), QString::fromStdString(name));
    }
    // Keep a saved device that is currently unplugged selectable, so opening Settings never drops it.
    if (!current.audioDevice.isEmpty() && m_deviceCombo->findData(current.audioDevice) < 0) {
        m_deviceCombo->addItem(current.audioDevice + QLatin1Char(' ') + T("(not found)"), current.audioDevice);
    }
    m_deviceCombo->setCurrentIndex(std::max(0, m_deviceCombo->findData(current.audioDevice)));

    m_primeSpin = new QDoubleSpinBox(outGroup);
    m_primeSpin->setRange(0.3, 4.0);
    m_primeSpin->setSingleStep(0.1);
    m_primeSpin->setDecimals(1);
    m_primeSpin->setSuffix(" s");
    m_primeSpin->setValue(std::clamp(current.streamPrimeSec, 0.3, 4.0));
    m_primeSpin->setToolTip(T("Higher: fewer dropouts, slower start."));

    outForm->addRow(T("Device:"), m_deviceCombo);
    outForm->addRow(T("Pre-buffer:"), m_primeSpin);
    root->addWidget(outGroup);

    const auto check = [](const char* text, bool on, QWidget* parent) {
        auto* box = new QCheckBox(T(text), parent);
        box->setChecked(on);
        return box;
    };
    auto* playGroup = new QGroupBox(T("While Playing"), page);
    auto* playLayout = new QVBoxLayout(playGroup);
    m_metronomeCheck = check("Metronome", current.metronome, playGroup);
    m_countInCheck = check("Count-in Before Playing", current.countIn, playGroup);
    playLayout->addWidget(m_metronomeCheck);
    playLayout->addWidget(m_countInCheck);
    root->addWidget(playGroup);

    auto* followGroup = new QGroupBox(T("Following the Playhead"), page);
    auto* followForm = new QFormLayout(followGroup);
    m_followCheck = check("Follow Playhead", current.followPlayhead, followGroup);
    m_continuousCheck = check("Continuous Scroll", current.followContinuous, followGroup);
    m_continuousCheck->setToolTip(T("Off: scroll a page at a time"));
    m_verticalCheck = check("Follow vertically", current.followVertical, followGroup);
    m_verticalCheck->setToolTip(T("Scroll up and down to keep the sounding note in view during playback"));
    m_smoothCombo = new QComboBox(followGroup);
    m_smoothCombo->addItems({T("Instant"), T("Smooth"), T("Very smooth"), T("Slow")});
    m_smoothCombo->setCurrentIndex(std::clamp(current.followSmoothing, 0, 3));
    followForm->addRow(m_followCheck);
    followForm->addRow(m_continuousCheck);
    followForm->addRow(m_verticalCheck);
    followForm->addRow(T("Camera smoothness"), m_smoothCombo);
    root->addWidget(followGroup);

    // A MIDI keyboard: its keys sound with the voicebank; with Step Input they also write notes.
    auto* midiGroup = new QGroupBox(T("MIDI Keyboard"), page);
    auto* midiLayout = new QVBoxLayout(midiGroup);
    auto* midiRow = new QHBoxLayout();
    m_midiCombo = new QComboBox(midiGroup);
    auto* midiRefresh = new QPushButton(QStringLiteral("\u21bb"), midiGroup);
    midiRefresh->setToolTip(T("Look for keyboards again"));
    const auto fillMidi = [this](const QString& keep) {
        m_midiCombo->clear();
        m_midiCombo->addItem(T("None"), QString());
        for (const QString& name : MidiKeyboard::keyboards()) m_midiCombo->addItem(name, name);
        // A keyboard that is unplugged now stays chosen: it is used again once it is plugged in.
        if (!keep.isEmpty() && m_midiCombo->findData(keep) < 0) m_midiCombo->addItem(keep + QLatin1Char(' ') + T("(not found)"), keep);
        m_midiCombo->setCurrentIndex(std::max(0, m_midiCombo->findData(keep)));
    };
    fillMidi(current.midiKeyboard);
    connect(midiRefresh, &QPushButton::clicked, this, [this, fillMidi]() { fillMidi(m_midiCombo->currentData().toString()); });
    midiRow->addWidget(m_midiCombo, 1);
    midiRow->addWidget(midiRefresh);
    midiLayout->addLayout(midiRow);
    auto* midiNote = new QLabel(MidiKeyboard::supported()
                                    ? T("The keys you press sing with the voicebank of the layer. With Edit > Step Input "
                                        "from MIDI Keyboard on, each key also writes a note at the playhead.")
                                    : T("This build of the program was made without MIDI support."),
                                midiGroup);
    midiNote->setObjectName("dim");
    midiNote->setWordWrap(true);
    midiLayout->addWidget(midiNote);
    if (!MidiKeyboard::supported()) {
        m_midiCombo->setEnabled(false);
        midiRefresh->setEnabled(false);
    }
    root->addWidget(midiGroup);
    if (phoneUi() && !MidiKeyboard::supported()) midiGroup->hide();
    root->addStretch(1);
    return page;
}

QWidget* SettingsDialog::buildEditorTab(const AppSettings& current) {
    auto* page = new QWidget(this);
    auto* root = new QVBoxLayout(page);

    auto* genGroup = new QGroupBox(T("Defaults"), page);
    auto* genForm = new QFormLayout(genGroup);

    m_defaultTempoSpin = new QDoubleSpinBox(genGroup);
    m_defaultTempoSpin->setRange(30.0, 300.0);
    m_defaultTempoSpin->setDecimals(1);
    m_defaultTempoSpin->setValue(current.defaultTempo);

    m_defaultFlagsEdit = new QLineEdit(current.defaultFlags, genGroup);
    m_auditionCheck = new QCheckBox(T("Play notes on click"), genGroup);
    m_auditionCheck->setChecked(current.auditionOnClick);

    genForm->addRow(T("Tempo (BPM):"), m_defaultTempoSpin);
    genForm->addRow(T("Flags:"), m_defaultFlagsEdit);
    genForm->addRow("", m_auditionCheck);
    root->addWidget(genGroup);

    auto* histGroup = new QGroupBox(T("History"), page);
    auto* histForm = new QFormLayout(histGroup);

    m_undoSpin = new QSpinBox(histGroup);
    m_undoSpin->setRange(16, 512);
    m_undoSpin->setValue(std::clamp(current.undoSteps, 16, 512));

    m_autosaveSpin = new QSpinBox(histGroup);
    m_autosaveSpin->setRange(0, 60);
    m_autosaveSpin->setSuffix(" min");
    m_autosaveSpin->setSpecialValueText(T("Off"));
    m_autosaveSpin->setValue(std::clamp(current.autosaveMinutes, 0, 60));
    m_autosaveSpin->setToolTip(T("Saves a recovery copy; the project file is not changed."));

    histForm->addRow(T("Undo steps:"), m_undoSpin);
    histForm->addRow(T("Autosave:"), m_autosaveSpin);
    root->addWidget(histGroup);

    auto* envGroup = new QGroupBox(T("Envelopes"), page);
    auto* envLayout = new QVBoxLayout(envGroup);
    m_linkCheck = new QCheckBox(T("Link envelopes"), envGroup);
    m_linkCheck->setChecked(current.envelopeLink);
    m_linkCheck->setToolTip(T("Link envelopes: the end of a note and the start of the next move together,\n"
                              "forming one continuous crossfade (also applied when dragging a crossfade)"));
    envLayout->addWidget(m_linkCheck);
    root->addWidget(envGroup);
    root->addStretch(1);
    return page;
}

QWidget* SettingsDialog::buildPathsTab(const AppSettings& current) {
    auto* page = new QWidget(this);
    auto* root = new QVBoxLayout(page);

    auto* pathsGroup = new QGroupBox(T("Folders"), page);
    auto* pathsForm = new QFormLayout(pathsGroup);

    auto* singersRow = new QHBoxLayout();
    m_singersDirEdit = new QLineEdit(current.singersDir, pathsGroup);

    auto* singersBrowse = new QPushButton(T("Browse..."), pathsGroup);
    singersRow->addWidget(m_singersDirEdit, 1);
    singersRow->addWidget(singersBrowse);
    connect(singersBrowse, &QPushButton::clicked, [this]() {
        const QString d = utau::ui::getExistingDirectory(this, T("Select Singers Folder"));
        if (!d.isEmpty()) m_singersDirEdit->setText(d);
    });

    pathsForm->addRow(T("Singers:"), singersRow);
    root->addWidget(pathsGroup);

    // Where the VST3 effects for the layers are looked for. Any number of folders, each searched with
    // its subfolders; the plugins are listed again when the effects window opens.
    auto* vstGroup = new QGroupBox(T("VST3 effects"), page);
    auto* vstBox = new QVBoxLayout(vstGroup);
    m_vst3List = new QListWidget(vstGroup);
    m_vst3List->addItems(current.vst3Folders);
    m_vst3List->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_vst3List->setMinimumHeight(90);
    vstBox->addWidget(m_vst3List);
    auto* vstButtons = new QHBoxLayout();
    auto* vstAdd = new QPushButton(T("Add Folder..."), vstGroup);
    auto* vstRemove = new QPushButton(T("Remove"), vstGroup);
    vstButtons->addWidget(vstAdd);
    vstButtons->addWidget(vstRemove);
    vstButtons->addStretch(1);
    vstBox->addLayout(vstButtons);
    QStringList systemFolders;
    for (const auto& f : audio::vst3::defaultFolders()) systemFolders << QDir::toNativeSeparators(QString::fromStdString(f));
    m_vst3SystemCheck = new QCheckBox(T("Also search the system's VST3 folders"), vstGroup);
    m_vst3SystemCheck->setChecked(current.vst3SystemFolders);
    m_vst3SystemCheck->setToolTip(systemFolders.join('\n'));
    vstBox->addWidget(m_vst3SystemCheck);
    connect(vstAdd, &QPushButton::clicked, this, [this]() {
        const QString d = utau::ui::getExistingDirectory(this, T("Select a Folder of VST3 Plugins"));
        if (!d.isEmpty() && m_vst3List->findItems(d, Qt::MatchExactly).isEmpty()) m_vst3List->addItem(d);
    });
    connect(vstRemove, &QPushButton::clicked, this, [this]() { qDeleteAll(m_vst3List->selectedItems()); });
    root->addWidget(vstGroup);
    if (phoneUi()) vstGroup->hide(); // there are none for a phone
    root->addStretch(1);
    return page;
}

void SettingsDialog::showTab(const QString& name) {
    const int i = static_cast<int>(m_tabNames.indexOf(name));
    if (m_tabs && i >= 0) m_tabs->setCurrentIndex(i);
}

AppSettings SettingsDialog::settings() const {
    AppSettings out = m_base;
    out.resamplerMode = m_resampCombo->currentData().toInt();
    out.externalResamplerPath = m_resampPathEdit->text().trimmed();
    if (!out.externalResamplerPath.isEmpty() && !out.externalResamplers.contains(out.externalResamplerPath)) {
        out.externalResamplers.prepend(out.externalResamplerPath);
    }
    out.wavtoolMode = m_wtCombo->currentData().toInt();
    out.externalWavtoolPath = m_wtPathEdit->text().trimmed();
    out.f0Method = m_f0Combo->currentData().toInt();
    out.maxPsolaStretch = m_maxStretchSpin->value();
    out.minCrossfadeMs = m_minCrossfadeSpin->value();
    out.phonemizerReleases = m_releasesCheck->isChecked();
    out.phonemizerBreaths = m_breathsCheck->isChecked();
    out.phonemizerStarts = m_startsCheck->isChecked();
    out.noteCacheMb = m_noteCacheSpin->value();
    out.diskCacheMb = m_diskCacheSpin->value();
    out.audioDevice = m_deviceCombo->currentData().toString();
    out.streamPrimeSec = m_primeSpin->value();
    out.optimizeCrossfades = m_optimizeCheck->isChecked();
    out.envelopeLink = m_linkCheck->isChecked();
    out.showMinimap = m_minimapCheck->isChecked();
    out.showArrangement = m_layersCheck->isChecked();
    out.showAliases = m_aliasesCheck->isChecked();
    out.showWaves = m_wavesCheck->isChecked();
    out.showPortrait = m_portraitCheck->isChecked();
    out.metronome = m_metronomeCheck->isChecked();
    out.countIn = m_countInCheck->isChecked();
    out.followPlayhead = m_followCheck->isChecked();
    out.followContinuous = m_continuousCheck->isChecked();
    out.followVertical = m_verticalCheck->isChecked();
    out.followSmoothing = m_smoothCombo->currentIndex();
    out.midiKeyboard = m_midiCombo->currentData().toString();
    out.defaultTempo = m_defaultTempoSpin->value();
    out.defaultFlags = m_defaultFlagsEdit->text().trimmed();
    out.auditionOnClick = m_auditionCheck->isChecked();
    out.undoSteps = m_undoSpin->value();
    out.autosaveMinutes = m_autosaveSpin->value();
    out.colorTheme = m_themeEditor->activeThemeName();
    out.language = m_languageCombo->currentData().toString();
    out.uiScalePercent = m_scaleCombo->currentData().toInt();
    out.antialiasing = m_aaCombo->currentData().toInt();
    out.discordPresence = m_discordCheck->isChecked();
    out.discordShowProject = m_discordProjectCheck->isChecked();
    out.discordShowSinger = m_discordSingerCheck->isChecked();
    out.discordShowStats = m_discordStatsCheck->isChecked();
    out.discordShowResampler = m_discordResamplerCheck->isChecked();
    out.discordShowButton = m_discordButtonCheck->isChecked();
    out.discordTimer = m_discordTimerCombo->currentData().toInt();
    out.renderThreads = m_threadsCombo->currentData().toInt();
    if (m_gpuCheck->isEnabled()) { // with no card found, the saved choice stays for when there is one
        out.useGpu = m_gpuCheck->isChecked();
        out.gpuIndex = m_gpuCombo->currentData().toInt();
    }
    out.abResamplerMode = m_abResamplerCombo->currentData().toInt();
    out.abFlags = m_abFlagsEdit->text().trimmed();
    out.singersDir = m_singersDirEdit->text().trimmed();
    out.vst3Folders.clear();
    for (int i = 0; i < m_vst3List->count(); ++i) out.vst3Folders << m_vst3List->item(i)->text();
    out.vst3SystemFolders = m_vst3SystemCheck->isChecked();
    return out;
}

} // namespace utau::ui

// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/tools/ColorTheme.hpp"

#include <QDialog>
#include <QString>
#include <QStringList>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLineEdit;
class QSpinBox;

class QListWidget;
class QTabWidget;

namespace utau::ui {

class ColorThemeEditor;

struct AppSettings {
    // Engine
    int resamplerMode = 0; // 0 = Tainah, 1 = Builtin TD-PSOLA, 2 = External, 3 = world4utau, 4 = macres, 5 = hifisampler, 6 = neural-resampler (both from Features)
    QString externalResamplerPath;       ///< The external resampler in use (when the mode is External)
    QStringList externalResamplers;      ///< External resamplers offered in the toolbar's list
    int renderThreads = 0;               ///< Notes rendered at once; 0 = as many as the processor has cores
#ifdef __APPLE__
    bool useGpu = false;                 ///< hifisampler on the video card; on a Mac the processor is faster
#else
    bool useGpu = true;                  ///< hifisampler on the video card
#endif
    int gpuIndex = -1;                   ///< Which card (core::Gpu::index); -1 = automatic
    int wavtoolMode = 0;   // 0 = Smooth, 1 = External, 2 = Classic
    QString externalWavtoolPath;
    int f0Method = 2;      // 2 = DIO (fast), 1 = Harvest (accurate)
    double maxPsolaStretch = 1.5; ///< PSOLA stretch ceiling; above it the note uses Tainah. 0 = no limit
    double minCrossfadeMs = 0.0; ///< Lengthens shorter oto.ini overlaps up to this; 0 = use the oto.ini as it is
    bool optimizeCrossfades = true; ///< Crossfades in proportion to the note lengths, redone at every edit
    bool phonemizerReleases = true; ///< The phonemizer ends phrases with a release ("a R", "a -")
    bool phonemizerBreaths = true;  ///< The phonemizer ends phrases with a breath ("a BR", "息")
    bool phonemizerStarts = true;   ///< Phrases start with a lead-in from silence ("- k", "-k")
    int noteCacheMb = 128;        ///< Memory budget for rendered notes
    int diskCacheMb = 1000;       ///< Disk budget for the voice analysis cache

    // Audio
    QString audioDevice;          ///< Output device name; empty = system default
    double streamPrimeSec = 1.5;  ///< Rendered audio required before playback starts
    QString midiKeyboard;         ///< The MIDI keyboard listened to, by name; empty = none

    // Editor
    double defaultTempo = 120.0;
    QString defaultFlags;
    bool auditionOnClick = true;
    bool followPlayhead = true;
    bool metronome = false;   ///< Ticks on the beats while playing
    bool countIn = false;     ///< One bar of ticks before playing
    bool followContinuous = true; ///< Smooth scrolling instead of page flips
    bool followVertical = true;   ///< The camera also follows the sounding note up and down
    int followSmoothing = 1; ///< Camera glide: 0 instant, 1 smooth, 2 very smooth, 3 slow
    bool showMinimap = true;
    bool showPortrait = true;   ///< The singer's picture behind the notes
    int portraitOpacity = -1;   ///< Percent; -1: what the voicebank's character.yaml says
    bool portraitFollowsColor = true; ///< The pictures of portraits.yaml change with what is sung
    int portraitTransition = 1;       ///< PianoRollWidget::PortraitTransition
    int arrangementHeight = 0;  ///< Pixels of the layers above the piano roll; 0: as many rows as fit (up to 5)
    bool showArrangement = true; ///< One row per layer above the piano roll, with more than one layer
    int minimapHeight = 34;
    bool showWaves = true;        ///< Waveform under each note
    bool showAliases = true;
    bool envelopeLink = true;
    int undoSteps = 128;          ///< Undo history depth
    int autosaveMinutes = 5;      ///< 0 = autosave off

    // Colors
    QString colorTheme = "UTAU-RT"; ///< Piano roll theme name (see ColorThemeEditor)
    QString language;               ///< "" = system, "en", "pt_BR" (applied at startup)
    int uiScalePercent = 0;         ///< Size of the interface: 0 = the system's, else 50..300 (applied at startup)
    int antialiasing = 4;           ///< Samples of the piano roll's multisampling: 0, 2, 4 or 8 (applied at startup)

    // Discord
    bool discordPresence = false;   ///< Shows what the user is doing on the Discord profile (off until chosen)
    bool discordShowProject = true; ///< ...with the project's file name
    bool discordShowSinger = true;
    bool discordShowStats = true;   ///< notes, layers, tempo
    bool discordShowResampler = false;
    bool discordShowButton = true;
    int discordTimer = 1;           ///< 0 none, 1 since the program started, 2 since the project was opened

    // Paths
    QString singersDir;
    QStringList vst3Folders;        ///< Folders searched for VST3 effects, besides the system's
    bool vst3SystemFolders = true;  ///< Also search where the system installs VST3 plugins
    QString lastVoicebankDir;
    QStringList recentProjects;

    // Comparar A/B: B renders with this resampler and these project flags (A is the current choice).
    int abResamplerMode = 4;
    QString abFlags = QStringLiteral("g-8 B20 P86");

    static AppSettings load();
    void save() const;
    void addRecentProject(const QString& path);
};

class SettingsDialog : public QDialog {
    Q_OBJECT

public:
    /// `hifisampler`: it is installed, so it is offered as a resampler.
    /// `hifisampler` and `neuralResampler`: whether those resamplers are installed (Features).
    SettingsDialog(const AppSettings& current, bool hifisampler, bool neuralResampler, QWidget* parent = nullptr);
    AppSettings settings() const;
    /// Opens on the tab with this (untranslated) name: "Paths", "Playback"...
    void showTab(const QString& name);

signals:
    /// Apply was pressed: settings() holds the choices and the user themes are saved; the dialog stays open.
    void applied();
    /// A theme to show for now (hovered or chosen in the Colors tab); Cancel should restore the saved one.
    void colorThemePreview(const utau::core::ColorTheme& theme, bool automatic);

private:
    QWidget* buildRenderingTab(const AppSettings& current, bool hifisampler);
    QWidget* buildAdvancedTab(const AppSettings& current, bool hifisampler);
    QWidget* buildAppearanceTab(const AppSettings& current);
    QWidget* buildPlaybackTab(const AppSettings& current);
    QWidget* buildEditorTab(const AppSettings& current);
    QWidget* buildPathsTab(const AppSettings& current);

    AppSettings m_base;
    QTabWidget* m_tabs = nullptr;
    QStringList m_tabNames;

    QListWidget* m_vst3List = nullptr;
    QCheckBox* m_vst3SystemCheck = nullptr;

    // Engine
    QComboBox* m_resampCombo = nullptr;
    QLineEdit* m_resampPathEdit = nullptr;
    QComboBox* m_wtCombo = nullptr;
    QLineEdit* m_wtPathEdit = nullptr;
    QComboBox* m_f0Combo = nullptr;
    QDoubleSpinBox* m_maxStretchSpin = nullptr;
    QDoubleSpinBox* m_minCrossfadeSpin = nullptr;
    QCheckBox* m_releasesCheck = nullptr;
    QCheckBox* m_breathsCheck = nullptr;
    QCheckBox* m_startsCheck = nullptr;
    QSpinBox* m_noteCacheSpin = nullptr;
    QSpinBox* m_diskCacheSpin = nullptr;

    // Options that are also in the menus and the toolbar
    QCheckBox* m_optimizeCheck = nullptr;
    QCheckBox* m_linkCheck = nullptr;
    QCheckBox* m_minimapCheck = nullptr;
    QCheckBox* m_layersCheck = nullptr;
    QCheckBox* m_aliasesCheck = nullptr;
    QCheckBox* m_wavesCheck = nullptr;
    QCheckBox* m_portraitCheck = nullptr;
    QCheckBox* m_metronomeCheck = nullptr;
    QCheckBox* m_countInCheck = nullptr;
    QCheckBox* m_followCheck = nullptr;
    QCheckBox* m_continuousCheck = nullptr;
    QCheckBox* m_verticalCheck = nullptr;
    QComboBox* m_smoothCombo = nullptr;

    // Playback
    QComboBox* m_deviceCombo = nullptr;
    QDoubleSpinBox* m_primeSpin = nullptr;
    QComboBox* m_midiCombo = nullptr;

    // Editor
    QDoubleSpinBox* m_defaultTempoSpin = nullptr;
    QLineEdit* m_defaultFlagsEdit = nullptr;
    QCheckBox* m_auditionCheck = nullptr;
    QSpinBox* m_undoSpin = nullptr;
    QSpinBox* m_autosaveSpin = nullptr;

    // Paths
    QLineEdit* m_singersDirEdit = nullptr;

    // Colors
    ColorThemeEditor* m_themeEditor = nullptr;
    QComboBox* m_languageCombo = nullptr;

    // Advanced
    QComboBox* m_scaleCombo = nullptr;
    QComboBox* m_aaCombo = nullptr;
    QComboBox* m_threadsCombo = nullptr;
    bool m_neural = false; ///< neural-resampler is installed
    QCheckBox* m_gpuCheck = nullptr;
    QComboBox* m_gpuCombo = nullptr;
    QComboBox* m_abResamplerCombo = nullptr;
    QLineEdit* m_abFlagsEdit = nullptr;
    QCheckBox* m_discordCheck = nullptr;
    QCheckBox* m_discordProjectCheck = nullptr;
    QCheckBox* m_discordSingerCheck = nullptr;
    QCheckBox* m_discordStatsCheck = nullptr;
    QCheckBox* m_discordResamplerCheck = nullptr;
    QCheckBox* m_discordButtonCheck = nullptr;
    QComboBox* m_discordTimerCombo = nullptr;
};

} // namespace utau::ui

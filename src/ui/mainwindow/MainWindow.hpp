// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <unordered_set>
#include <unordered_map>
#include "core/system/ThreadGroup.hpp"
#include "core/tools/Phrases.hpp"
#include "audio/engine/CrossfadeTools.hpp"
#include "audio/playback/AudioPlayer.hpp"
#include "audio/playback/BackingLibrary.hpp"
#include "audio/resamplers/Hifisampler.hpp"
#include "audio/analysis/JunctionAnalysis.hpp"
#include "audio/engine/SynthEngine.hpp"
#include "audio/fx/EffectChain.hpp"
#include "audio/engine/VoicebankCache.hpp"
#include "core/formats/UflossFile.hpp"
#include "core/model/Models.hpp"
#include "core/model/ProjectHistory.hpp"
#include "core/system/UtauPlugin.hpp"
#include "ui/app/Recovery.hpp"
#include "ui/dialogs/CommandPalette.hpp"
#include "ui/dialogs/ExportDialog.hpp"
#include "ui/pianoroll/PianoRollWidget.hpp"
#include "ui/dialogs/SettingsDialog.hpp"
#include "ui/showcase/ShowcaseScene.hpp"
#include "ui/widgets/StartPage.hpp"

class QBoxLayout;
class QDialog;
class QFrame;
class QSplitter;
class QStackedWidget;
class QTableView;
class QLineEdit;

#include <QHash>
#include <QElapsedTimer>
#include <QMainWindow>
#include <QPointer>
#include <QMap>
#include <QSet>
#include <QStandardPaths>

#include <array>
#include <map>
#include <set>
#include <optional>
#include <memory>
#include <mutex>
#include <atomic>
#include <span>
#include <thread>
#include <vector>

class QButtonGroup;
class QCheckBox;
class QVariantAnimation;
class QCloseEvent;
class QDragEnterEvent;
class QDropEvent;
class QComboBox;
class QDoubleSpinBox;
class QGroupBox;
class QHBoxLayout;
class QAction;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QMenu;
class QProgressBar;
class QScrollArea;
class QSlider;
class QPushButton;
class QSpinBox;
class QTabWidget;
class QTimer;
class QToolButton;
class RenderProgressOverlay;

namespace utau::core {
class OnnxModel;
}

namespace utau::core::autopitch {
struct Curve;
struct Take;
}

namespace utau::ui::fx {
class EffectsWindow;
}

namespace utau::ui {
class SearchField;
class BankTableModel;

class FeatureManager;
class DiscordPresence;

class OtoEditorWidget;
class ArrangementWidget;
class MinimapWidget;
class MidiKeyboard;
class IconKey;
class JunctionBalloon;
class JunctionPanel;
class MetalToolBar;
class SidePanel;
class SideSplitter;
class NoteActionBar;
class VibratoPreview;
class OtoPreview;

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

protected:
    void closeEvent(QCloseEvent* event) override;
    /// Files dropped on the window: audio becomes instrumentals, a project opens, a voicebank archive installs.
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private slots:
    void onNewProject();
    void onOpenProject();
    void onImportUstx();
    /// Opens a project of another format through core::importProjectFile.
    void openImportedPath(const QString& path);
    void showEditor();  ///< The piano roll and its tools, instead of the start page
    QWidget* buildBankPage();   ///< The voice bank page: the summary, the problems and the entry editor
    void validateBank();        ///< Checks the bank and lists what needs attention
    void showPage(int index);   ///< Piano roll (0) or voice bank (1)
    void stopAudioWork();       ///< Stop playback, or the background render when not playing
    void applyBankFilter();     ///< Rows of the alias table for the filter and the search
    void refreshStartBanks();   ///< The cards of the voicebanks under the singers folder
    void validateStartBank(const QString& dir);
    void openStartBank(const QString& dir);
    void chooseBankFolder();
    void showStart();   ///< The start page, with the recent projects
    void onSaveProject();
    void onSaveProjectAs();
    void onAutosave();
    void offerRecovery(); ///< At startup: the autosave copy a crash left behind
    void offerCrashReport(); ///< At startup, when the last run crashed
    void copyProblemReport();
    void reportBug(); ///< The report window, with the log of the last crash or of this run
    void onPlayPressed(); ///< Play / Pause as the person asked for it: with the count-in, if on
    void onExportWav();
    void onShowcase(); ///< The song as a video (MainWindowShowcase.cpp)
    void runExport(const ExportRequest& req, const ExportInfo& info);
    void onLoadOtoIni();
    void onLoadVoicebankDir();
    void onOpenSettings();
    void openCommandPalette();
    std::vector<CommandPalette::Item> paletteItems();
    void onUndo();
    void onRedo();
    void onPlayToggle();
    void onStop();
    void onPause();
    void onPlaybackTick();
    void onNoteSelected(int noteId);
    void onNotesChanged();
    void onInspectorEdited();
    /// Copies the voice color chosen in one of the two combos to the other one.
    void mirrorVoiceColor(QComboBox* from);
    /// Vibrato on the selected notes, or off again when they all have it.
    void toggleVibratoOnSelection();
    /// The same edits, shown on the piano roll only while a knob is turned: no undo step, no recount.
    void previewInspectorEdit();
    /// Writes the notes as the inspector wants them into `out`. False if they are the ones already on the roll.
    bool inspectorEdits(std::vector<core::Note>& out);
    /// Opens the entry `entry` of the voicebank in the Oto editor (the Voice bank page shows it).
    void openOtoEntry(int entry);
    void onOtoEntryEdited(const core::OtoEntry& updated);
    void onOtoAuditionRequested(const core::OtoEntry& entry, int playMode = 2, int noteNum = 60);
    void onOtoFrqEdited(const core::OtoEntry& entry, const core::FrqData& frq, bool save);
    /// Writes a .frq next to every WAV of the bank, made with `method` (an audio::FrqMethod), in the background.
    /// `only`: these WAVs (relative paths); empty: every WAV of the bank.
    void generateAllFrq(int method, const std::vector<std::string>& only = {});
    QList<int> selectedBankEntries() const; ///< Entries of the rows selected in the alias sheet
    void onBankCellEdited(int entry);
    void renameCurrentBankEntry();
    void duplicateBankEntries(const QList<int>& entries);
    void deleteBankEntries(const QList<int>& entries);
    void bankEntriesChanged(int select); ///< After entries were added or removed
    void onOtoSaveRequested();
    void onNoteAuditionRequested(const core::Note& note);
    void onKeyAuditionRequested(int midiNote);

private:
    /// Right click on notes (MainWindowNoteMenu.cpp): the menu, the edits it makes, and the ones it needs.
    void showNoteContextMenu(const QList<int>& ids, const QPoint& globalPos, const QPoint& pos);
    /// Applies `edit` to the notes `ids`, as one undo step. Returns how many of them changed.
    int editNotes(const QList<int>& ids, const std::function<void(core::Note&)>& edit);
    /// Converts the lyrics of the notes `ids`; rests and conversions that give nothing stay.
    void convertLyrics(const QList<int>& ids, const std::function<std::string(const std::string&)>& convert);
    void editOtoOfNote(int noteId);
    void setupMenuBar();
    // Phone layout (MainWindowPhone.cpp): Android only, with one bar of touch keys in place of the toolbar.
    static bool phoneLayout();
    void setupPhoneChrome();
    void useDisplayCutout();
    void phoneBack();         ///< The Back key: closes what is open over the notes, then leaves
    void updatePhoneLayout(); ///< Rows of keys for the orientation, and the side panel's place
    void resizeEvent(QResizeEvent* event) override;
    QScrollArea* makePhoneBar();
    /// `spread`: the spare width goes between the keys; otherwise before the last one.
    void arrangePhoneKeys(QScrollArea* bar, const QList<QWidget*>& keys, bool spread);
    void placePhoneToast();
    QScrollArea* m_phoneTop = nullptr;   ///< Menu, playback, history and the side panel; on its side, the tools too
    QScrollArea* m_phoneTools = nullptr; ///< The edit tools, under the thumb (portrait)
    QWidget* m_phoneModes = nullptr;     ///< Notes, Pitch, Transitions, Voice: the last row, or beside the lane tabs
    QHBoxLayout* m_phoneLaneRow = nullptr; ///< The lane tabs, with room for the modes before them
    QLabel* m_phoneToast = nullptr;      ///< The messages of the status bar, which a phone has no room for
    void setupNoteActions();
    void placeNoteActions();             ///< Beside the active note, or hidden
    NoteActionBar* m_noteActions = nullptr;
    SideSplitter* m_sideSplitter = nullptr;
    QWidget* m_phoneLaneTabs = nullptr;  ///< The area that scrolls the lane tabs
    bool m_phoneSheet = false;           ///< The properties are open under the notes: no lane beside them
    QToolButton* m_phoneProps = nullptr; ///< The key that shows the side panel
    QToolButton* m_phoneResampler = nullptr; ///< Before the lane tabs, in Voice
    QList<QWidget*> m_phoneTopKeys, m_phoneToolKeys;
    int m_phonePortrait = -1;            ///< How the bars are laid out now: portrait or not; -1 before the first time
    void buildFileMenu();
    void buildEditMenu();
    void buildViewMenu();
    void buildPlaybackMenu();
    void buildNotesMenu();
    void buildVoiceMenu();
    void buildToolsMenu();
    void buildHelpMenu();
    void setupToolBar();
    void buildToolBarRow1(QWidget* headerWidget, QHBoxLayout* row1);
    void buildToolBarRow2(QWidget* headerWidget, QHBoxLayout* row2);
    void setupCentralUi();
    QWidget* buildLaneBar(QWidget* parent);
    /// Every lane there is, with the flags the current resampler understands.
    std::vector<PianoRollWidget::Lane> laneCatalog() const;
    void loadLanes();
    void saveLanes() const;
    void showLanes(); ///< Those of the current mode, in the piano roll and in the bar
    void toggleLane(const QString& tag);
    void choosePhoneLane(const QString& tag); ///< Phones show one lane at a time: opens it, or closes it if open
    void setEditMode(int mode);
    void chooseMode(int mode); ///< As if its button was clicked

    void setupJunctions();
    void stopWork();
    void scheduleAnalysis(); ///< The notes or the voice changed
    void resumeWork();
    void startAnalysis();
    void startFix();
    const audio::JunctionReport* junctionReport(int noteId) const;
    QString junctionTitle(const audio::JunctionReport& r) const;
    audio::JunctionKind shownKind(const audio::JunctionReport& r) const; ///< Good when it was ignored
    void showJunctions();
    void selectJunction(int noteId, bool selectNotes);
    void showFix();
    void placeBalloon();
    void stepJunction(int dir);
    void applyJunctionFix();
    void ignoreJunction();
    std::span<const float> junctionClip(const audio::JunctionReport& r) const;
    void startLoop();
    void listenToJunctions();
    void onAuditionTick();
    void stopAudition();
    void runCommand(const QString& name);
    QHash<QString, QAction*> menuCommands() const;
    QWidget* buildSidePanel();
    QGroupBox* createLayersPanel(QWidget* parent);
    void showLayerMenu(int idx, const QPoint& globalPos);
    void renameLayer(int idx);
    void editLayer(int index); ///< Puts another layer on the piano roll, with its notes in view
    void stepLayer(int step);  ///< The next (1) or the previous (-1) layer
    void toggleLayer(int index, bool core::Track::* flag); ///< Mute or solo
    void createArrangement(QWidget* parent);
    void syncArrangement();
    /// Shows a project whose blocks were moved, pasted or deleted, and records the undo step.
    void applyBlockEdit(const std::vector<core::NoteGroup>& blocks);
    bool chooseLayerColor(int idx); ///< Opens the color picker; true if the color changed

    // Instrumentals: audio files played along with the project, each shown as a band under the ruler.
    QWidget* createBackingRow(QWidget* parent); ///< The "♪" rows on top of the Layers list
    void onImportBacking();                      ///< Asks for audio files and adds them
    void addBackingFiles(const QStringList& paths); ///< Each file becomes one more instrumental once it loads
    /// Decodes `path` in the background. With `replaceIndex` >= 0 that instrumental gets the file (Locate);
    /// with `add`, a new instrumental is added once it loads. Either way the user hears of a failure.
    void startBackingLoad(const std::string& path, int replaceIndex = -1, bool add = false);
    void removeBacking(int index);
    void locateBacking(int index);
    void showBackingMenu(int index, const QPoint& globalPos);
    void syncBackingFromProject(); ///< After a project is opened, or undo/redo: load what the project names
    void applyBacking();           ///< Shows the project's instrumentals in the roll, the player and the rows
    void pushBackingToPlayer();    ///< Tells the player where and how loud each one plays
    void updateBackingRow();
    void scheduleBackingUndo();    ///< One undo step for a run of small changes (spin box, slider)
    /// "Convert to vocal arrangement": GAME (or SOME) turns instrumental `index` into a new layer of notes.
    void convertBackingToNotes(int index);
    /// True when GAME or SOME and what they need are installed; else offers to install them.
    bool ensureTranscriptionModels();
    void handleDroppedFiles(const QStringList& paths);
    void installVoicebankArchive(const QString& archive); ///< Looks inside; installs it if it holds a voicebank
    void setupShortcuts();
    void applySettings();
    void updateDiscord();          ///< Tells Discord the project, the singer and whether it plays
    void loadDemoProject();
    /// The part of startup that waits for the window's first paint: the last voicebank, the file given
    /// on the command line, the audio device.
    void finishStartup();
    void openProjectPath(const QString& path);
    bool saveProjectTo(const QString& path);
    void saveProjectAs(bool asUfloss); ///< `asUfloss`: offers .ufloss first, even for a .ust
    /// The open project as a .ufloss at `path` has it; with no path, for a copy kept anywhere.
    core::UflossDocument projectDocument(const QString& path) const;
    /// Opens a project read from `path`, which is where it is saved from now on.
    void showDocument(core::UflossDocument doc, const QString& path);
    void forgetShowcase();
    bool maybeSaveChanges();
    bool maybeSaveOto(); ///< Asks about unsaved oto.ini values; false = stay
    void setDirty(bool dirty);
    void updateWindowTitle();
    void placeFileLabel();
    void applyColorTheme();
    /// Shows a theme without saving it (a preview); applyColorTheme() brings back the saved one.
    void showColorTheme(const core::ColorTheme& theme, bool automatic);
    void refreshRecentMenu();
    void syncInspectorFromNote(int noteId);
    void pushUndoSnapshot();
    void resetHistory();
    void applyProjectToUi();
    void restoreHistoryState(core::Project state);
    void refreshOtoList();
    void refreshVoiceColors();
    /// Fills the singer list. Returns a warning, also shown, if the chosen folder has no UTAU voicebank.
    QString scanSingersFolder();
    void loadVoicebankDirectory(const QString& dir);
    void applyMode2PointsToSelected();
    void applyAutoVibratoToSelected();
    void setAutoVcv(bool on);
    /// Turns the phonemizer's release ("a R") and breath at the end of phrases on or off, and keeps it.
    void setAutoEndings(bool releases, bool breaths);
    void setAutoStarts(bool on);
    void updateDurationLabel();
    void updatePhonemizerLabel();
    QPushButton* m_autoVcvBtn = nullptr;
    QPushButton* m_durationBtn = nullptr;
    QPushButton* m_phonemizerBtn = nullptr;
    QList<QWidget*> m_transitionBarItems; ///< Transitions tools of the second toolbar row
    QList<QWidget*> m_voiceBarItems;      ///< Voice tools of the second toolbar row
    QComboBox* m_resamplerCombo = nullptr;
    void updateModeBars(); ///< Shows the tools of the current mode in the second toolbar row
    QList<QWidget*> m_noteBarItems; ///< Notes and Transitions tools of the second toolbar row
    QList<QWidget*> m_pitchBarItems; ///< Pitch tools of the second toolbar row
    void clearPitchOnSelected();
    /// The classic UTAU envelope buttons. They act on the selected notes when there are two or
    /// more, and on the whole layer otherwise.
    enum class EnvelopeTool { Acpt, P2P3, P1P4, Opt, Reset };
    void applyEnvelopeTool(EnvelopeTool tool);
    /// Crossfade lengths of the same notes; `onlyNoteId` limits it to the crossfade into that note
    /// (or to the selection it is part of).
    void changeCrossfades(audio::CrossfadeLength mode, double value, int onlyNoteId = -1);
    void applyEnvelopePreset(audio::EnvelopePreset preset);
    void fillCrossfadeMenu(QMenu* menu, int onlyNoteId = -1);
    QString crossfadeSummary(const std::vector<core::Note>& notes, const std::unordered_set<int>& selected);
    std::uint64_t cacheUsageBytes() const;
    void clearAllCaches();
    void askBatchLyrics(); ///< In a window of its own
    void applyBatchLyrics();
    void syncBatchLyrics(); ///< Shows the lyrics of the selected notes in the Lyric field
    void syncActiveTrackFromRoll();
    void switchActiveTrack(int index);
    void refreshLayersList();
    void updateGhostTracks();
    void syncAliasLabel();
    /// The parts of the Note and Vibrato pages that are not plain values: transition, length, previews.
    void syncNoteExtras();
    /// The selected notes, the active one first.
    QList<int> selectedNoteList() const;
    /// Plays the note through the voicebank, up to `maxMs` long.
    void auditionNote(const core::Note& note, double maxMs, bool held = false);
    void releaseHeldAudition();
    // MIDI keyboard (MainWindowMidi.cpp): its keys sing; with Step Input they also write notes.
    void applyMidiKeyboard();
    void onMidiKeyPressed(int key, int velocity);
    void onMidiKeyReleased(int key);
    /// Writes a note of the default length at the playhead, over what starts there, and moves on.
    void stepInputNote(int key);
    static constexpr double kHeldAuditionMs = 4000.0; ///< Longest a held note sounds
    static constexpr int kShortAuditionMs = 240;      ///< A quick click sounds this long
    /// The side panel's Bank page (MainWindowVoicebank.cpp): the bank, its aliases, and the one picked.
    QWidget* buildSideBankPage(QWidget* parent);
    void applySideBankFilter();
    void showSideBankEntry(int entry);
    void editSideBankEntry();      ///< The values typed in the Bank page, into the entry shown
    void applyOtoChange();         ///< After an entry of m_voicebank changed: the cache, the renders
    void syncSideBankCard();       ///< Name, picture and size of the bank on top of the Bank page
    QWidget* makeLayerRow(int index); ///< One row of the Layers list (MainWindowLayers.cpp)
    void addLayer(bool duplicateActive);
    void moveActiveLayer(int step);
    void moveLayer(int from, int to);
    /// The voicebank the layer sings with: its own singer's, else the project's.
    const core::Voicebank& voicebankForTrack(const core::Track& track) const;
    /// Picture, name and portrait of the active layer's singer, in the toolbar and the piano roll.
    void syncSingerDisplay();
    static QPixmap defaultSingerIcon(qreal dpr);
    void addPortraitMenu(QMenu* viewMenu);
    // Pictures that change with what is sung (MainWindowPortraits.cpp).
    void updateSingerLook();                  ///< Shows the pictures of the current note
    const core::Note* portraitNote() const;   ///< Playing: under the playhead; else the selected one
    QPixmap singerPicture(const QString& path, bool cut);
    void showSingerIcon(const QPixmap& icon); ///< The toolbar's, fading
    QString layerIconPath(int index);         ///< The icon of the rule the layer uses most
    QPixmap layerFace(int index, const QString& folder, int size);
    void addPortraitChoices(QMenu* menu);
    void openPortraitMapDialog();
    void deleteLayer(int idx);
    void setLayerSinger(int idx, const QString& dir);  ///< Empty: the project's voicebank
    void setLayerPhonemizer(int idx, const QString& name);
    void addSingerMenu(QMenu* parent, int idx);
    void addPhonemizerChoices(QMenu* menu, const std::string& current, const QString& inheritLabel,
                              const std::function<void(const QString&)>& apply);
    QString phonemizerLabel(const std::string& name) const;
    void addLayerVoiceMenus(QMenu* menu, int idx);
    void addLayerActions(QMenu* menu, int idx);

    // Effects of the layers (MainWindowEffects.cpp)
    /// `target`: a layer's index, or kBackingFx + an instrumental's.
    static constexpr int kBackingFx = 1 << 20;
    void openEffects(int target);
    std::vector<core::EffectSlot>* effectsOf(int target); ///< Null: there is no such layer or instrumental
    /// The key of its chain in m_trackFx: the layer's id; below zero, an instrumental.
    int fxKey(int target) const { return target >= kBackingFx ? -1 - (target - kBackingFx) : m_project.tracks[static_cast<size_t>(target)].id; }
    std::shared_ptr<audio::fx::EffectChain> backingChain(int index) const; ///< Null: it has no effects
    void openSettingsAt(const QString& tab);
    void takeSettings(const AppSettings& chosen); ///< Saves and applies the settings from the dialog (OK or Apply)
    /// Makes each layer's chain match its effects. Changing which effects there are, or loading a
    /// VST3 state, waits for `renderStopped`.
    void syncTrackEffects(bool renderStopped);
    bool effectsNeedRebuild() const;
    /// The chains for a render, as they are now.
    audio::fx::EffectsForTrack effectsForRender() const;
    void refreshEffectsWindow();
    void effectsFollowProject();
    void saveEditedPluginStates();
    int effectCount(int trackIndex) const;
    struct TrackFx {
        std::shared_ptr<audio::fx::EffectChain> chain;
        std::vector<std::string> states; ///< The VST3 state each slot's plugin holds
        std::vector<QString> errors;     ///< Why a slot's plugin could not be loaded
    };
    std::map<int, TrackFx> m_trackFx; ///< By core::Track::id
    QPointer<fx::EffectsWindow> m_effectsWindow;
    int m_effectsTrack = -1;
    /// The layers of this playback and how they sound: volume, pan, mute, solo and effects are applied as
    /// the song plays.
    void startLayerMix();
    void updateLayerMix();
    std::vector<int> m_mixLayers;  ///< core::Track::id of each layer the player has
    std::set<int> m_mixLeftOut;    ///< Layers that were muted when it started: they have no voice yet
    QTimer* m_mixRestartTimer = nullptr;
    QTimer* m_fxStateTimer = nullptr;
    std::set<std::pair<int, int>> m_fxEditedPlugins; ///< Layer and slot of VST3s edited since the last save
    void setNotesPhonemizer(const QList<int>& ids, const QString& name);
    void convertLyricStyleOf(const QList<int>& ids, int from, int to); ///< core::LyricStyle values
    void moveNotesToLayer(const QList<int>& ids, int layer, bool copy);
    void extendNotesToNext(const QList<int>& ids);
    void splitNotes(const QList<int>& ids);
    void joinNotes(const QList<int>& ids);
    void addNoteMenuExtras(QMenu& menu, const QList<int>& ids);
    void addLyricStyleActions(QMenu* lyric, const QList<int>& ids);
    void syncLayerInfo();
    void syncTimingFields(); ///< Preutterance, overlap and STP of the selected note
    void refreshCrossfades();
    void showCrossfades(const std::vector<audio::NoteTiming>& timings);
    void showEnvelopes(const std::vector<audio::NoteTiming>& timings); ///< The line over each note
    void showGhosts(const std::vector<audio::NoteTiming>& timings);   ///< VC transitions under the notes
    void showPhonemes(const std::vector<audio::NoteTiming>& timings); ///< Fills the Phonemes lane
    void showVoicebankProfile();
    void refreshPluginsMenu();
    void buildFeaturesMenu();
    void refreshFeaturesMenu();
    void runHarmonyGenerator();
    void runAutoPitch();
    /// Lets the user shape the predicted curve, previewing it on the piano roll, and applies it.
    /// Runs the model on another thread; `done` gets the curve, or an error, on this one.
    void drawAutoPitch(const std::vector<core::Note>& notes, const core::TempoMap& tempo, const core::autopitch::Take& take,
                       std::function<void(const core::autopitch::Curve&, const std::string&)> done);
    void refineAutoPitch(const core::autopitch::Curve& curve, const core::TempoMap& tempo);
    void runUtauPlugin(const core::UtauPluginInfo& plugin);
    void openPrefixMapDialog();
    void setupPhonemizers();
    void fillPhonemizerMenu(QMenu* menu);
    /// File of a phonemizer: the user's folder, then the ones built in. Empty if there is none.
    QString phonemizerPath(const QString& name) const;
    QString phonemizerStamp() const;
    QString dictionaryPath(const QString& name) const;
    std::shared_ptr<const core::PhonemizerDictionary> loadDictionary(const QString& name);
    /// Reads the project's phonemizer. False if it is the one already in use.
    bool loadPhonemizer();
    /// Voicebanks and phonemizers the layers and notes name (core::Track::voiceDir, ::phonemizer):
    /// loads what is new, drops what nothing names. True if what sings changed.
    bool syncLayerVoices();
    /// The voicebank a layer sings with: its own singer, else the project's.
    audio::VoicebankCache& cacheForTrack(const core::Track& track);
    audio::VoicebankCache& activeCache() { return cacheForTrack(m_project.activeTrack()); }
    /// The piano roll's notes, with the active layer's phonemizer where a note names none.
    std::vector<core::Note> activeNotesForEngine() const;
    std::shared_ptr<const core::Phonemizer> parseNamedPhonemizer(const QString& name, const QString& bankRoot);
    QStringList phonemizerNames() const;
    /// Language code of a phonemizer: the "language =" of its file, else what its name starts with
    /// ("PT-BR VCCV"); empty when neither says.
    QString phonemizerLanguage(const QString& name) const;
    /// The phonemizers `names` in a submenu per language of `menu`; `add` puts one in a submenu.
    /// The submenu holding `current` is in bold.
    void addPhonemizersByLanguage(QMenu* menu, const QStringList& names, const QString& current,
                                  const std::function<void(QMenu*, const QString&)>& add);
    void phonemizerChanged(); ///< Shows, and plays, the notes with the new aliases
    void choosePhonemizer(const QString& name);
    void editPhonemizer();     ///< In the Phonemizer Builder
    void editPhonemizerText(); ///< In the system's text editor
    /// Opens the builder on `text`. `name`: the phonemizer it edits ("" for a new one); `fixedPath`:
    /// the file it is saved to whatever its name (the voicebank's phonemizer.txt).
    void openPhonemizerBuilder(const QString& text, const QString& name, const QString& fixedPath);
    void newPhonemizer();
    void showPhonemizerGuide();
    void stopRenderThread();
    void haltPlayback();
    void onWineChanged(); ///< It is opening, it opened or it has a problem
    void showWineProblem();
    int currentPlaybackTick() const;
    void setupRenderProgressBar();
    void updateRenderProgress();

    core::Project m_project;
    core::Voicebank m_voicebank;
    std::string m_otoFilePath;
    QString m_projectPath; ///< The open file, .ufloss or .ust: saving writes it in its own format
    std::optional<ShowcaseStyle> m_showcase; ///< The project's; none: it was never opened for it
    bool m_showcaseOwn = false;     ///< It has choices that a .ust does not keep
    bool m_ustNoticeShown = false;  ///< Said once per project that a .ust does not keep the showcase
    std::string m_missingSinger;    ///< Folder of the singer the project asks for, when it is not here
    std::string m_missingSingerName;
    bool m_isDirty = false;
    QHash<QString, QPixmap> m_lookPictures;   ///< Singer pictures already read
    QString m_lookKey;                        ///< What is shown now
    QPixmap m_iconShown;
    std::optional<QString> m_iconPath;        ///< The file m_iconShown came from, empty for the default icon; none: to be shown again
    QVariantAnimation* m_iconAnimation = nullptr;
    QString m_layerIconShown;                 ///< The active layer's face in the list
    std::unordered_map<int, std::pair<std::string, std::string>> m_sungAliases; ///< Note id -> alias, wav
    core::ThreadGroup m_background; ///< Analyses running off the UI thread; waited for on close
    // Loop, metronome and count-in (MainWindowTransport.cpp).
    void addTransportActions(QMenu* playMenu);
    void addTransportKeys(QWidget* parent, QBoxLayout* row);
    void setLoopOn(bool on);
    void setLoopRegion(int fromTick, int toTick);
    void clearLoop();
    void showLoop();
    void restartPlayback(); ///< Goes on from the playhead, after what is played changed
    audio::StreamSetup playbackSetup(int fromTick, int loopFrom, int loopTo, bool countIn) const;
    void pushClicksToPlayer();
    int m_loopFrom = 0, m_loopTo = 0;
    bool m_loopOn = false;
    bool m_countInNext = false;
    int m_lastPlaybackTick = 0;
    QAction* m_optimizeAct = nullptr;
    /// Puts each menu entry and toolbar toggle in step with its setting, after the settings window.
    std::vector<std::function<void()>> m_settingSyncs;
    template <class Control> void followSetting(Control* control, bool AppSettings::*field) {
        m_settingSyncs.push_back([this, control, field]() { control->setChecked(m_settings.*field); });
    }
    QAction* m_loopAct = nullptr;
    QAction* m_metroAct = nullptr;
    QList<QAction*> m_followActs; ///< The follow options of the Playback menu, for the key's menu
    RecoveryStore m_recovery{QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/autosave")};
    AppSettings m_settings;

    audio::VoicebankCache m_vbCache;
    struct LayerVoice {
        core::Voicebank voicebank;
        audio::VoicebankCache cache;
    };
    /// Singers of the layers that sing with another voicebank, by folder. Changed only on this
    /// thread and only when no render is running (stopAudioWork first).
    std::map<std::string, std::unique_ptr<LayerVoice>> m_layerVoices;
    struct NamedPhonemizer {
        QString stamp;
        std::shared_ptr<const core::Phonemizer> phonemizer;
    };
    std::map<QString, NamedPhonemizer> m_namedPhonemizers; ///< By name + bank folder
    QString m_layerVoicesStamp;
    audio::SynthEngine m_synth;
    audio::AudioPlayer m_player;

    QMenu* m_recentMenu = nullptr;
    QMenu* m_pluginsMenu = nullptr;
    QTimer* m_phonemizerTimer = nullptr;
    QLabel* m_phonemizerLabel = nullptr;
    QString m_phonemizerStamp, m_phonemizerSeen; ///< Path, size and date: when it was read, and at the last look
    QString m_phonemizerName, m_phonemizerFile; ///< What loadPhonemizer read last
    QByteArray m_phonemizerText;
    QString m_dictionaryName, m_dictionaryStamp; ///< Dictionary the phonemizer asks for, and the one in m_dictionary
    std::shared_ptr<const core::PhonemizerDictionary> m_dictionary;
    FeatureManager* m_features = nullptr;
    std::shared_ptr<audio::HifisamplerResampler> m_hifisampler; ///< Only while it is the chosen resampler
    QMenu* m_featuresMenu = nullptr;
    /// AutoPitch model, loaded on first use (by the worker thread) and kept for later runs.
    std::shared_ptr<std::unique_ptr<core::OnnxModel>> m_autoPitchModel;
    bool m_autoPitchRunning = false;
    QPointer<QDialog> m_autoPitchDialog; ///< The AutoPitch window while it is open (it does not block)
    QTabWidget* m_tabs = nullptr;
    int m_bankPageIndex = 1;   ///< Index of the voice bank page in m_tabs
    CommandPalette* m_palette = nullptr; ///< The command search (Ctrl+K)
    PianoRollWidget* m_pianoRoll = nullptr;
    MinimapWidget* m_minimap = nullptr;
    ArrangementWidget* m_arrangement = nullptr; ///< Takes the place of the minimap
    std::vector<std::vector<core::Note>> m_blockClip; ///< Blocks copied there, one row per layer
    OtoEditorWidget* m_otoEditor = nullptr;
    QTimer* m_playTimer = nullptr;
    DiscordPresence* m_discord = nullptr;
    QString m_discordProjectPath;      ///< The project the "since" below is about
    qint64 m_discordProjectSince = 0;
    QTimer* m_autosaveTimer = nullptr;
    bool m_playing = false;
    int m_playStartTick = 0;
    std::atomic<bool> m_renderCancel{false};
    std::thread m_renderThread;
    audio::RenderProgress m_renderProgress; ///< Written by the render thread, polled by the UI
    RenderProgressOverlay* m_renderOverlay = nullptr;
    QTimer* m_renderBarHideTimer = nullptr;

    core::ProjectHistory m_history;
    bool m_applyingHistory = false;

    QLabel* m_vbIconLabel = nullptr;
    QComboBox* m_toolCombo = nullptr;
    QDoubleSpinBox* m_bpmSpin = nullptr;
    QComboBox* m_snapCombo = nullptr;
    QComboBox* m_lengthCombo = nullptr;
    QLineEdit* m_batchLyricEdit = nullptr;
    QCheckBox* m_mode2Check = nullptr;
    QLineEdit* m_globalFlagsEdit = nullptr;

    QLineEdit* m_lyricEdit = nullptr;
    QLabel* m_aliasLabel = nullptr;
    QLineEdit* m_transitionEdit = nullptr;   ///< Alias of the transition into the note ("" = automatic)
    QLabel* m_lengthInfo = nullptr;          ///< The length in time and in beats
    QComboBox* m_envelopeCombo = nullptr;    ///< Envelope shapes for the selected notes
    VibratoPreview* m_vibPreview = nullptr;
    QComboBox* m_vibPresetCombo = nullptr;
    QPushButton* m_vibToggleBtn = nullptr;
    std::optional<core::Note> m_noteClipboard; ///< "Copy settings" of the Note page
    std::optional<core::Note> m_vibClipboard;  ///< "Copy" of the Vibrato page
    QComboBox* m_inspectorColorCombo = nullptr; ///< Voice color in the note inspector
    QComboBox* m_voiceColorCombo = nullptr;
    QPushButton* m_abBtn = nullptr; ///< Comparar A/B: plays the voice color (A) or Default (B)
    bool m_voiceCompareB = false;
    int m_installedResampler = -1; ///< The resampler mode the synth has now
    void updateToolBarLayout(); ///< Fits the toolbar to its width: compact search, then Search/Export to row 2
    void installResampler(int mode);
    /// neural-resampler and its two models are installed.
    bool neuralResamplerReady() const;
    void openResamplersDialog();
    void openFeaturesDialog(int tab); ///< FeaturesDialog::Tab
    QIcon singerIcon(const QString& dir); ///< The voicebank's picture, for menus
    QString singerName(const QString& dir); ///< The voicebank's name from character.txt, else its folder
    QString layerSingerFolder(int index) const; ///< The voicebank the layer sings with (the project's if it has none)
    void showVoiceMenu(int noteId, const QPoint& pos); ///< The Voice lane: voice color and tone of the notes
    QString toneLabel(const core::Note& note);       ///< Its chosen tone, named by the prefix map
    bool m_neuralInUse = false; ///< The synth sings with neural-resampler
    /// Drops removed resamplers and wavtools (Features) from the lists and the choice.
    void syncInstalledTools();
    void showPhoneResamplers(QWidget* anchor); ///< The phone's resampler list, shown inside the window
    QFrame* m_phoneResamplerPanel = nullptr;
    void chooseResampler(int index); ///< The user picked a row of the resampler list (toolbar or phone menu)
    void refreshResamplerCombo(); ///< The toolbar list: built-in ones, hifisampler when installed, and the external ones ///< Makes the synth use this resampler mode
    QDoubleSpinBox* m_preutterSpin = nullptr;
    QDoubleSpinBox* m_overlapSpin = nullptr;
    QDoubleSpinBox* m_stpSpin = nullptr;
    QAction* m_minimapAct = nullptr;
    struct NoteTimingMs { double preutterMs = 0.0, overlapMs = 0.0; };
    std::unordered_map<int, NoteTimingMs> m_noteTimings; ///< What each note is rendered with
    QSpinBox* m_noteNumSpin = nullptr;
    QSpinBox* m_lengthSpin = nullptr;
    QSpinBox* m_intensitySpin = nullptr;
    QSpinBox* m_velocitySpin = nullptr;
    QSpinBox* m_consonantSpin = nullptr;
    QSpinBox* m_vowelSpin = nullptr;
    QSpinBox* m_modulationSpin = nullptr;
    QDoubleSpinBox* m_portamentoSpin = nullptr;
    QDoubleSpinBox* m_vibratoSpin = nullptr;      ///< Length (% of the note tail)
    QDoubleSpinBox* m_vibDepthSpin = nullptr;     ///< Depth (cents)
    QDoubleSpinBox* m_vibPeriodSpin = nullptr;    ///< Period (ms)
    QDoubleSpinBox* m_vibFadeInSpin = nullptr;    ///< Fade-in (% of vibrato)
    QDoubleSpinBox* m_vibFadeOutSpin = nullptr;   ///< Fade-out (% of vibrato)
    QDoubleSpinBox* m_vibPhaseSpin = nullptr;     ///< Phase (%)
    QDoubleSpinBox* m_vibOffsetSpin = nullptr;    ///< Pitch offset (% of depth)
    QDoubleSpinBox* m_vibVolLinkSpin = nullptr;   ///< Volume link (-100..100%, OpenUtau volLink)
    QLineEdit* m_noteFlagsEdit = nullptr;

    QListWidget* m_layersList = nullptr;
    QLabel* m_layerInfo = nullptr;
    int m_otoEditorEntry = -1;               ///< Entry of m_voicebank the Oto editor shows
    QLabel* m_sideBankIcon = nullptr;
    QLabel* m_sideBankName = nullptr;
    QLabel* m_sideBankInfo = nullptr;
    QLineEdit* m_sideBankSearch = nullptr;
    QTableView* m_sideBankTable = nullptr;
    BankTableModel* m_sideBankModel = nullptr;
    OtoPreview* m_sideOtoPreview = nullptr;
    std::array<QDoubleSpinBox*, 5> m_sideOtoSpins{}; ///< Offset, consonant, cutoff, preutterance, overlap
    QLabel* m_sideOtoState = nullptr;
    int m_sideBankEntry = -1;
    bool m_otoUnsaved = false;
    bool m_startupFinished = false;
    QString m_shownColorTheme; ///< Name of the theme on screen ("" = automatic), saved or previewed
    QTimer* m_themePreviewTimer = nullptr;
    QString m_themePreviewName; ///< Theme under the mouse in View > Theme
    QString m_singersWarning; ///< Shown in the status bar once startup has finished
    audio::BackingLibrary m_backings; ///< The instrumentals decoded, being decoded, and missing
    bool m_updatingBackingRow = false;
    QTimer* m_backingUndoTimer = nullptr;
    QWidget* m_backingRows = nullptr;       ///< One row per instrumental
    QString m_backingRowsKey;               ///< The files and states the rows show: rebuilt when it changes
    struct BackingRow {
        QLabel* name = nullptr;
        QPushButton* mute = nullptr;
        QPushButton* locate = nullptr;
        QSlider* gain = nullptr;
        QLabel* gainLabel = nullptr;
        QDoubleSpinBox* offset = nullptr;
    };
    std::vector<BackingRow> m_backingRowWidgets;
    bool m_transcribing = false;
    QComboBox* m_singerCombo = nullptr;

    MetalToolBar* m_toolBar = nullptr;
    QScrollArea* m_toolScroll = nullptr;
    QWidget* m_toolRight = nullptr;          ///< Search and Export Audio
    SearchField* m_toolSearch = nullptr;
    QHBoxLayout* m_toolRow1 = nullptr;
    QHBoxLayout* m_toolRow2 = nullptr;
    bool m_updatingToolBar = false;
    bool m_toolRightInRow2 = false;
    IconKey* m_playKey = nullptr;
    QButtonGroup* m_modeGroup = nullptr;
    QLabel* m_fileLabel = nullptr;
    QLabel* m_statusLabel = nullptr;
    QTimer* m_statusTimer = nullptr;
    SidePanel* m_sidePanel = nullptr;
    QWidget* m_laneBar = nullptr; ///< The lane tabs of a phone
    QWidget* m_addLaneBtn = nullptr; ///< In the status bar on a desktop
    std::vector<QWidget*> m_laneChips;
    QStringList m_favoriteLanes;
    QStackedWidget* m_pages = nullptr;
    StartPage* m_startPage = nullptr;
    QWidget* m_editorPage = nullptr;
    QLabel* m_bankSummary = nullptr;
    QListWidget* m_bankIssues = nullptr;
    QPushButton* m_pageRollBtn = nullptr;
    BankTableModel* m_bankModel = nullptr;
    QTableView* m_bankTable = nullptr;
    QSplitter* m_bankSplit = nullptr;   ///< Alias sheet | oto editor; vertical in a narrow window
    QWidget* m_bankPageWidget = nullptr;
    QLineEdit* m_bankSearch = nullptr;
    QPushButton* m_bankFilterBtns[3] = {nullptr, nullptr, nullptr};
    int m_bankFilter = 0;       ///< 0 all, 1 with problems, 2 used in the song
    QMap<QString, int> m_bankChecks; ///< Folder of a checked bank -> its errors and warnings
    std::set<int> m_problemEntries; ///< Entries with an error or a warning, from the last check
    QPushButton* m_pageBankBtn = nullptr;
    std::array<QStringList, 4> m_modeLanes; ///< Tags of the lanes open in Notes, Pitch, Transitions and Voice
    std::array<QString, 4> m_phoneLane; ///< The lane open in each mode on a phone; empty: none
    QMap<QString, int> m_laneHeights;
    int m_editMode = 2;

    /// What was heard in the last background render of the layer.
    struct Analysis {
        std::vector<audio::NoteTiming> timings;
        std::vector<float> audio, peaks;
        std::vector<audio::JunctionReport> reports;
        QHash<int, QString> nearest; ///< Closest alias, for the notes without a sample
    };
    std::shared_ptr<const Analysis> m_analysis;
    std::vector<float> m_wavePeaks; ///< The last whole waveform, kept past what a new render has reached
    /// Gives the piano roll the wave; `partial`: of a render still going, the rest from the last one.
    void showWaveform(std::vector<float> peaks, const std::vector<audio::NoteTiming>& timings, bool partial);
    std::shared_ptr<const audio::JunctionFix> m_fix; ///< For the selected junction
    JunctionPanel* m_junctionPanel = nullptr;
    JunctionBalloon* m_balloon = nullptr;
    int m_junctionPage = 0, m_bankPage = 0; ///< In the side panel
    int m_selectedJunction = -1; ///< Id of its second note
    bool m_pickJunction = true;  ///< Select the first one to review when the analysis ends
    QSet<QString> m_ignoredJunctions;
    QTimer* m_analysisTimer = nullptr;
    QTimer* m_auditionTimer = nullptr;
    /// A preview to render off the UI thread: a slow resampler (neural, hifisampler, external) would
    /// hold the note from appearing until it sang.
    struct AuditionJob {
        core::Note note;
        core::Project project; ///< Tempo and global flags; no notes
        audio::VoicebankCache* cache = nullptr;
        double maxMs = 0.0, minMs = 0.0;
        bool held = false;
        int generation = 0;
        std::function<audio::RenderResult()> render = {}; ///< Instead of the note, when set
    };
    void requestAudition(AuditionJob job);
    void waitAudition(); ///< Before the resampler or a voicebank changes, and on closing
    std::mutex m_auditionMutex;
    std::optional<AuditionJob> m_auditionPending; ///< The newest one wins: a drag across keys sings the last
    bool m_auditionRunning = false;
    std::atomic<bool> m_auditionCancel{false};
    std::thread m_auditionThread;
    bool m_holdingAudition = false; ///< A note or key preview sounds until the mouse button is let go
    int m_auditionGeneration = 0;
    QElapsedTimer m_auditionClock;
    MidiKeyboard* m_midi = nullptr;
    QAction* m_stepInputAct = nullptr; ///< Edit > Step Input from MIDI Keyboard
    int m_midiHeldKey = -1;            ///< The key whose preview sounds until it is let go
    std::thread m_workThread;
    std::atomic<bool> m_workCancel{false};
    std::uint64_t m_workId = 0;
    bool m_analysisStale = true;
    bool m_phonemesReady = false; ///< The sounds of the samples were located, so asking again is quick
    bool m_exporting = false;
    bool m_looping = false, m_listening = false;
    std::vector<std::pair<size_t, int>> m_listenStarts; ///< First frame and note of each junction

    bool m_updatingInspector = false;
    bool m_inspectorPreviewing = false; ///< A knob is turned: the roll shows values not committed yet
    /// Value each inspector box got from the active note; a box that differs was edited by the user.
    std::unordered_map<const QObject*, double> m_inspectorShown;
};

} // namespace utau::ui

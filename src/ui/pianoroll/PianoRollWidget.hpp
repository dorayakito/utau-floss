// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "audio/playback/BackingAudio.hpp"
#include "audio/analysis/JunctionAnalysis.hpp"
#include "core/model/TempoMap.hpp"
#include "core/model/PitchCurve.hpp"
#include "core/tools/ColorTheme.hpp"
#include "core/model/Models.hpp"
#include "core/lyrics/Phonemes.hpp"

#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QOpenGLWidget>
#include <QPointer>
#include <QElapsedTimer>
#include <QEvent>
#include <QTimer>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class QLineEdit;
class QScrollBar;
class QTouchEvent;
class QTreeWidget;

class QPainter;
class QVariantAnimation;

namespace utau::ui {

/// A dashed pen of `dash` and `gap` pixels, for lines that must be told apart from solid ones.
QPen dashedPen(const QColor& color, double width, double dash, double gap);

/// Where to begin a line sampled every `step` from `start`, when only what is right of `left` is seen:
/// at one of its own samples, so that the line does not change as the view scrolls.
inline double firstSample(double start, double left, double step) {
    return start >= left ? start : start + std::floor((left - start) / step) * step;
}

class PianoRollWidget : public QOpenGLWidget {
    Q_OBJECT

public:
    ~PianoRollWidget() override;
    /// Every request to repaint comes through here, except the playhead's own (setPlayheadTick): what
    /// is kept of the last frame is then no longer good.
    void update() {
        m_sceneChanged = true;
        QOpenGLWidget::update();
    }
    void update(const QRect& area) {
        m_sceneChanged = true;
        QOpenGLWidget::update(area);
    }
    void update(int x, int y, int w, int h) { update(QRect(x, y, w, h)); }

    enum class EditTool { Select, DrawNote, DrawPitch, Erase, Vibrato, Slice };
    enum class ParamMode { Intensity, Velocity, Modulation, Envelope, PitchBend, Flag, Crossfade, Phonemes, PhonemesVc, Voice, Vibrato };

    struct GhostTrack {
        std::vector<core::Note> notes;
        QColor color = QColor(150, 160, 175);
        double opacity = 1.0;
        int layer = -1; ///< Index of the layer in the project
        QString name;
    };

    /// Crossfade between two consecutive notes, in (fractional) ticks on the timeline.
    /// It spans from the incoming note's audio start to the outgoing note's audio end.
    struct Crossfade {
        int prevNoteId = -1;
        int nextNoteId = -1;
        double startTick = 0.0;
        double endTick = 0.0;
        bool explicitLength = false; ///< Length set by the user (VoiceOverlap)
    };

    /// Volume of a sample, drawn over its note as in UTAU: it begins before the note, and where two
    /// of them cross is the overlap.
    struct EnvelopeLine {
        int noteId = -1;
        std::vector<QPointF> points;         ///< Ticks from the start of the note, and gain
        double fromTick = 0.0, toTick = 0.0; ///< Part of it that is this note's: a "+" has the next one
    };
    void setEnvelopeLines(std::vector<EnvelopeLine> lines) { m_envelopeLines = std::move(lines); update(); }

    /// A sample that joins a note from the one before (a VC transition such as "a s"), drawn as a ghost
    /// under the note so that what the oto.ini brings is seen, even where its volume is not.
    struct Ghost {
        int noteId = -1;
        QString label;
        double fromTick = 0.0, toTick = 0.0; ///< Relative to the note's start
        bool missing = false;
    };
    void setGhosts(std::vector<Ghost> ghosts) { m_ghosts = std::move(ghosts); update(); }
    /// The transition sung into the note as the last render placed it ("" = none).
    QString ghostLabel(int noteId) const {
        QString label;
        for (const Ghost& g : m_ghosts) if (g.noteId == noteId) label = g.label;
        return label;
    }
    /// Opens the alias choices of the note's transition over the roll, as a double click on its box does.
    void editTransitionAlias(int noteId) { beginTransitionAliasEdit(noteId, ghostLabel(noteId)); }

    /// A vowel or consonant as it sounds, for the Phonemes lane.
    struct Phoneme {
        int noteId = -1;
        core::PhonemeKind kind = core::PhonemeKind::Vowel;
        QString label;
        bool lead = false; ///< Tail of the previous vowel: shown, not edited
        double startTick = 0.0, endTick = 0.0;
        bool vc = false;   ///< In a VC transition (a sample before the note's own): the Phonemes (VC) lane
    };
    /// A sound as the phoneme lane shows it: shared sounds once, each up to where the next begins.
    struct PhonemeBlock {
        core::PhonemeKind kind = core::PhonemeKind::Vowel;
        QString label;
        double startTick = 0.0, endTick = 0.0;
    };
    std::vector<PhonemeBlock> phonemeBlocks() const;
    /// End of a sound that can be dragged; the other end (edgeTick) stays.
    struct PhonemeHandle {
        int noteId = -1;
        core::PhonemeKind kind = core::PhonemeKind::Vowel;
        double tick = 0.0, edgeTick = 0.0;
        double naturalMs = 0.0; ///< Length at 100%
        int part = 0;           ///< Which of the note's samples (core::Note::partStretch)
        bool vc = false;        ///< In a VC transition: dragged in the Phonemes (VC) lane
    };
    void setPhonemes(std::vector<Phoneme> phonemes, std::vector<PhonemeHandle> handles);
    /// How the Voice lane names a note's tone (its prefix.map entry); empty: by its own pitch.
    void setToneLabeler(std::function<QString(const core::Note&)> labeler) { m_toneLabel = std::move(labeler); update(); }

    explicit PianoRollWidget(QWidget* parent = nullptr);

    /// Which oto.ini entries sing a note, resolved by the engine.
    struct NoteAlias {
        QString label;   ///< Drawn under the note
        QString detail;  ///< With sample files and timing (tooltip)
        bool missing = false; ///< Not in the voicebank
    };

    /// One of the parameter lanes stacked under the grid.
    struct Lane {
        QString tag;   ///< Identifies it to whoever listens to the signals
        QString label, range;
        ParamMode mode = ParamMode::Intensity;
        std::string flagKey;
        int flagMin = 0, flagMax = 100;
        int flagAbsent = 0; ///< Value the engine uses for a note without the flag
        int height = kDefaultLaneHeight;
        bool favorite = false;
    };
    static constexpr int kDefaultLaneHeight = 86;
    void setLanes(std::vector<Lane> lanes);
    const std::vector<Lane>& lanes() const { return m_lanes; }
    bool hasLane(ParamMode mode) const;

    /// Where a note joins the one before it, with the result of listening to it.
    struct Junction {
        int noteId = -1, prevNoteId = -1;
        audio::JunctionKind kind = audio::JunctionKind::Good;
    };
    void setJunctions(std::vector<Junction> junctions);
    void selectJunction(int noteId, bool selectNotes); ///< -1 = none
    /// Highest point of the marks of a junction: where its balloon points to.
    bool junctionAnchor(int noteId, QPoint& anchor) const;
    /// The same for a junction already at hand, without looking it up among all of them.
    bool junctionAnchor(const Junction& junction, QPoint& anchor) const;
    /// Rendered audio: peak amplitude of each slice of 1 / `perSec` seconds, from the start of the song.
    /// `reach` is how much longer than each note its sound is: the consonant comes before the note.
    struct WaveReach { double beforeSec = 0.0, afterSec = 0.0; };
    void setWaveform(std::vector<float> peaks, double perSec, std::unordered_map<int, WaveReach> reach = {});
    void setShowWaves(bool on) { m_showWaves = on; update(); }
    void setShowPitchPoints(bool on) { m_showPitchPoints = on; update(); }
    void setPitchScreen(bool on) { m_pitchScreen = on; update(); }
    /// Gives every Mode2 point of the selected notes the curve shape.
    void setCurveOnSelected(core::PitchCurveType curve);

    void showNotesFromTop(); ///< Scrolls so that the highest note is near the top, the layers behind included

    void setCrossfades(std::vector<Crossfade> crossfades);
    void setNoteAliases(std::unordered_map<int, NoteAlias> aliases);
    const NoteAlias* noteAlias(int noteId) const;
    /// Adds a pitch control point of the note at the place clicked (the note menu's item).
    void addPitchControlPointAt(int noteId, const QPoint& pos);
    /// Selects these notes (the first one is the active one).
    void selectNotes(const QList<int>& ids);
    /// Scrolls up or down to the notes sung in the part on screen, unless most of them can be seen.
    void showNotesOfView();
    struct AliasChoice { QString alias, file; };
    /// Finds oto.ini aliases for a lyric being typed: (text, note, previous lyric, related ones too).
    using AliasSource = std::function<std::vector<AliasChoice>(const QString&, const core::Note&, const std::string&, bool)>;
    void setAliasSource(AliasSource source) { m_aliasSource = std::move(source); }
    void setShowAliases(bool on) { m_showAliases = on; update(); }
    /// When on, editing the end of a note's envelope mirrors onto the start of the next
    /// adjacent note (and vice versa), and crossfade drags also shape both envelopes.
    void setEnvelopeLink(bool on) { m_envelopeLink = on; }
    /// Solid note bodies (toggled with X) instead of translucent outlines.
    bool solidNotes() const { return m_solidNotes; }
    void setSolidNotes(bool on) { m_solidNotes = on; update(); }
    bool envelopeLink() const { return m_envelopeLink; }

    void setNotes(std::vector<core::Note> notes);
    /// Replaces the notes with an edited copy of the same notes, keeping the selection and view.
    void replaceNotes(std::vector<core::Note> notes);
    const std::vector<core::Note>& notes() const { return m_notes; }

    void setGhostTracks(std::vector<GhostTrack> ghostTracks);
    void setActiveTrackAppearance(const QColor& color, double opacity);
    /// Piano roll colors (UTAU / UTAU Colours theme). Layers with their own color keep it.
    void setColorTheme(const core::ColorTheme& theme);

    void setDefaultNoteLengthTicks(int ticks);
    int defaultNoteLengthTicks() const { return m_defaultLengthTicks; }

    void setEditTool(EditTool tool);
    /// Draws the playhead over the grid and the ruler; leaves the painter as it was.
    void drawPlayhead(QPainter& p, const QRect& gridArea, const QRect& rulerArea);
    /// For fingers: a plain drag on the ruler marks the loop, and a tap moves the playhead (there is no
    /// Shift); what is dragged by its edge is caught from further away.
    void setFingerInput(bool on) { m_fingerInput = on; }
    EditTool editTool() const { return m_tool; }
    /// The note chosen with a finger and the grid it is in, for what is shown beside it. False when there is
    /// none, or while a finger, the playback or the lyric editor is busy with the grid.
    bool noteAtRest(QRect& note, QRect& grid) const;
    /// Scrolls to the active note if it is off the screen.
    void revealSelected() { revealNote(m_selectedNoteId); }
    /// Opens the lyric editor over a note.
    void editLyric(int noteId) { beginInlineLyricEdit(noteId); }
    /// What the pointer looks like over the grid with the current tool.
    QCursor toolCursor() const;

    void setSnapTicks(int ticks);
    int snapTicks() const { return m_snapTicks; }

    /// The project's tempo map: its changes move the ruler, the playhead time and the pitch lines.
    void setTempoMap(const core::TempoMap& tempo);
    void setMode2(bool enabled);
    void setVoicebankName(const QString& name);
    /// The singer's picture behind the notes, at the bottom right (OpenUtau's character.yaml portrait).
    /// A null pixmap or opacity 0 shows none.
    void setPortrait(const QPixmap& picture, double opacity);
    /// How a picture takes another's place.
    enum class PortraitTransition { None, Fade, Slide, Zoom, Wipe };
    /// The stretch the ruler shows as looped; `on` false draws it faded.
    void setLoopRegion(int fromTick, int toTick, bool on) {
        m_loopFrom = fromTick;
        m_loopTo = toTick;
        m_loopOn = on;
        update();
    }
    int loopFrom() const { return m_loopFrom; }
    int loopTo() const { return m_loopTo; }
    bool loopOn() const { return m_loopOn; }
    // For the arrangement, whose ruler and instrumental rows act as these do here.
    int snapped(int tick) const { return snapTick(tick); }
    void seekTo(int tick) {
        m_playheadTick = tick;
        emit playheadMoved(tick);
        update();
    }
    void markLoop(int fromTick, int toTick) { emit loopMarked(fromTick, toTick); }
    double msOfTick(double tick) const { return timeMs(tick); }
    void dragBacking(int index, double offsetMs) {
        setBackingOffsetMs(index, offsetMs);
        emit backingOffsetChanged(index, offsetMs);
    }
    void commitBacking(int index) { emit backingOffsetCommitted(index); }
    void changeBackingGain(int index, double db) { moveBackingFader(index, db); }
    void askBackingMenu(int index, const QPoint& globalPos) { emit backingMenuRequested(index, globalPos); }
    void setPortraitTransition(PortraitTransition transition) { m_portraitTransition = transition; }
    /// Only the picture, as a repaint would draw it in `area`: the tests have no OpenGL to repaint with.
    void paintPortrait(QPainter& p, const QRect& area) {
        m_dirtyRect = area;
        drawPortrait(p, area);
    }

    void setPlayheadTick(int tick);
    /// While playing, the note under the playhead is drawn in the system accent color.
    void setPlaybackActive(bool active);
    /// Page-scrolls so the playhead stays on screen during playback. Only follows while the
    /// playhead was visible (so manual scrolling away is respected); `force` always reveals it.
    void followPlayhead(bool force = false);
    /// Continuous: the view scrolls under a playhead held at a third of the width.
    /// Off: page flips when the playhead nears the right edge.
    void setFollowContinuous(bool continuous) { m_followContinuous = continuous; }
    /// An instrumental drawn in a band under the ruler. Dragging the band moves it in time.
    struct BackingBand {
        std::shared_ptr<const audio::BackingAudio> audio; ///< Null while it loads, or when the file is missing
        std::string path;
        double offsetMs = 0.0;
        double gainDb = 0.0;
        bool muted = false;
        int effects = 0;    ///< Effects switched on
        QString status; ///< Shown instead of the wave when there is no audio ("loading...", "not found")
    };
    /// Only the bands, for the tests: they have no OpenGL to repaint with.
    QImage backingPicture();
    const std::vector<BackingBand>& backings() const { return m_backings; }
    /// One band per instrumental, in the project's order (empty: none).
    void setBackings(std::vector<BackingBand> bands);
    void setBackingOffsetMs(int index, double offsetMs);
    void setBackingGainDb(int index, double db);
    bool hasBacking() const { return !m_backings.empty(); }
    /// On: the view also scrolls up and down to keep the sounding note in view. Off: only the time moves.
    void setFollowVertical(bool vertical) { m_followVertical = vertical; }
    /// How fast the view glides after the playhead: the time constant in milliseconds, 0 = at once.
    void setFollowSmoothing(int tauMs);
    /// The time constant of a camera glide level of SettingsDialog::followSmoothing (0 to 3).
    static int followTauForLevel(int level) { static const int tau[4] = {0, 120, 320, 700}; return tau[level < 0 ? 0 : level > 3 ? 3 : level]; }
    int playheadTick() const { return m_playheadTick; }

    // For the minimap: what is on screen, how to move it, and what to draw.
    struct ViewRange {
        double startTick = 0.0, endTick = 0.0;
        double topPitch = 0.0, bottomPitch = 0.0;
    };
    ViewRange viewRange() const;
    int contentEndTick() const; ///< End of the scrollable timeline, every visible layer included
    void scrollViewTo(double startTick);
    void scrollViewToPitch(double topPitch);
    /// Zooms so that the view spans these ticks. At a zoom limit the start stays, or the end if `keepEnd`.
    void zoomViewTo(double startTick, double endTick, bool keepEnd);
    struct OverviewStyle {
        QColor background, line, note, frame, accent, playhead;
        bool dark = false;
    };
    OverviewStyle overviewStyle() const;
    const std::vector<GhostTrack>& ghostTracks() const { return m_ghostTracks; }
    /// Changes whenever the notes or colors shown in the minimap do.
    std::uint64_t overviewRevision() const;

    void setHorizontalZoom(double pixelsPerBeat);
    double horizontalZoom() const { return m_pixelsPerBeat; }

    int selectedNoteId() const { return m_selectedNoteId; }
    const std::set<int>& selectedNoteIds() const { return m_selectedIds; }
    core::Note* findNoteById(int id);
    void updateNote(const core::Note& updated);
    void deleteSelectedNote();
    void selectAll();
    /// Selects the note before (-1) or after (+1) the selected one.
    void selectNeighborNote(int dir) { selectAdjacentNote(dir, false); }
    void copySelected();
    void cutSelected();
    void pasteClipboard();
    /// Copies the selected notes to the first free space after them, keeping the distances among them.
    void duplicateSelected();

signals:
    void backingOffsetChanged(int index, double offsetMs); ///< While band `index` is dragged
    void backingOffsetCommitted(int index);              ///< The drag ended (or the offset was reset)
    void backingGainChanged(int index, double db);       ///< The volume at the left of band `index`, as it moves
    void backingMenuRequested(int index, const QPoint& globalPos); ///< Right click on a band
    void junctionClicked(int noteId);
    /// Right click on notes: the ids the menu acts on (the selection), where the menu goes, and the click.
    void noteMenuRequested(const QList<int>& noteIds, const QPoint& globalPos, const QPoint& pos);
    void laneClosed(const QString& tag);
    void laneFavoriteClicked(const QString& tag);
    void laneResized();
    void noteSelected(int noteId);
    void notesChanged();
    /// Double click on a note of another layer: the layer, and where the note is.
    void otherLayerPicked(int layer, int tick, int noteNum);
    void noteAuditionRequested(const core::Note& note);
    void keyAuditionRequested(int midiNote);
    void auditionReleased(); ///< The mouse button that started a note or key preview was let go
    void playheadMoved(int tick);
    void loopMarked(int fromTick, int toTick); ///< Shift-drag on the ruler
    void crossfadeMenuRequested(int nextNoteId, const QPoint& globalPos); ///< Right click in the Crossfade lane
    void voiceMenuRequested(int noteId, const QPoint& globalPos); ///< Click on a note in the Voice lane
    void phonemesDragged(); ///< A sound is being stretched: its new place can be shown
    void viewPainted(); ///< After every repaint: scroll, zoom, notes or playhead may have changed

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    bool event(QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override; ///< Keys of the inline lyric editor

private:
    enum class DragMode { None, Move, ResizeLeft, ResizeRight, RubberBand, PitchPoint, DrawPitch, DrawNewNote, ParamEdit,
                          Crossfade, EnvelopePoint, Phoneme, LaneResize, Backing, BackingGain, Brush, Pan,
                          LoopMark, Pending }; ///< Pending: a pencil was pressed; a drag draws, a click only moves the playhead

    static constexpr int kKeyWidth = 68;
    static constexpr int kRulerHeight = 30; // tall enough to hit without landing on the layers above
    int m_loopFrom = 0, m_loopTo = 0; ///< The stretch that repeats, in ticks; none when to <= from
    bool m_loopOn = false;
    int m_loopAnchor = 0;             ///< Where the Shift-drag that marks it began
    int m_pressTick = 0;              ///< Snapped tick under the last press: the view may scroll before the release
    bool m_loopDragged = false;       ///< The drag went far enough to mark something
    bool m_loopTapMoves = false;      ///< Without a drag, the press moves the playhead (touch)
    bool m_fingerInput = false;       ///< See setFingerInput
    /// Height of each instrumental's band under the ruler: lower when there are several.
    int backingBandHeight() const {
        const int n = static_cast<int>(m_backings.size());
        return n <= 1 ? 44 : std::max(18, std::min(30, 120 / n));
    }
    /// Top of the keyboard and the grid: the ruler, and the instrumentals' bands.
    int headerHeight() const { return kRulerHeight + backingBandHeight() * static_cast<int>(m_backings.size()); }
    /// PitchBend lane scale: cents from the middle to the edge of the drawn half lane.
    static constexpr double kPitchBendCentsPerHalfLane = 300.0;
    static constexpr int kMinLaneHeight = 56, kMaxLaneHeight = 300;
    // The whole MIDI range, as the file readers keep it: a note out of the grid could be neither seen nor edited.
    static constexpr int kMinNote = 0;   // C-1
    static constexpr int kMaxNote = 127; // G9
    // Level-of-detail thresholds by note width on screen (px):
    // < kLodMediumPx: Far (color, pitch, marks only)
    // kLodMediumPx .. < kLodNearPx: Medium (lyric; alias in hover balloon)
    // >= kLodNearPx: Near (lyric, alias, good-junction dot directly on the note). Waves are drawn at any width.
    static constexpr double kLodMediumPx = 14.0;
    static constexpr double kLodNearPx = 44.0;
    static constexpr double kClusterGapPx = 22.0;

    // The scroll bars are hidden: the wheel and the minimap move the view.
    int viewportWidth() const { return width(); }
    int viewportHeight() const { return height(); }
    int gridBottom() const;
    QRect laneRect(int index) const; ///< Without its header
    int laneAt(int y) const;         ///< -1 over the grid
    void useLane(int index);         ///< Makes it the one that the lane code draws and edits
    /// Y of a value in the current lane, and back.
    double laneValueToY(double value, double low, double high) const;
    double laneYToValue(double y, double low, double high) const;
    bool pressLaneHeader(const QPoint& pos, int lane);
    int laneGripAt(const QPoint& pos) const;
    int tickToX(int tick) const;
    int xToTick(int x) const;
    int noteToY(int noteNum) const;
    int yToNote(int y) const;
    double yToPitch(int y) const;
    int pitchToY(double pitch) const;
    double pitchToYF(double pitch) const; ///< Unrounded, for smooth curves
    int snapTick(int tick) const;
    double noteWidthPx(const core::Note& note) const;
    QRect noteRect(const core::Note& note) const;
    /// Part of a note under the pointer: its body, or one of the edges that resize it.
    enum class NoteEdge { None, Left, Right };
    int hitTestNote(const QPoint& pos, NoteEdge* edge = nullptr) const;
    /// Notes of the track do not overlap (PianoRollNoteEdit.cpp). Where a note placed at `tick` may
    /// end: where the next note starts (INT_MAX if none), or -1 when a note already covers `tick`.
    int freeEndAt(int tick) const;
    /// Shortens or moves the note under `tick` so that a new note of `wantedLength` can start there;
    /// then the end of the free room (freeEndAt), or -1.
    int makeRoomAt(int tick, int wantedLength);
    /// Resizes the dragged note by `deltaTicks` from its start (`leftEdge`) or its end. A note that
    /// touches the moving edge follows it, keeping its other edge; any other note stops it.
    /// Moves the same edge of every selected note (and the dragged one) by the drag. `detached` (Shift
    /// held): only the dragged note changes, so it comes off the notes it touches.
    void resizeSelection(int deltaTicks, bool leftEdge, bool detached);
    /// `delta` semitones, reduced so that every note of `notes` that is selected (or is `alsoId`) stays in the grid:
    /// the group moves as one and keeps its intervals.
    int groupPitchDelta(const std::vector<core::Note>& notes, int delta, int alsoId) const;
    bool hitTestPitchPoint(const QPoint& pos, int& outNoteId, int& outPointIdx, int reach = 7) const;
    int nextNoteId() const;
    void syncAutoMode2Connections();
    void updateScrollBars();
    void zoomHorizontallyAt(double factor, double anchorX);
    /// Alt+wheel: changes the row height (notes and keyboard), keeping the pitch under anchorY fixed.
    void zoomVerticallyAt(double steps, double anchorY);
    void beginInlineLyricEdit(int noteId);
    /// Opens the alias choices for the transition sung into the note (its ghost box).
    void beginTransitionAliasEdit(int noteId, const QString& current);
    /// The ghost box, or the alias written under a note, at `pos` (Near zoom): the note's id or -1.
    int hitTestGhost(const QPoint& pos, QString* label = nullptr) const;
    int hitTestAliasLabel(const QPoint& pos) const;
    void commitInlineLyricEdit();
    void placeInlineLyricEdit();
    /// Fills the alias list under the lyric editor; `related` lists what goes with the lyric (V key).
    void showAliasChoices(bool related);
    void moveAliasChoice(int step);
    /// Selects the next (+1) or previous (-1) note in time; `extend` grows the selection instead.
    void selectAdjacentNote(int dir, bool extend);
    /// Shift+click: every note that starts between the last one clicked and `noteId`, both included.
    void selectRangeTo(int noteId);
    /// Tab: edits the lyric of the next / previous note that is not a rest.
    void editAdjacentLyric(int dir);
    void revealNote(int noteId);
    /// The note of a layer behind the active one at `pos`, or null.
    const core::Note* hitTestGhostTrack(const QPoint& pos, const GhostTrack** track = nullptr) const;
    std::vector<const core::Note*> notesByTime() const;

    // mousePressEvent is dispatched to these, one per interaction area / tool.
    void pressRuler(const QPoint& pos);
    void pressParamLane(QMouseEvent* event);
    void pressNoteOrPitchPoint(QMouseEvent* event);
    void beginDrawPitch(QMouseEvent* event);
    void beginDrawNote(const QPoint& pos);
    /// Brushes (PianoRollBrushes.cpp): the eraser and the vibrato brush paint the notes a stroke crosses.
    void beginBrush(const QPoint& pos);
    void brushAt(const QPoint& pos);
    void finishBrush(const QPoint& pos);
    /// Cuts the note under `pos` in two where it was clicked; the second part sings "+". False when no note is there.
    bool sliceNoteAt(const QPoint& pos);
    /// Moves the playhead to where the button was pressed (m_pressTick).
    void movePlayheadToPress();
    void showGridContextMenu(const QPoint& pos);
    void showPitchPointMenu(core::Note& note, int ptIdx, const QPoint& pos);

    // mouseMoveEvent is dispatched to these, one per drag mode.
    void endStaleDrag();
    void updateHoverCursor(const QPoint& pos);
    void dragRubberBand(const QPoint& pos);
    void dragParamLane(const QPoint& pos);
    void strokeLane(const QPoint& pos); ///< From the last sample of the stroke to `pos`
    void dragFreePitch(const QPoint& pos);
    void dragNote(const QPoint& pos, Qt::KeyboardModifiers modifiers);

    void drawRuler(QPainter& p, const QRect& area);
    void drawBackings(QPainter& p, int width);
    void drawBacking(QPainter& p, const QRect& band, const BackingBand& backing, float scale, const QRect& fader);
    /// The instrumental band under `pos`, or -1. The key column counts too (for its menu).
    int backingBandAt(const QPoint& pos) const {
        if (m_backings.empty() || pos.y() < kRulerHeight || pos.y() >= headerHeight()) return -1;
        return std::min(static_cast<int>(m_backings.size()) - 1, (pos.y() - kRulerHeight) / backingBandHeight());
    }
    /// The volume at the left of a band: its slider, and what a position on it asks for.
    QRect backingFader(int index) const;
    void moveBackingFader(int index, double db);
    bool inBackingBand(const QPoint& pos) const { return pos.x() >= kKeyWidth && backingBandAt(pos) >= 0; }
    double backingSecOfX(double x) const { return m_tempo.secondsAt(xToTickF(x)); }
    void drawKeyboard(QPainter& p, const QRect& area);
    void drawGrid(QPainter& p, const QRect& area);
    void drawNotes(QPainter& p, const QRect& area);
    void drawEnvelopeLane(QPainter& p, const QRect& area);
    void drawPitchBendLane(QPainter& p, const QRect& area);
    void drawFlagLane(QPainter& p, const QRect& area);
    void drawAutomationLane(QPainter& p, const QRect& area);
    void drawStrokeValue(QPainter& p); ///< The value under the pointer, while a lane is drawn
    void drawCurveLane(QPainter& p, const QRect& area); ///< Intensity, modulation and vibrato depth
    void drawEnvelopeLines(QPainter& p, const QRect& area);
    void drawGhosts(QPainter& p, const QRect& area);
    void drawNoteLabels(QPainter& p, const QRect& area);
    void drawPitchCurves(QPainter& p, const QRect& area);
    void drawPointBalloon(QPainter& p, const QRect& area); ///< Time and pitch of the point being dragged
    void drawNoteDragBalloon(QPainter& p, const QRect& area); ///< Length (and place, when moved) of the note being dragged
    void drawPitchLegend(QPainter& p, const QRect& area);  ///< Key of the pitch curves, in the pitch mode
    void drawVibratoBox(QPainter& p, const QRect& area);   ///< Vibrato of the selected note, with its handles
    /// Note that receives a lane value at `tick`: the note spanning it, else the next note
    /// (its pre-start bend), else the previous one (its tail). Rests are never owners.
    core::Note* pitchBendOwnerAt(int tick);
    /// Writes a stroke segment between two ticks into the Mode1 bend of the notes it covers.
    void strokePitch(double tick0, double v0, double tick1, double v1, core::PitchStroke::Value kind);
    void drawLanes(QPainter& p);
    void drawLaneHeader(QPainter& p, int index);
    void drawWaves(QPainter& p, const QRect& area);
    void drawHoverBalloon(QPainter& p, const QRect& area);
    void drawJunctionBand(QPainter& p, const QRect& area);
    void drawJunctionMarks(QPainter& p, const QRect& area);
    struct JunctionCluster {
        std::vector<int> noteIds;
        audio::JunctionKind worstKind = audio::JunctionKind::Timbre;
        double minX = 0.0, maxX = 0.0, centerX = 0.0, y = 0.0;
        int minTick = 0, maxTick = 0;
    };
    std::vector<JunctionCluster> junctionClusters(const QRect& area) const;
    int hitTestJunctionCluster(const QPoint& pos, JunctionCluster* outCluster = nullptr) const;
    int hitTestJunction(const QPoint& pos) const; ///< Note id, or -1
    void zoomIntoCluster(const JunctionCluster& cluster);
    void zoomToJunctionNear(int noteId);
    const core::Note* noteById(int id) const;
    /// What a crossfade shows in its lane, in pixels: long enough to be read, around the note start.
    struct CrossfadeSpan { double left = 0.0, right = 0.0, pxPerMs = 1.0; };
    CrossfadeSpan crossfadeSpan(const Crossfade& xf) const;
    void drawCrossfadeLane(QPainter& p, const QRect& area);
    QColor noteBaseColor(const core::Note& note, bool selected) const;
    QColor noteFill(const QColor& base, bool sounding) const;
    QColor noteTextColor(const core::Note& note, bool selected) const;
    bool isSounding(const core::Note& note) const; ///< Under the playhead during playback

    // Crossfade / envelope editing helpers
    double tickToXF(double tick) const;
    double xToTickF(double x) const;
    /// Real time (ms from the project start) of a tick, on the tempo map.
    double timeMs(double tick) const { return m_tempo.secondsAt(tick) * 1000.0; }
    /// Real duration (ms) between two ticks.
    double spanMs(double fromTick, double toTick) const {
        return (m_tempo.secondsAt(toTick) - m_tempo.secondsAt(fromTick)) * 1000.0;
    }
    /// The tick `ms` after `tick`, on the tempo map (fractional).
    double tickAfterMs(double tick, double ms) const { return m_tempo.ticksAt(m_tempo.secondsAt(tick) + ms / 1000.0); }
    double noteDurMs(const core::Note& note) const;
    QRect paramLaneRect() const;
    QPointF envelopeHandlePos(const core::Note& note, int pointIdx) const;
    bool hitTestEnvelopePoint(const QPoint& pos, int& outNoteId, int& outPointIdx) const;
    int hitTestCrossfadeHandle(const QPoint& pos) const;
    core::Note* adjacentNote(const core::Note& note, bool next);
    /// Notes joined by "+": they sound as one, so only the first has an attack and the last a release.
    struct Ties {
        std::unordered_set<int> toPrevious, toNext; ///< Note ids
        bool hidesPoint(int noteId, int pointIdx) const {
            return pointIdx <= 3 ? toPrevious.count(noteId) > 0 : toNext.count(noteId) > 0;
        }
        /// The note's envelope without the parts that do not sound.
        core::Envelope audible(const core::Note& note) const;
    };
    Ties findTies() const;
    void setEnvelopePointFromPos(core::Note& note, int pointIdx, const QPoint& pos);
    void linkEnvelopeNeighbors(const core::Note& edited, int pointIdx);
    int hitTestPhonemeHandle(const QPoint& pos) const;
    void dragPhoneme(const QPoint& pos);
    void showPhonemeMenu(int handleIdx, const QPoint& pos);
    void drawPhonemeLane(QPainter& p, const QRect& area);
    void drawVoiceLane(QPainter& p, const QRect& area); ///< Voice color and tone of each note
    std::function<QString(const core::Note&)> m_toneLabel;
    /// The notes a lane edit on `noteId` applies to: the selection when it is part of one.
    std::vector<core::Note*> phonemeTargets(int noteId);
    void setCrossfadeLength(int crossfadeIdx, double lengthMs);

    std::vector<core::Note> m_notes;
    std::vector<GhostTrack> m_ghostTracks;
    std::vector<Crossfade> m_crossfades;
    std::vector<EnvelopeLine> m_envelopeLines;
    mutable std::unordered_map<int, size_t> m_noteIndex; ///< Note id -> position in m_notes (see noteById)
    std::vector<Ghost> m_ghosts;
    std::vector<Phoneme> m_phonemes;
    std::vector<PhonemeHandle> m_phonemeHandles;
    PhonemeHandle m_dragPhoneme; ///< As it was when the drag began
    bool m_envelopeLink = true;
    bool m_solidNotes = false;
    int m_dragCrossfadeIdx = -1;
    double m_dragCrossfadeScale = 1.0; ///< Pixels per ms, held during the drag

    std::vector<Lane> m_lanes;
    int m_laneIdx = -1;       ///< Lane in use: under the mouse, or being drawn
    int m_hoverLane = -1;
    int m_hoverNoteId = -1;   ///< Note under the pointer (for the narrow-note hover balloon)
    int m_hoverPitchNoteId = -1; ///< Mode2 point under the pointer: its note and index (balloon)
    int m_hoverPitchIdx = -1;
    int m_dragLaneBottom = 0;
    bool m_lanesByHand = false; ///< A lane's edge was dragged: the lanes may take more than half
    std::vector<Junction> m_junctions;
    int m_selectedJunction = -1; ///< Note id
    std::vector<float> m_wave;
    std::unordered_map<int, WaveReach> m_waveReach;
    double m_wavePerSec = 1.0;
    float m_wavePeak = 0.0f;
    bool m_showWaves = true;
    bool m_showPitchPoints = true;
    bool m_pitchScreen = false; ///< The key of the pitch curves, shown in the Pitch screen
    QColor m_activeTrackColor = QColor(0, 165, 225);
    /// Resolved theme colors used by the painter.
    struct Palette {
        QColor whiteKey, blackKey, rowWhite, rowBlack, rowDivider, barLine, beatLine, rulerBack, text;
        QColor note, noteTop, noteSel, noteText, noteTextTop, noteTextSel, rest, restTop, restSel;
        QColor pitch, pitchSel, tempoInitial, tempoChange;
        QColor canvas, panel, laneBack, laneLine, laneText;
        QColor laneValue, crossfade, vowel, consonant, wave, waveSel;
        bool dark = false;
    };
    Palette m_palette;
    double m_activeTrackOpacity = 1.0;
    std::vector<core::Note> m_clipboard;
    std::set<int> m_selectedIds;
    std::set<int> m_brushed; ///< Notes the current brush stroke has already painted
    int m_selectAnchorId = -1; ///< Fixed end of a Shift+arrow or Shift+click selection
    int m_shiftEdgeId = -1; ///< Note whose edge was pressed with Shift: a resize, or a click if it is not dragged
    std::set<int> m_shiftEdgeSelection; ///< What was selected before that press
    int m_shiftEdgeSelected = -1;
    std::unordered_map<int, NoteAlias> m_noteAliases;
    bool m_showAliases = true;
    int m_selectedNoteId = -1;

    EditTool m_tool = EditTool::Select;
    ParamMode m_paramMode = ParamMode::Intensity;
    std::string m_flagKey = "g";
    int m_flagAbsent = 0;
    int m_flagMin = -100;
    int m_flagMax = 100;
    int m_snapTicks = core::kTicksPerBeat / 4;
    int m_defaultLengthTicks = core::kTicksPerBeat;
    core::TempoMap m_tempo;
    bool m_mode2 = true;
    int m_playheadTick = 0;
    bool m_playbackActive = false;
    // While playing, a copy of the last frame without the playhead: when only the playhead moved, it
    // is put back instead of drawing everything again.
    std::unique_ptr<QOpenGLFramebufferObject> m_scene;
    QPointer<QOpenGLContext> m_sceneContext; ///< The one m_scene belongs to
    bool m_sceneChanged = true;
    std::vector<int> m_sounding; ///< Notes drawn as sounding in the last frame
    std::vector<int> soundingNotes() const;
    bool sceneUsable() const;
    void keepScene(QPainter& p);
    void restoreScene(QPainter& p);
    // The view scrolled sideways while playing: the copy is moved, and only what came into view and
    // the portrait, which stays in place, are drawn.
    int m_sceneScrollX = 0;      ///< m_scrollX of the copy
    bool m_centeredText = false; ///< A lane shows a message in its middle: it does not move with the notes
    bool sceneMovable() const;
    void moveScene(QPainter& p);
    QRect portraitRect(const QRect& area) const; ///< Where the portrait is when no transition is under way
    void drawFixed(QPainter& p);
    void drawBackingName(QPainter& p, const QRect& band, const BackingBand& backing);
    /// The part of `area` to draw for m_dirtyRect, with room at the sides for what sticks out of a note.
    QRect columnsOf(const QRect& area) const;
    void drawScene(QPainter& p, const QRect& gridArea, const QRect& rulerArea);
    QRect m_dirtyRect; ///< The area of the paint in progress, so labels off it are skipped
    QString m_voicebankName = "Default";
    QPixmap m_portrait;
    QPixmap m_portraitScaled; ///< m_portrait at the size it was last drawn
    double m_portraitOpacity = 0.0;
    void drawPortrait(QPainter& p, const QRect& area);
    PortraitTransition m_portraitTransition = PortraitTransition::None;
    QVariantAnimation* m_portraitAnimation = nullptr;
    QPixmap m_portraitOld;       ///< What was on screen, fading out: already at its drawn size
    double m_portraitOldOpacity = 0.0;
    double m_portraitProgress = 1.0; ///< 0..1 of the transition
    QRect portraitTarget(const QRect& area, const QSize& logical) const;
    QPixmap portraitOnScreen() const; ///< Both pictures as they are now, to leave from

    double m_pixelsPerBeat = 86.0;
    int m_rowHeight = 24;
    bool m_followContinuous = true;
    std::vector<BackingBand> m_backings;
    std::vector<float> m_backingScales; ///< Per band: makes the loudest peak fill it
    int m_backingDragIndex = -1;
    int m_backingDragX = 0;
    double m_backingWheel = 0.0; ///< Part of a dB the wheel has turned
    bool m_followVertical = true;
    static constexpr int kMinRowHeight = 8;
    static constexpr int kMaxRowHeight = 48;
    double m_rowZoomAccum = 0.0; ///< Sub-step Alt+wheel deltas (trackpads send many small ones)
    int m_scrollX = 0;
    int m_lastFollowX = -1; ///< Playhead x at the previous follow step
    int followGoalY(int currentY) const; ///< Vertical scroll that keeps the sounding note in view
    /// Scrolls there at the follow speed; `riding`: the goal moved with the playhead, not a jump.
    void moveCameraTo(int x, int y, bool riding = false);
    void stepCamera();
    void finishCameraGlide();
    void stopCamera(); ///< The view was put somewhere on purpose: forget where playback was taking it
    int m_followTauMs = 120;
    int m_camGoalX = 0, m_camGoalY = 0;
    double m_camX = 0, m_camY = 0;       ///< Where the camera is, with fractions of a pixel
    double m_camOffX = 0, m_camOffY = 0; ///< Camera minus goal; fades to 0
    QTimer* m_camTimer = nullptr;
    QElapsedTimer m_camClock;
    int m_scrollY = (kMaxNote - 76) * 24; ///< The E5 row at the top

    QScrollBar* m_hScroll = nullptr;
    QScrollBar* m_vScroll = nullptr;
    QLineEdit* m_inlineEdit = nullptr;
    int m_inlineEditNoteId = -1;
    bool m_inlineEditTransition = false; ///< The field edits the note's transition alias, not its lyric
    QPoint m_panLast;                    ///< Middle-button drag: where the pointer was
    /// Touches (PianoRollTouch.cpp). Waiting: one finger is down, a second may follow. Pressed: it is
    /// editing. Two: the view moves. Done: the gesture is over, though a finger is still down.
    enum class Finger { None, Waiting, Pressed, Two, Done };
    bool touch(QTouchEvent* event);
    void pressFinger();
    void dropFinger();
    void fingerTimeout();
    void pinch(const QPointF& centre, const QPointF& span);
    void sendMouse(QEvent::Type type, const QPointF& pos, Qt::MouseButton button);
    Finger m_finger = Finger::None;
    bool m_fingerMoved = false;
    bool m_fingerPicked = false;         ///< The selection is what a finger chose, not what opening a song did
    bool m_pinchX = false, m_pinchY = false; ///< The fingers opened or closed enough to zoom on that axis
    QPointF m_fingerStart, m_fingerPos;
    QPointF m_touchLast;                 ///< Where the two fingers' middle point was
    QPointF m_pinchStart, m_pinchSpan;   ///< Distance between them at first, and at the last step
    QTimer* m_fingerTimer = nullptr;
    QElapsedTimer m_lastTap;             ///< For the double tap
    QPointF m_lastTapPos;
    QTreeWidget* m_aliasList = nullptr; ///< Suggestions of the lyric editor
    AliasSource m_aliasSource;
    double m_aliasWheelPx = 0.0; ///< Part of a pixel left over from the wheel

    DragMode m_dragMode = DragMode::None;
    int m_dragNoteId = -1;
    int m_dragPointIdx = -1; // -1 = PBS start point, >= 0 = pitchPoints[idx]
    QPoint m_dragStartPos;
    QPoint m_dragCurPos;
    std::vector<core::Note> m_dragOrigNotes;
    int m_dragOrigStartTick = 0;
    int m_dragOrigLengthTicks = 0;
    int m_drawLimitTick = 0; ///< A note being drawn ends before here: the next note starts there
    int m_drawAnchorTick = 0;    ///< Where the note being drawn was clicked (the grid line at or before it)
    int m_drawLeftLimitTick = 0; ///< Drawn leftwards, it starts no sooner than here: the end of the note before
    int m_dragOrigNoteNum = 60;
    int m_lastAuditionedPitch = -1;
    int m_lastParamTick = -1;      ///< Last tick of the current lane stroke
    bool m_eraseStroke = false;  ///< The lane stroke undoes what was drawn (right button)
    bool m_lineStroke = false;   ///< The lane stroke is a straight line (Shift)
    QPoint m_strokePos;          ///< Where the pointer draws: the value is written beside it
    QPoint m_strokeAnchor;       ///< Where the straight line starts
    std::vector<core::Note> m_strokeNotes; ///< The notes before the straight line
    double m_lastParamVal = 0.0;   ///< Value at that tick (0..200, or cents in the PitchBend lane)
    core::PitchStroke m_pitchStroke; ///< Pitch stroke in progress (free draw or PitchBend lane)
    double m_lastPitchTick = -1.0; ///< Last tick written by the free pitch draw (-1 = none)
    double m_lastPitchMidi = 0.0;  ///< Last absolute pitch (MIDI, fractional) written by the free pitch draw
    bool m_dragModified = false;
};

} // namespace utau::ui

// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/widgets/ToolBarControls.hpp"
#include "ui/pianoroll/PianoRollWidget.hpp"
#include "ui/app/Translator.hpp"

#include <QVariantAnimation>
#include <QTimer>

#include <QLineEdit>
#include <QTreeWidget>
#include <QResizeEvent>
#include <QScrollBar>

#include <algorithm>
#include <cmath>
#include <vector>


namespace utau::ui {

PianoRollWidget::PianoRollWidget(QWidget* parent)
    : QOpenGLWidget(parent) {
    setAccessibleName(T("Piano roll"));
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setAttribute(Qt::WA_AcceptTouchEvents);
    setMinimumSize(400, 240); // it scrolls; a larger minimum would make the window grow
    setColorTheme(core::builtinColorThemes().front());

    m_hScroll = new QScrollBar(Qt::Horizontal, this);
    m_vScroll = new QScrollBar(Qt::Vertical, this);

    m_hScroll->hide();
    m_vScroll->hide();

    connect(m_hScroll, &QScrollBar::valueChanged, this, [this](int val) {
        m_scrollX = val;
        placeInlineLyricEdit();
        if (m_playbackActive) QOpenGLWidget::update(); // see moveScene
        else update();
    });
    connect(m_vScroll, &QScrollBar::valueChanged, this, [this](int val) {
        m_scrollY = val;
        placeInlineLyricEdit();
        update();
    });

    m_inlineEdit = new QLineEdit(this);
    m_inlineEdit->hide();
    m_inlineEdit->installEventFilter(this);
    connect(m_inlineEdit, &QLineEdit::textEdited, this, [this]() { showAliasChoices(false); });

    m_aliasList = new QTreeWidget(this);
    m_aliasList->hide();
    m_aliasList->setColumnCount(2);
    m_aliasList->setHeaderHidden(true);
    m_aliasList->setRootIsDecorated(false);
    m_aliasList->setUniformRowHeights(true);
    // A click keeps the focus in the line edit; losing it would write the typed text first.
    m_aliasList->setFocusProxy(m_inlineEdit);
    m_aliasList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_aliasList->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_aliasList->installEventFilter(this);
    m_aliasList->viewport()->installEventFilter(this);
    connect(m_aliasList, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item) {
        m_inlineEdit->setText(item->text(0));
        commitInlineLyricEdit();
    });
    connect(m_inlineEdit, &QLineEdit::editingFinished, this, &PianoRollWidget::commitInlineLyricEdit);
}

void PianoRollWidget::setNotes(std::vector<core::Note> notes) {
    m_fingerPicked = false;
    m_notes = std::move(notes);
    syncAutoMode2Connections();
    m_selectedIds.clear();
    m_selectedNoteId = m_notes.empty() ? -1 : m_notes.front().id;
    if (m_selectedNoteId >= 0) {
        m_selectedIds.insert(m_selectedNoteId);
    }
    updateScrollBars();
    emit noteSelected(m_selectedNoteId);
    update();
}

void PianoRollWidget::replaceNotes(std::vector<core::Note> notes) {
    m_notes = std::move(notes);
    syncAutoMode2Connections();
    update();
}

void PianoRollWidget::setEditTool(EditTool tool) {
    m_tool = tool;
    setCursor(toolCursor());
}

QCursor PianoRollWidget::toolCursor() const {
    IconKey::Icon icon = IconKey::Icon::Arrow;
    switch (m_tool) {
    case EditTool::Select: return Qt::ArrowCursor;
    case EditTool::DrawNote: icon = IconKey::Icon::Pencil; break;
    case EditTool::DrawPitch: icon = IconKey::Icon::PitchCurve; break;
    case EditTool::Erase: icon = IconKey::Icon::Eraser; break;
    case EditTool::Vibrato: icon = IconKey::Icon::Vibrato; break;
    case EditTool::Slice: icon = IconKey::Icon::Knife; break;
    }
    return iconCursor(icon);
}


void PianoRollWidget::setSnapTicks(int ticks) {
    m_snapTicks = std::max(1, ticks);
    update();
}

void PianoRollWidget::setGhostTracks(std::vector<GhostTrack> ghostTracks) {
    m_ghostTracks = std::move(ghostTracks);
    updateScrollBars(); // another layer may end later than this one
    update();
}

void PianoRollWidget::setColorTheme(const core::ColorTheme& theme) {
    auto c = [&](const char* key) {
        const uint32_t rgb = theme.color(key);
        return QColor((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
    };
    Palette& pl = m_palette;
    pl.whiteKey = c("COLOR_PIANO1");      pl.blackKey = c("COLOR_PIANO2");
    pl.rowWhite = c("COLOR_ROLL1");       pl.rowBlack = c("COLOR_ROLL2");
    pl.rowDivider = c("COLOR_SHADOW");    pl.barLine = c("COLOR_SEPA1");
    pl.beatLine = c("COLOR_SEPA2");       pl.rulerBack = c("COLOR_BACK");
    pl.text = c("COLOR_FORE");
    pl.note = c("COLOR_NOTE_NOR");        pl.noteTop = c("COLOR_NOTE_TOP");
    pl.noteSel = c("COLOR_NOTE_SEL");     pl.noteText = c("COLOR_NOTE_TNOR");
    pl.noteTextTop = c("COLOR_NOTE_TTOP"); pl.noteTextSel = c("COLOR_NOTE_TSEL");
    pl.rest = c("COLOR_NOTE_RNOR");       pl.restTop = c("COLOR_NOTE_RTOP");
    pl.restSel = c("COLOR_NOTE_RSEL");
    pl.pitch = c("COLOR_PTCH_NOR");       pl.pitchSel = c("COLOR_PTCH_SEL");
    pl.tempoInitial = c("COLOR_TEMPO_ALL"); pl.tempoChange = c("COLOR_TEMPO_NOR");
    pl.canvas = c("UTAURT_CANVAS");       pl.panel = c("UTAURT_PANEL");
    pl.laneBack = c("UTAURT_LANE_BACK");  pl.laneLine = c("UTAURT_LANE_LINE");
    pl.laneText = c("UTAURT_LANE_TEXT");  pl.laneValue = c("UTAURT_LANE_VALUE");
    pl.crossfade = c("UTAURT_CROSSFADE");
    pl.vowel = c("UTAURT_VOWEL");         pl.consonant = c("UTAURT_CONSONANT");
    pl.wave = c("UTAURT_WAVE");           pl.waveSel = c("UTAURT_WAVE_SEL");
    pl.dark = pl.rowWhite.lightnessF() < 0.45;
    update();
}

void PianoRollWidget::setActiveTrackAppearance(const QColor& color, double opacity) {
    if (color.isValid()) {
        m_activeTrackColor = color;
    }
    m_activeTrackOpacity = std::clamp(opacity, 0.1, 1.0);
    update();
}

void PianoRollWidget::setDefaultNoteLengthTicks(int ticks) {
    m_defaultLengthTicks = std::max(15, ticks);
}

void PianoRollWidget::setTempoMap(const core::TempoMap& tempo) {
    m_tempo = tempo;
    update();
}

void PianoRollWidget::setMode2(bool enabled) {
    m_mode2 = enabled;
    if (m_mode2) {
        syncAutoMode2Connections();
    }
    update();
}

void PianoRollWidget::setVoicebankName(const QString& name) {
    m_voicebankName = name.isEmpty() ? "Default" : name;
    update();
}

void PianoRollWidget::setPortrait(const QPixmap& picture, double opacity) {
    opacity = std::clamp(opacity, 0.0, 1.0);
    if (picture.cacheKey() == m_portrait.cacheKey() && opacity == m_portraitOpacity) return;
    if (picture.cacheKey() == m_portrait.cacheKey()) { // only the opacity: no transition
        m_portraitOpacity = opacity;
        update();
        return;
    }
    const bool animate = m_portraitTransition != PortraitTransition::None && isVisible();
    if (animate) {
        // Leaving from what is on screen, so a change in the middle of another does not jump.
        const bool moving = m_portraitProgress < 1.0;
        m_portraitOld = moving ? portraitOnScreen() : m_portraitScaled;
        m_portraitOldOpacity = moving ? 1.0 : m_portraitOpacity;
        if (!m_portraitAnimation) {
            m_portraitAnimation = new QVariantAnimation(this);
            m_portraitAnimation->setStartValue(0.0);
            m_portraitAnimation->setEndValue(1.0);
            m_portraitAnimation->setDuration(260);
            m_portraitAnimation->setEasingCurve(QEasingCurve::InOutCubic);
            // Only the right half, where the pictures are.
            connect(m_portraitAnimation, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
                m_portraitProgress = v.toDouble();
                update(width() / 2 - 1, 0, width() - width() / 2 + 1, height());
            });
            connect(m_portraitAnimation, &QVariantAnimation::finished, this, [this]() { m_portraitOld = QPixmap(); });
        }
        m_portraitAnimation->stop();
    } else if (m_portraitAnimation) {
        m_portraitAnimation->stop();
    }
    m_portraitScaled = QPixmap();
    m_portrait = picture;
    m_portraitOpacity = opacity;
    m_portraitProgress = animate ? 0.0 : 1.0;
    if (animate) {
        m_portraitAnimation->start();
    } else {
        m_portraitOld = QPixmap();
        update();
    }
}

void PianoRollWidget::setBackings(std::vector<BackingBand> bands) {
    const bool bandsChange = bands.size() != m_backings.size();
    m_backings = std::move(bands);
    m_backingScales.assign(m_backings.size(), 1.0f);
    for (size_t b = 0; b < m_backings.size(); ++b) {
        const auto& audio = m_backings[b].audio;
        if (!audio) continue;
        float peak = 0.0f;
        for (size_t i = 0; i < audio->peakMax.size(); ++i) peak = std::max({peak, audio->peakMax[i], -audio->peakMin[i]});
        m_backingScales[b] = peak > 0.01f ? 1.0f / peak : 1.0f;
    }
    if (m_backingDragIndex >= static_cast<int>(m_backings.size())) {
        m_backingDragIndex = -1;
        if (m_dragMode == DragMode::Backing || m_dragMode == DragMode::BackingGain) m_dragMode = DragMode::None;
    }
    if (bandsChange) updateScrollBars(); // the grid starts lower, or higher, now
    update();
}

void PianoRollWidget::setBackingOffsetMs(int index, double offsetMs) {
    if (index < 0 || index >= static_cast<int>(m_backings.size()) || m_backings[static_cast<size_t>(index)].offsetMs == offsetMs) return;
    m_backings[static_cast<size_t>(index)].offsetMs = offsetMs;
    update();
}

void PianoRollWidget::setBackingGainDb(int index, double db) {
    if (index < 0 || index >= static_cast<int>(m_backings.size()) || m_backings[static_cast<size_t>(index)].gainDb == db) return;
    m_backings[static_cast<size_t>(index)].gainDb = db;
    update();
}

QRect PianoRollWidget::backingFader(int index) const {
    const int h = backingBandHeight();
    return QRect(8, kRulerHeight + (index + 1) * h - (h >= 40 ? 14 : 6), kKeyWidth - 16, 3);
}

void PianoRollWidget::moveBackingFader(int index, double db) {
    if (index < 0 || index >= static_cast<int>(m_backings.size())) return;
    db = std::clamp(std::round(db), static_cast<double>(core::kMinBackingGainDb), static_cast<double>(core::kMaxBackingGainDb));
    if (m_backings[static_cast<size_t>(index)].gainDb == db) return;
    setBackingGainDb(index, db);
    emit backingGainChanged(index, db);
}

void PianoRollWidget::setPlayheadTick(int tick) {
    const int clamped = std::max(0, tick);
    if (m_playheadTick == clamped) return;
    const int oldX = tickToX(m_playheadTick);
    m_playheadTick = clamped;
    // During playback only the playhead moves, many times a second: the rest is put back as it was
    // (see paintEvent), unless a note begins or ends to sound. A scroll repaints everything by itself.
    if (m_playbackActive && isVisible()) {
        if (soundingNotes() != m_sounding) return update();
        const int newX = tickToX(clamped);
        const int left = std::min(oldX, newX) - 2;
        QOpenGLWidget::update(QRect(left, 0, std::max(oldX, newX) - left + 3, viewportHeight()));
        return;
    }
    update();
}

std::vector<int> PianoRollWidget::soundingNotes() const {
    std::vector<int> ids;
    for (const auto& n : m_notes) {
        if (isSounding(n)) ids.push_back(n.id);
    }
    return ids;
}

void PianoRollWidget::setPlaybackActive(bool active) {
    if (m_playbackActive == active) return;
    m_playbackActive = active;
    if (!active) finishCameraGlide();
    update();
}

void PianoRollWidget::followPlayhead(bool force) {
    if (!m_hScroll || !m_vScroll) return;
    const int viewLeft = kKeyWidth;
    const int viewRight = viewportWidth();
    const int viewW = std::max(1, viewRight - viewLeft);
    const int x = tickToX(m_playheadTick);
    const double pxPerTick = m_pixelsPerBeat / static_cast<double>(core::kTicksPerBeat);
    const int playheadPx = static_cast<int>(std::lround(m_playheadTick * pxPerTick));
    int goalX = m_hScroll->value();

    if (m_followContinuous) {
        // Hold the playhead at a third of the view; before it gets there the view stays at 0.
        goalX = std::max(0, playheadPx - viewW / 3);
        if (goalX > m_hScroll->maximum()) m_hScroll->setMaximum(goalX);
    } else {
        // Page flip when the playhead reaches 90% of the view; land it at 10% from the left.
        const int flipX = viewLeft + static_cast<int>(viewW * 0.9);
        const bool inView = x >= viewLeft && x <= viewRight;
        const bool wasInView = m_lastFollowX >= viewLeft && m_lastFollowX <= viewRight;
        const bool needsPage = force ? (x < viewLeft || x > flipX)
                                     : (x > flipX && (inView || wasInView));
        if (needsPage) {
            goalX = std::max(0, playheadPx - static_cast<int>(viewW * 0.1));
            // Extend the scroll range if playback runs past the last note
            if (goalX > m_hScroll->maximum()) m_hScroll->setMaximum(goalX);
        }
    }
    m_lastFollowX = tickToX(m_playheadTick);

    // Continuous follow moves the goal a little every frame: the camera rides along with it, so the
    // playhead stays put on screen instead of trailing behind by the glide time.
    const bool riding = m_followContinuous && !force;
    moveCameraTo(goalX, m_followVertical ? followGoalY(m_vScroll->value()) : m_vScroll->value(), riding);
}

PianoRollWidget::~PianoRollWidget() {
    if (!m_scene) return;
    makeCurrent();
    m_scene.reset();
    doneCurrent();
}

int PianoRollWidget::followGoalY(int currentY) const {
    // The note sounding under the playhead: when its row leaves the middle of the view, the view
    // moves so that the row sits in the middle again. Inside the middle there is no move, so the
    // view does not shake on every note.
    const int viewH = std::max(1, gridBottom() - headerHeight());
    const int margin = viewH / 5;
    const core::Note* sounding = nullptr;
    for (const auto& n : m_notes) {
        if (m_playheadTick >= n.startTick && m_playheadTick < n.startTick + n.lengthTicks) {
            sounding = &n;
            break;
        }
    }
    if (!sounding) return currentY;
    const int rowTop = (kMaxNote - sounding->noteNum) * m_rowHeight;
    const int rowBottom = rowTop + m_rowHeight;
    const bool inMiddle = rowTop - currentY >= margin && rowBottom - currentY <= viewH - margin;
    if (inMiddle) return currentY;
    const int goal = rowTop + m_rowHeight / 2 - viewH / 2;
    return std::clamp(goal, 0, m_vScroll->maximum());
}

void PianoRollWidget::setFollowSmoothing(int tauMs) {
    m_followTauMs = std::max(0, tauMs);
    if (m_followTauMs == 0 && m_camTimer) m_camTimer->stop();
}

void PianoRollWidget::moveCameraTo(int x, int y, bool riding) {
    x = std::max(0, x);
    y = std::max(0, y);
    if (m_followTauMs <= 0) {
        // Instant: set the scroll bars at once.
        if (m_camTimer) m_camTimer->stop();
        m_camGoalX = x;
        m_camGoalY = y;
        m_hScroll->setValue(x);
        m_vScroll->setValue(y);
        return;
    }
    // The camera is the goal plus an offset that fades away. A jump of the goal (a seek, a page flip,
    // the start) turns into offset, so the view glides there; when riding, the goal moves on with the
    // playhead and the offset is left as it was.
    // Idle: no glide on its way (the timer is off and, during playback, the last step left no offset).
    const bool idle = (!m_camTimer || !m_camTimer->isActive()) && (!m_playbackActive || (m_camOffX == 0.0 && m_camOffY == 0.0));
    if (idle) m_camClock.restart();
    // Start from where the view really is: a scroll by hand or a held bar moved it.
    if (idle || std::lround(m_camX) != m_hScroll->value()) m_camX = m_hScroll->value();
    if (idle || std::lround(m_camY) != m_vScroll->value()) m_camY = m_vScroll->value();
    // Riding, a small step of the goal is the playhead moving on, no jump: the offset is measured
    // from where the goal was. A big step (a seek, a zoom) still glides.
    const bool step = riding && std::abs(x - m_camGoalX) < std::max(1, viewportWidth() / 4);
    m_camOffX = m_camX - (step ? m_camGoalX : x);
    m_camOffY = m_camY - y;
    m_camGoalX = x;
    m_camGoalY = y;
    if (!m_camTimer) {
        m_camTimer = new QTimer(this);
        m_camTimer->setTimerType(Qt::PreciseTimer);
        m_camTimer->setInterval(8);
        connect(m_camTimer, &QTimer::timeout, this, &PianoRollWidget::stepCamera);
    }
    if (m_playbackActive) {
        // Step now, in the same frame as the playhead, so both move together; the timer only
        // finishes a glide that is left when playback stops.
        m_camTimer->stop();
        stepCamera();
        return;
    }
    if (!m_camTimer->isActive()) m_camTimer->start();
}

void PianoRollWidget::stepCamera() {
    // The offset shrinks by a share that depends on the time since the last step, so the speed does
    // not change with the frame rate. Positions are kept with fractions of a pixel: the scroll bars
    // get them rounded, and the glide slows down evenly to its end.
    // Nanoseconds: whole milliseconds would drop a fraction at every step and slow the glide down.
    const double dt = std::min(100.0, static_cast<double>(m_camClock.nsecsElapsed()) * 1e-6);
    m_camClock.restart();
    const double keep = m_followTauMs > 0 ? std::exp(-dt / m_followTauMs) : 0.0;
    const auto fade = [keep](double off) { return std::abs(off * keep) < 0.5 ? 0.0 : off * keep; };
    m_camOffX = fade(m_camOffX);
    m_camOffY = fade(m_camOffY);
    m_camX = m_camGoalX + m_camOffX;
    m_camY = m_camGoalY + m_camOffY;
    if (m_camX > m_hScroll->maximum()) m_hScroll->setMaximum(static_cast<int>(std::ceil(m_camX)));
    m_hScroll->setValue(static_cast<int>(std::lround(m_camX)));
    m_vScroll->setValue(static_cast<int>(std::lround(m_camY)));
    // A bar held at its end is where the view is.
    if (std::lround(m_camX) != m_hScroll->value()) m_camX = m_hScroll->value();
    if (std::lround(m_camY) != m_vScroll->value()) m_camY = m_vScroll->value();
    if (m_camOffX == 0.0 && m_camOffY == 0.0) m_camTimer->stop();
}

void PianoRollWidget::finishCameraGlide() {
    // Playback stopped halfway through a glide: the timer takes it to its end.
    if (m_camTimer && !m_camTimer->isActive() && (m_camOffX != 0.0 || m_camOffY != 0.0)) {
        m_camClock.restart();
        m_camTimer->start();
    }
}

int PianoRollWidget::contentEndTick() const {
    int maxTick = core::kTicksPerBeat * 16;
    const auto extend = [&](const std::vector<core::Note>& notes) {
        for (const auto& n : notes) maxTick = std::max(maxTick, n.startTick + n.lengthTicks + core::kTicksPerBeat * 4);
    };
    extend(m_notes);
    for (const auto& g : m_ghostTracks) extend(g.notes);
    return maxTick;
}

PianoRollWidget::ViewRange PianoRollWidget::viewRange() const {
    const double pxPerTick = m_pixelsPerBeat / static_cast<double>(core::kTicksPerBeat);
    const int viewH = std::max(1, gridBottom() - headerHeight());
    ViewRange v;
    v.startTick = m_scrollX / pxPerTick;
    v.endTick = (m_scrollX + std::max(1, viewportWidth() - kKeyWidth)) / pxPerTick;
    v.topPitch = kMaxNote + 0.5 - static_cast<double>(m_scrollY) / m_rowHeight;
    v.bottomPitch = kMaxNote + 0.5 - static_cast<double>(m_scrollY + viewH) / m_rowHeight;
    return v;
}

void PianoRollWidget::stopCamera() {
    if (m_camTimer) m_camTimer->stop();
    m_camOffX = m_camOffY = 0.0;
}

void PianoRollWidget::scrollViewTo(double startTick) {
    stopCamera();
    const double pxPerTick = m_pixelsPerBeat / static_cast<double>(core::kTicksPerBeat);
    m_hScroll->setValue(static_cast<int>(std::lround(std::max(0.0, startTick) * pxPerTick)));
}

void PianoRollWidget::scrollViewToPitch(double topPitch) {
    stopCamera();
    m_vScroll->setValue(static_cast<int>(std::lround((kMaxNote + 0.5 - topPitch) * m_rowHeight)));
}

void PianoRollWidget::zoomViewTo(double startTick, double endTick, bool keepEnd) {
    const double viewW = std::max(1, viewportWidth() - kKeyWidth);
    setHorizontalZoom(viewW * core::kTicksPerBeat / std::max(1.0, endTick - startTick));
    const double span = viewW * core::kTicksPerBeat / m_pixelsPerBeat; // after the zoom limits
    scrollViewTo(keepEnd ? endTick - span : startTick);
}

PianoRollWidget::OverviewStyle PianoRollWidget::overviewStyle() const {
    OverviewStyle s;
    s.background = m_palette.canvas;
    s.line = m_palette.laneLine;
    s.note = noteBaseColor(core::Note{}, false);
    s.frame = m_palette.text;
    s.accent = palette().color(QPalette::Highlight);
    s.playhead = QColor(218, 56, 56); // as drawPlayhead
    s.dark = m_palette.dark;
    return s;
}

std::uint64_t PianoRollWidget::overviewRevision() const {
    std::uint64_t h = 14695981039346656037ULL;
    const auto mixIn = [&h](std::uint64_t v) { h = (h ^ v) * 1099511628211ULL; };
    const auto addNotes = [&](const std::vector<core::Note>& notes) {
        mixIn(notes.size());
        for (const auto& n : notes) {
            mixIn(static_cast<std::uint64_t>(n.startTick));
            mixIn(static_cast<std::uint64_t>(n.lengthTicks));
            mixIn(static_cast<std::uint64_t>(n.noteNum * 2 + (n.lyric == "R" || n.lyric == "r" ? 1 : 0)));
        }
    };
    addNotes(m_notes);
    for (const auto& g : m_ghostTracks) {
        addNotes(g.notes);
        mixIn(g.color.rgba());
        mixIn(static_cast<std::uint64_t>(g.opacity * 100.0));
    }
    const OverviewStyle s = overviewStyle();
    for (const QColor& c : {s.background, s.line, s.note}) mixIn(c.rgba());
    return h;
}

void PianoRollWidget::setHorizontalZoom(double pixelsPerBeat) {
    m_pixelsPerBeat = std::clamp(pixelsPerBeat, 16.0, 480.0);
    updateScrollBars();
    update();
}

core::Note* PianoRollWidget::findNoteById(int id) {
    for (auto& n : m_notes) {
        if (n.id == id) return &n;
    }
    return nullptr;
}

void PianoRollWidget::updateNote(const core::Note& updated) {
    if (auto* existing = findNoteById(updated.id)) {
        *existing = updated;
        updateScrollBars();
        emit notesChanged();
        update();
    }
}

void PianoRollWidget::deleteSelectedNote() {
    if (m_selectedIds.empty() && m_selectedNoteId < 0) return;
    if (m_selectedIds.empty() && m_selectedNoteId >= 0) {
        m_selectedIds.insert(m_selectedNoteId);
    }

    const auto it = std::remove_if(m_notes.begin(), m_notes.end(), [&](const core::Note& n) {
        return m_selectedIds.count(n.id) > 0;
    });
    if (it != m_notes.end()) {
        m_notes.erase(it, m_notes.end());
        syncAutoMode2Connections();
        m_selectedIds.clear();
        m_selectedNoteId = -1;
        updateScrollBars();
        emit noteSelected(-1);
        emit notesChanged();
        update();
    }
}

void PianoRollWidget::selectAll() {
    m_selectedIds.clear();
    for (const auto& n : m_notes) {
        m_selectedIds.insert(n.id);
    }
    m_selectedNoteId = m_notes.empty() ? -1 : m_notes.front().id;
    emit noteSelected(m_selectedNoteId);
    update();
}

void PianoRollWidget::copySelected() {
    m_clipboard.clear();
    for (const auto& n : m_notes) {
        if (m_selectedIds.count(n.id) > 0 || n.id == m_selectedNoteId) {
            m_clipboard.push_back(n);
        }
    }
    std::sort(m_clipboard.begin(), m_clipboard.end(), [](const core::Note& a, const core::Note& b) {
        return a.startTick < b.startTick;
    });
}

void PianoRollWidget::cutSelected() {
    copySelected();
    deleteSelectedNote();
}

void PianoRollWidget::pasteClipboard() {
    if (m_clipboard.empty()) return;
    const int baseTick = m_clipboard.front().startTick;
    const int targetTick = snapTick(m_playheadTick);

    m_selectedIds.clear();
    int nextId = nextNoteId();
    for (auto n : m_clipboard) {
        n.id = nextId++;
        n.startTick = std::max(0, targetTick + (n.startTick - baseTick));
        m_notes.push_back(n);
        m_selectedIds.insert(n.id);
        m_selectedNoteId = n.id;
    }
    syncAutoMode2Connections();
    updateScrollBars();
    emit noteSelected(m_selectedNoteId);
    emit notesChanged();
    update();
}

void PianoRollWidget::duplicateSelected() {
    copySelected();
    if (m_clipboard.empty()) return;

    const int baseTick = m_clipboard.front().startTick;
    int maxEndTick = baseTick;
    for (const auto& n : m_clipboard) {
        maxEndTick = std::max(maxEndTick, n.startTick + n.lengthTicks);
    }

    // Right after the notes copied, or in the first gap further on that takes the copies as they are:
    // notes of the track do not overlap.
    int offset = maxEndTick - baseTick;
    for (int needed = offset;; offset = needed) {
        for (const auto& n : m_notes) {
            const int end = n.startTick + n.lengthTicks;
            if (end <= baseTick + offset) continue;
            for (const auto& c : m_clipboard) {
                const int start = c.startTick + offset;
                if (start < end && n.startTick < start + c.lengthTicks) needed = std::max(needed, end - c.startTick);
            }
        }
        if (needed == offset) break;
    }

    m_selectedIds.clear();
    int nextId = nextNoteId();
    const int firstId = nextId;
    for (auto n : m_clipboard) {
        n.id = nextId++;
        n.startTick += offset;
        m_notes.push_back(n);
        m_selectedIds.insert(n.id);
        m_selectedNoteId = n.id;
    }
    syncAutoMode2Connections();
    updateScrollBars();
    revealNote(firstId); // the gap may be off the screen
    emit noteSelected(m_selectedNoteId);
    emit notesChanged();
    update();
}

int PianoRollWidget::tickToX(int tick) const {
    const double pxPerTick = m_pixelsPerBeat / static_cast<double>(core::kTicksPerBeat);
    return kKeyWidth + static_cast<int>(std::round(tick * pxPerTick)) - m_scrollX;
}

int PianoRollWidget::xToTick(int x) const {
    const double pxPerTick = m_pixelsPerBeat / static_cast<double>(core::kTicksPerBeat);
    return static_cast<int>(std::round((x - kKeyWidth + m_scrollX) / pxPerTick));
}

int PianoRollWidget::noteToY(int noteNum) const {
    return headerHeight() + (kMaxNote - noteNum) * m_rowHeight - m_scrollY;
}

int PianoRollWidget::yToNote(int y) const {
    const int idx = (y - headerHeight() + m_scrollY) / m_rowHeight;
    return std::clamp(kMaxNote - idx, kMinNote, kMaxNote);
}

double PianoRollWidget::yToPitch(int y) const {
    return static_cast<double>(kMaxNote) - (static_cast<double>(y - headerHeight() + m_scrollY) / m_rowHeight) + 0.5;
}

int PianoRollWidget::pitchToY(double pitch) const {
    return static_cast<int>(std::round(pitchToYF(pitch)));
}

double PianoRollWidget::pitchToYF(double pitch) const {
    return headerHeight() + (kMaxNote - pitch + 0.5) * m_rowHeight - m_scrollY;
}

int PianoRollWidget::snapTick(int tick) const {
    if (m_snapTicks <= 1) return std::max(0, tick);
    const int snapped = static_cast<int>(std::round(static_cast<double>(tick) / m_snapTicks)) * m_snapTicks;
    return std::max(0, snapped);
}

double PianoRollWidget::noteWidthPx(const core::Note& note) const {
    return tickToXF(note.startTick + note.lengthTicks) - tickToXF(note.startTick);
}

QRect PianoRollWidget::noteRect(const core::Note& note) const {
    const int x1 = tickToX(note.startTick);
    const int x2 = tickToX(note.startTick + note.lengthTicks);
    const int y = noteToY(note.noteNum);
    return QRect(x1, y + 1, std::max(6, x2 - x1), m_rowHeight - 2);
}

int PianoRollWidget::hitTestNote(const QPoint& pos, NoteEdge* edge) const {
    if (edge) *edge = NoteEdge::None;
    for (auto it = m_notes.rbegin(); it != m_notes.rend(); ++it) {
        const QRect r = noteRect(*it);
        if (r.contains(pos)) {
            if (edge) {
                // Each edge takes 7 px; a narrow note is split in two halves.
                // With fingers, 16 px, and the middle third stays to move the note.
                const int reach = m_fingerInput ? std::min(16, r.width() / 3) : std::min(7, r.width() / 2);
                if (pos.x() >= r.right() - reach) *edge = NoteEdge::Right;
                else if (pos.x() <= r.left() + reach) *edge = NoteEdge::Left;
            }
            return it->id;
        }
    }
    return -1;
}

bool PianoRollWidget::hitTestPitchPoint(const QPoint& pos, int& outNoteId, int& outPointIdx, int reach) const {
    if (!m_mode2 || !m_showPitchPoints || m_pixelsPerBeat < 36.0) return false;
    for (const auto& note : m_notes) {
        if (note.pitchPoints.empty()) continue;
        const bool selected = m_selectedIds.count(note.id) > 0 || note.id == m_selectedNoteId;
        if (!selected && noteWidthPx(note) < kLodNearPx) continue;
        // PBS point (-1)
        const int pbsTick = static_cast<int>(std::round(tickAfterMs(note.startTick, note.pbsTimeMs)));
        const QPoint pbsPt(tickToX(pbsTick), pitchToY(note.noteNum + note.pbsPitchSemis));
        if ((pos - pbsPt).manhattanLength() <= reach) {
            outNoteId = note.id;
            outPointIdx = -1;
            return true;
        }

        double curMs = note.pbsTimeMs;
        for (size_t i = 0; i < note.pitchPoints.size(); ++i) {
            curMs += note.pitchPoints[i].widthMs;
            const int ptTick = static_cast<int>(std::round(tickAfterMs(note.startTick, curMs)));
            const QPoint pt(tickToX(ptTick), pitchToY(note.noteNum + note.pitchPoints[i].pitchOffsetSemis));
            // The points run left to right, so past the pointer (with its reach) none can match.
            if (pt.x() > pos.x() + reach + 1) break;
            if ((pos - pt).manhattanLength() <= reach) {
                outNoteId = note.id;
                outPointIdx = static_cast<int>(i);
                return true;
            }
        }
    }
    return false;
}

int PianoRollWidget::nextNoteId() const {
    int maxId = 0;
    for (const auto& n : m_notes) {
        maxId = std::max(maxId, n.id);
    }
    return maxId + 1;
}

void PianoRollWidget::syncAutoMode2Connections() {
    if (!m_mode2 || m_notes.empty()) return;

    std::vector<size_t> order(m_notes.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        return m_notes[a].startTick < m_notes[b].startTick;
    });

    for (size_t k = 0; k < order.size(); ++k) {
        core::Note& cur = m_notes[order[k]];
        if (cur.lyric == "R" || cur.lyric == "r") continue;

        const core::Note* prev = nullptr;
        if (k > 0) {
            const core::Note& cand = m_notes[order[k - 1]];
            if (core::isAutoPortamentoNeighbor(cur, cand, m_tempo)) {
                prev = &cand;
            }
        }

        const bool isDefaultAutoPoint =
            (cur.pitchPoints.size() == 1 &&
             std::abs(cur.pitchPoints[0].pitchOffsetSemis) < 1e-4 &&
             std::abs(cur.pitchPoints[0].widthMs - cur.portamentoMs) < 1e-4);

        if (prev) {
            if (cur.pitchPoints.empty()) {
                core::ensureDefaultMode2Points(cur, prev);
            } else if (isDefaultAutoPoint) {
                cur.pbsPitchSemis = static_cast<double>(prev->noteNum - cur.noteNum);
            }
        } else if (isDefaultAutoPoint) {
            cur.pitchPoints.clear();
        }
    }
}

void PianoRollWidget::updateScrollBars() {
    if (!m_hScroll || !m_vScroll) return;

    const int maxTick = contentEndTick();
    const double pxPerTick = m_pixelsPerBeat / static_cast<double>(core::kTicksPerBeat);
    const int contentW = static_cast<int>(maxTick * pxPerTick);
    const int viewW = std::max(1, viewportWidth() - kKeyWidth);
    m_hScroll->setRange(0, std::max(0, contentW - viewW));
    m_hScroll->setPageStep(viewW);
    m_hScroll->setValue(std::clamp(m_scrollX, 0, m_hScroll->maximum()));

    const int contentH = (kMaxNote - kMinNote + 1) * m_rowHeight;
    const int viewH = std::max(1, gridBottom() - headerHeight());
    m_vScroll->setRange(0, std::max(0, contentH - viewH));
    m_vScroll->setPageStep(viewH);
    m_vScroll->setValue(std::clamp(m_scrollY, 0, m_vScroll->maximum()));
}

std::vector<const core::Note*> PianoRollWidget::notesByTime() const {
    std::vector<const core::Note*> out;
    out.reserve(m_notes.size());
    for (const auto& n : m_notes) out.push_back(&n);
    std::stable_sort(out.begin(), out.end(),
                     [](const core::Note* a, const core::Note* b) { return a->startTick < b->startTick; });
    return out;
}

void PianoRollWidget::selectAdjacentNote(int dir, bool extend) {
    const auto order = notesByTime();
    if (order.empty()) return;
    const int last = static_cast<int>(order.size()) - 1;
    const auto indexOf = [&](int id) {
        for (int i = 0; i <= last; ++i) if (order[static_cast<size_t>(i)]->id == id) return i;
        return -1;
    };
    int low = -1, high = -1, count = 0;
    for (int i = 0; i <= last; ++i) {
        if (!m_selectedIds.count(order[static_cast<size_t>(i)]->id)) continue;
        if (low < 0) low = i;
        high = i;
        ++count;
    }

    int active;
    if (low < 0) {
        // Nothing selected: start from the playhead.
        active = dir > 0 ? last : 0;
        if (dir > 0) {
            for (int i = last; i >= 0; --i) {
                const auto* n = order[static_cast<size_t>(i)];
                if (n->startTick + n->lengthTicks > m_playheadTick) active = i;
            }
        } else {
            for (int i = 0; i <= last; ++i) if (order[static_cast<size_t>(i)]->startTick < m_playheadTick) active = i;
        }
        extend = false;
    } else if (extend) {
        int anchor = indexOf(m_selectAnchorId);
        active = indexOf(m_selectedNoteId);
        // Not a range made with Shift+arrows: grow the selection on the side of the arrow.
        if (anchor < 0 || active < 0 || std::min(anchor, active) != low || std::max(anchor, active) != high ||
            count != high - low + 1) {
            anchor = dir > 0 ? low : high;
            active = dir > 0 ? high : low;
        }
        active = std::clamp(active + dir, 0, last);
        m_selectAnchorId = order[static_cast<size_t>(anchor)]->id;
        m_selectedIds.clear();
        for (int i = std::min(anchor, active); i <= std::max(anchor, active); ++i) {
            m_selectedIds.insert(order[static_cast<size_t>(i)]->id);
        }
    } else {
        active = std::clamp((dir > 0 ? high : low) + dir, 0, last);
    }
    m_selectedNoteId = order[static_cast<size_t>(active)]->id;
    if (!extend) {
        m_selectAnchorId = m_selectedNoteId;
        m_selectedIds = {m_selectedNoteId};
    }
    revealNote(m_selectedNoteId);
    emit noteSelected(m_selectedNoteId);
    update();
}

void PianoRollWidget::selectRangeTo(int noteId) {
    const core::Note* to = findNoteById(noteId);
    if (!to) return;
    const core::Note* from = nullptr;
    for (int id : {m_selectAnchorId, m_selectedNoteId}) {
        if (!from && m_selectedIds.count(id)) from = findNoteById(id);
    }
    if (!from) from = to; // nothing selected: a plain click
    const auto [first, last] = std::minmax(from->startTick, to->startTick);
    m_selectAnchorId = from->id;
    m_selectedIds.clear();
    for (const auto& n : m_notes) {
        if (n.startTick >= first && n.startTick <= last) m_selectedIds.insert(n.id);
    }
    m_selectedNoteId = noteId;
}

bool PianoRollWidget::noteAtRest(QRect& note, QRect& grid) const {
    const bool fingerDown = m_finger != Finger::None;
    if (!m_fingerPicked || fingerDown || m_dragMode != DragMode::None || m_playbackActive || m_inlineEditNoteId >= 0) return false;
    if (m_tool != EditTool::Select && m_tool != EditTool::DrawNote) return false;
    const core::Note* active = m_selectedIds.empty() ? nullptr : noteById(m_selectedNoteId);
    if (!active) return false;
    note = noteRect(*active);
    grid = QRect(QPoint(kKeyWidth, headerHeight()), QPoint(viewportWidth() - 1, gridBottom() - 1));
    return note.intersects(grid);
}

void PianoRollWidget::revealNote(int noteId) {
    const auto* note = findNoteById(noteId);
    if (!note) return;
    const QRect r = noteRect(*note);
    const int viewW = viewportWidth() - kKeyWidth;
    if (r.left() < kKeyWidth || std::min(r.right(), r.left() + viewW / 2) > viewportWidth()) {
        m_hScroll->setValue(m_scrollX + r.left() - kKeyWidth - viewW / 4);
    }
    const int bottom = gridBottom();
    if (r.top() < headerHeight() || r.bottom() > bottom) {
        m_vScroll->setValue(m_scrollY + r.center().y() - (headerHeight() + bottom) / 2);
    }
}

void PianoRollWidget::showNotesOfView() {
    const ViewRange view = viewRange();
    const double middle = (view.startTick + view.endTick) / 2.0, span = view.topPitch - view.bottomPitch;
    const core::Note* nearest = nullptr;
    double best = 0.0;
    int seen = 0, count = 0, low = kMaxNote, high = kMinNote;
    for (const auto& n : m_notes) {
        if (n.lyric == "R" || n.lyric == "r" || n.startTick + n.lengthTicks <= view.startTick || n.startTick >= view.endTick) continue;
        ++count;
        if (n.noteNum + 0.5 <= view.topPitch && n.noteNum - 0.5 >= view.bottomPitch) ++seen;
        low = std::min(low, n.noteNum);
        high = std::max(high, n.noteNum);
        const double distance = std::abs(n.startTick + n.lengthTicks / 2.0 - middle);
        if (nearest && distance >= best) continue;
        nearest = &n;
        best = distance;
    }
    if (!nearest || seen * 4 >= count * 3) return;
    // All of them if they fit, else around the one in the middle.
    const double center = high - low + 2.0 <= span ? (low + high) / 2.0 : nearest->noteNum;
    scrollViewToPitch(center + span / 2.0);
}

const core::Note* PianoRollWidget::hitTestGhostTrack(const QPoint& pos, const GhostTrack** track) const {
    if (pos.x() < kKeyWidth || pos.y() < headerHeight() || pos.y() > gridBottom()) return nullptr;
    // The last one is drawn on top.
    for (auto g = m_ghostTracks.rbegin(); g != m_ghostTracks.rend(); ++g) {
        for (const auto& n : g->notes) {
            if (n.lyric == "R" || n.lyric == "r" || !noteRect(n).contains(pos)) continue;
            if (track) *track = &*g;
            return &n;
        }
    }
    return nullptr;
}

void PianoRollWidget::resizeEvent(QResizeEvent* event) {
    QOpenGLWidget::resizeEvent(event);
    updateScrollBars();
    if (m_inlineEditNoteId >= 0) { // the keyboard of a phone takes half the grid
        revealNote(m_inlineEditNoteId);
        placeInlineLyricEdit();
    }
}

} // namespace utau::ui

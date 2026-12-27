// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// PianoRollWidget: painting (grid, keyboard, notes, pitch curves, parameter lanes).
#include "ui/pianoroll/PianoRollWidget.hpp"
#include "core/tools/ColorTheme.hpp"
#include "ui/app/AppStyle.hpp"
#include "ui/pianoroll/JunctionMarks.hpp"
#include "ui/app/Translator.hpp"
#include "core/model/Vibrato.hpp"
#include "core/model/PitchCurve.hpp"

#include <QFileInfo>
#include <QPainter>
#include <QPainterPath>
#include <QElapsedTimer>
#include <QOpenGLFunctions>
#include <QPaintEngine>
#include <QPaintEvent>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>

namespace utau::ui {

namespace {

/// a*t + b*(1-t), per channel.
QColor mix(const QColor& a, const QColor& b, double t) {
    auto ch = [&](int x, int y) { return static_cast<int>(std::lround(x * t + y * (1.0 - t))); };
    return QColor(ch(a.red(), b.red()), ch(a.green(), b.green()), ch(a.blue(), b.blue()));
}

/// One device pixel wide whatever the screen scale: a plain 1 px pen is two pixels on a 2x
/// display, which made the grid and note outlines look heavy.
QPen hair(const QColor& c, Qt::PenStyle style = Qt::SolidLine) {
    QPen pen(c, 0, style);
    pen.setCosmetic(true);
    return pen;
}

bool isBlackKey(int midiNote) {
    const int pc = ((midiNote % 12) + 12) % 12;
    return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
}

QString noteName(int midiNote) {
    static constexpr std::array<const char*, 12> kNames = {
        "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
    };
    const int pc = ((midiNote % 12) + 12) % 12;
    const int octave = (midiNote / 12) - 1;
    return QString("%1%2").arg(kNames[pc]).arg(octave);
}

/// Under the line of a value.
QColor laneFill(QColor note) {
    note.setAlphaF(0.35f);
    return note;
}

} // namespace

namespace {

/// With UTAURT_FRAMESTATS set, prints once a second how many frames the piano roll drew, how long the
/// painting took on the CPU side and how much of the widget each frame asked for.
class FrameStats {
public:
    explicit FrameStats(const QRect& dirty, const QSize& size) {
        static const bool enabled = qEnvironmentVariableIsSet("UTAURT_FRAMESTATS");
        m_on = enabled;
        if (!m_on) return;
        m_area = dirty.width() * static_cast<double>(dirty.height()) / std::max(1.0, size.width() * static_cast<double>(size.height()));
        m_timer.start();
    }
    ~FrameStats() {
        if (!m_on) return;
        static QElapsedTimer window, sinceLast;
        static int frames = 0;
        static double total = 0, worst = 0, area = 0, gap = 0;
        if (!window.isValid()) window.start();
        if (sinceLast.isValid()) gap = std::max(gap, sinceLast.nsecsElapsed() / 1e6);
        sinceLast.restart();
        const double ms = m_timer.nsecsElapsed() / 1e6;
        ++frames;
        total += ms;
        worst = std::max(worst, ms);
        area += m_area;
        if (window.elapsed() >= 1000) {
            std::fprintf(stderr, "frames=%d paint avg=%.2f ms max=%.2f ms longest gap=%.1f ms area=%.0f%%\n", frames, total / frames, worst, gap, 100.0 * area / frames);
            frames = 0; total = worst = area = gap = 0;
            window.restart();
        }
    }
    FrameStats(const FrameStats&) = delete;
    FrameStats& operator=(const FrameStats&) = delete;

private:
    bool m_on = false;
    double m_area = 0;
    QElapsedTimer m_timer;
};

} // namespace

void PianoRollWidget::paintEvent(QPaintEvent* event) {
    const FrameStats stats(event->rect(), size());
    m_dirtyRect = rect();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, false);

    const int vw = viewportWidth();
    const int bottom = gridBottom();
    const QRect rulerArea(kKeyWidth, 0, vw - kKeyWidth, kRulerHeight);
    const QRect gridArea(kKeyWidth, headerHeight(), vw - kKeyWidth, bottom - headerHeight());

    // Into something else than the screen (a picture of the widget) everything is drawn.
    const bool onScreen = p.paintEngine() && p.paintEngine()->type() == QPaintEngine::OpenGL2 && context() && QOpenGLContext::currentContext() == context();
    if (!onScreen) {
        drawScene(p, gridArea, rulerArea);
    } else if (m_playbackActive && !m_sceneChanged && sceneUsable() && m_scrollX == m_sceneScrollX) {
        restoreScene(p);
    } else if (m_playbackActive && !m_sceneChanged && sceneUsable() && sceneMovable()) {
        moveScene(p);
    } else {
        m_sceneChanged = false; // before drawing: what asks for another frame meanwhile gets it
        m_sounding = soundingNotes();
        m_centeredText = false;
        drawScene(p, gridArea, rulerArea);
        if (m_playbackActive) keepScene(p);
        else m_scene.reset();
    }
    drawFixed(p);
    p.save();
    p.setClipRect(QRect(kKeyWidth, 0, vw - kKeyWidth, viewportHeight())); // not over the voicebank's name
    drawPlayhead(p, gridArea, rulerArea);
    p.restore();

    // Rubberband box selection
    if (m_dragMode == DragMode::RubberBand) {
        const QRect box = QRect(m_dragStartPos, m_dragCurPos).normalized().intersected(gridArea);
        p.fillRect(box, laneFill(look().accent));
        p.setPen(QPen(look().accent, 1, Qt::DashLine));
        p.drawRect(box);
    }

    emit viewPainted();
}

bool PianoRollWidget::sceneUsable() const {
    return m_scene && m_scene->isValid() && m_sceneContext == context() && m_scene->size() == (QSizeF(size()) * devicePixelRatioF()).toSize();
}

void PianoRollWidget::keepScene(QPainter& p) {
    if (!QOpenGLFramebufferObject::hasOpenGLFramebufferBlit()) return; // OpenGL ES 2: every frame is drawn
    p.beginNativePainting();
    if (!sceneUsable()) {
        m_scene = std::make_unique<QOpenGLFramebufferObject>((QSizeF(size()) * devicePixelRatioF()).toSize());
        m_sceneContext = context();
    }
    context()->functions()->glDisable(GL_SCISSOR_TEST);
    QOpenGLFramebufferObject::blitFramebuffer(m_scene.get(), nullptr); // null: this widget
    p.endNativePainting();
    m_sceneScrollX = m_scrollX;
}

void PianoRollWidget::restoreScene(QPainter& p) {
    p.beginNativePainting();
    context()->functions()->glDisable(GL_SCISSOR_TEST);
    QOpenGLFramebufferObject::blitFramebuffer(nullptr, m_scene.get());
    p.endNativePainting();
}

bool PianoRollWidget::sceneMovable() const {
    // Whole pixels of the screen only, or the picture would blur.
    const double dpr = devicePixelRatioF();
    const auto whole = [dpr](int px) { return std::abs(px * dpr - std::round(px * dpr)) < 1e-6; };
    const int by = m_scrollX - m_sceneScrollX;
    if (by <= 0 || by > (viewportWidth() - kKeyWidth) / 2 || !whole(by) || !whole(kKeyWidth) || !whole(width())) return false;
    // Balloons keep inside the view, and so do the texts in the middle of a lane.
    if (m_centeredText || m_pitchScreen || m_dragMode != DragMode::None || m_hoverPitchIdx >= 0) return false;
    const core::Note* hovered = noteById(m_hoverNoteId);
    return !hovered || noteWidthPx(*hovered) >= kLodNearPx;
}

void PianoRollWidget::moveScene(QPainter& p) {
    const double dpr = devicePixelRatioF();
    const auto px = [dpr](int v) { return static_cast<int>(std::lround(v * dpr)); };
    const int by = m_scrollX - m_sceneScrollX;
    const QSize size = m_scene->size();
    const int keys = px(kKeyWidth), step = px(by);
    p.beginNativePainting();
    context()->functions()->glDisable(GL_SCISSOR_TEST);
    QOpenGLFramebufferObject::blitFramebuffer(nullptr, QRect(0, 0, keys, size.height()), m_scene.get(), QRect(0, 0, keys, size.height()));
    const int moved = size.width() - keys - step;
    QOpenGLFramebufferObject::blitFramebuffer(nullptr, QRect(keys, 0, moved, size.height()), m_scene.get(), QRect(keys + step, 0, moved, size.height()));
    p.endNativePainting();

    // What came into view, and a little before it: a mark at the start of a note sticks out to its
    // left, and is drawn only once the note is in view.
    constexpr int kSticksOut = 48;
    std::vector<QRect> areas = {QRect(width() - by - kSticksOut, 0, by + kSticksOut, height())};
    // The portrait stays in place behind the notes: there, and where the copy has just taken it to.
    const QRect grid(kKeyWidth, headerHeight(), viewportWidth() - kKeyWidth, gridBottom() - headerHeight());
    if (const QRect portrait = portraitRect(grid); !portrait.isEmpty()) areas.push_back(portrait.adjusted(-by, 0, 0, 0));
    const QRect view(kKeyWidth, 0, width() - kKeyWidth, height());
    for (const QRect& area : areas) {
        m_dirtyRect = area.intersected(view);
        if (m_dirtyRect.isEmpty()) continue;
        // Under the clips the drawing sets for itself. In pixels of the screen.
        const QRect pixels(QPoint(static_cast<int>(std::floor(m_dirtyRect.left() * dpr)), static_cast<int>(std::floor(m_dirtyRect.top() * dpr))),
                           QPoint(static_cast<int>(std::ceil((m_dirtyRect.right() + 1) * dpr)) - 1, static_cast<int>(std::ceil((m_dirtyRect.bottom() + 1) * dpr)) - 1));
        p.paintEngine()->setSystemClip(pixels);
        p.save();
        p.setClipRect(m_dirtyRect); // the system's clip counts from the next one that is set
        drawScene(p, grid, QRect(kKeyWidth, 0, viewportWidth() - kKeyWidth, kRulerHeight));
        p.restore();
    }
    p.paintEngine()->setSystemClip(QRegion());
    p.setClipRect(rect());
    p.setClipping(false);
    m_dirtyRect = rect();
    keepScene(p);
}

QRect PianoRollWidget::columnsOf(const QRect& area) const {
    constexpr int kRoom = 64;
    return area.intersected(QRect(m_dirtyRect.left() - kRoom, area.top(), m_dirtyRect.width() + 2 * kRoom, area.height()));
}

/// All but what moves by itself: the playhead and the selection box. Only what falls in m_dirtyRect.
void PianoRollWidget::drawScene(QPainter& p, const QRect& wholeGrid, const QRect& wholeRuler) {
    const QRect gridArea = columnsOf(wholeGrid), rulerArea = columnsOf(wholeRuler);
    const int vw = viewportWidth();
    const QRect keyboardArea(0, headerHeight(), kKeyWidth, gridBottom() - headerHeight());

    p.fillRect(rect(), m_palette.canvas);
    drawGrid(p, gridArea);
    drawPortrait(p, wholeGrid);
    p.save();
    p.setClipRect(gridArea);
    drawJunctionBand(p, gridArea);
    p.restore();
    drawNotes(p, gridArea);
    drawEnvelopeLines(p, gridArea);
    drawWaves(p, gridArea);
    drawGhosts(p, gridArea);
    drawPitchCurves(p, gridArea);
    drawPointBalloon(p, gridArea);
    drawNoteDragBalloon(p, gridArea);
    drawPitchLegend(p, gridArea);
    drawVibratoBox(p, gridArea);
    drawNoteLabels(p, gridArea);
    drawJunctionMarks(p, gridArea);
    drawHoverBalloon(p, gridArea);
    if (m_dirtyRect.top() < headerHeight()) {
        drawRuler(p, rulerArea);
        drawBackings(p, vw);
    }
    if (m_dirtyRect.left() < kKeyWidth) drawKeyboard(p, keyboardArea);
    if (m_dirtyRect.bottom() >= gridBottom()) drawLanes(p);
    if (m_dirtyRect.left() >= kKeyWidth) return;

    // Name of the voicebank, over the keyboard: the whole name, in a smaller font or on two lines when it is long.
    p.fillRect(0, 0, kKeyWidth, kRulerHeight, m_palette.panel);
    p.setPen(m_palette.tempoInitial);
    const QRect nameBox(6, 1, kKeyWidth - 8, kRulerHeight - 2);
    bool placed = false;
    for (int px = 11; px >= 9 && !placed; --px) {
        p.setFont(uiFont(px, true));
        if (p.fontMetrics().horizontalAdvance(m_voicebankName) <= nameBox.width()) {
            p.drawText(nameBox, Qt::AlignLeft | Qt::AlignVCenter, m_voicebankName);
            placed = true;
        }
    }
    if (!placed) {
        p.setFont(uiFont(9, true));
        const QFontMetrics fm = p.fontMetrics();
        // Two lines, cut at a space when there is one; what still does not fit ends in "...".
        const int cut = [&]() {
            int best = -1;
            for (int i = 1; i < m_voicebankName.size(); ++i) {
                if (m_voicebankName[i] == ' ' && fm.horizontalAdvance(m_voicebankName.left(i)) <= nameBox.width()) best = i;
            }
            if (best >= 0) return best;
            int n = 1;
            while (n < m_voicebankName.size() && fm.horizontalAdvance(m_voicebankName.left(n + 1)) <= nameBox.width()) ++n;
            return n;
        }();
        const QString first = m_voicebankName.left(cut).trimmed();
        const QString second = fm.elidedText(m_voicebankName.mid(cut).trimmed(), Qt::ElideRight, nameBox.width());
        const int line = fm.height() - 1;
        p.drawText(QPoint(nameBox.left(), nameBox.top() + fm.ascent()), first);
        p.drawText(QPoint(nameBox.left(), nameBox.top() + fm.ascent() + line), second);
    }
}

QColor PianoRollWidget::noteBaseColor(const core::Note& note, bool selected) const {
    // UTAU: COLOR_NOTE_NOR / _SEL / _TOP (first of the selection), and the R* keys for rests.
    // A layer with its own color keeps it for unselected notes.
    const bool rest = note.lyric == "R" || note.lyric == "r";
    const bool top = selected && note.id == m_selectedNoteId && m_selectedIds.size() > 1;
    if (selected) {
        if (rest) return top ? m_palette.restTop : m_palette.restSel;
        return top ? m_palette.noteTop : m_palette.noteSel;
    }
    if (rest) return m_palette.rest;
    const bool customLayer = m_activeTrackColor.isValid() && m_activeTrackColor != QColor(0x00, 0xA5, 0xE1);
    return customLayer ? m_activeTrackColor : m_palette.note;
}

bool PianoRollWidget::isSounding(const core::Note& note) const {
    return m_playbackActive && note.lyric != "R" && note.lyric != "r" &&
           m_playheadTick >= note.startTick && m_playheadTick < note.startTick + note.lengthTicks;
}

QColor PianoRollWidget::noteFill(const QColor& base, bool sounding) const {
    return mix(base, m_palette.rowWhite, sounding ? 0.7 : 0.365);
}

QColor PianoRollWidget::noteTextColor(const core::Note& note, bool selected) const {
    if (isSounding(note)) return palette().color(QPalette::HighlightedText);
    if (!selected) return m_palette.noteText;
    const bool top = note.id == m_selectedNoteId && m_selectedIds.size() > 1;
    return top ? m_palette.noteTextTop : m_palette.noteTextSel;
}

void PianoRollWidget::drawBackings(QPainter& p, int width) {
    for (size_t b = 0; b < m_backings.size(); ++b) {
        const int h = backingBandHeight();
        drawBacking(p, QRect(0, kRulerHeight + static_cast<int>(b) * h, width, h), m_backings[b], m_backingScales[b], backingFader(static_cast<int>(b)));
    }
}

QImage PianoRollWidget::backingPicture() {
    QImage image(viewportWidth(), headerHeight(), QImage::Format_ARGB32_Premultiplied);
    image.fill(m_palette.canvas);
    m_dirtyRect = image.rect();
    QPainter p(&image);
    drawBackings(p, image.width());
    drawFixed(p);
    return image;
}

void PianoRollWidget::drawBacking(QPainter& p, const QRect& band, const BackingBand& backing, float scale, const QRect& fader) {
    p.save();
    const QRect wave(kKeyWidth, band.top(), band.width() - kKeyWidth, band.height());
    p.setClipRect(wave.intersected(m_dirtyRect));
    p.fillRect(wave, m_palette.laneBack);
    const double middle = band.top() + band.height() / 2.0;
    const double half = band.height() / 2.0 - 3.0;
    QColor color = look().accent;
    color.setAlphaF(backing.muted ? 0.28f : 0.85f);
    if (backing.audio) {
        const double offsetSec = backing.offsetMs / 1000.0;
        const int from = std::max(wave.left(), m_dirtyRect.left()), to = std::min(wave.right(), m_dirtyRect.right());
        double start = (backingSecOfX(from) - offsetSec) * audio::BackingAudio::kRate;
        for (int x = from; x <= to; ++x) {
            const double end = (backingSecOfX(x + 1) - offsetSec) * audio::BackingAudio::kRate;
            float low = 0.0f, high = 0.0f;
            backing.audio->range(start, end, low, high);
            start = end;
            if (low == 0.0f && high == 0.0f) continue;
            const double top = middle - std::min(1.0, static_cast<double>(high * scale)) * half;
            const double bottom = middle - std::max(-1.0, static_cast<double>(low * scale)) * half;
            p.fillRect(QRectF(x, top, 1.0, std::max(1.0, bottom - top)), color);
        }
    }
    p.setClipRect(band);
    p.fillRect(wave.left(), band.bottom(), wave.width(), 1, m_palette.laneLine);
    // The left column has its volume.
    p.fillRect(0, band.top(), kKeyWidth, band.height(), m_palette.panel);
    p.fillRect(0, band.bottom(), kKeyWidth, 1, m_palette.laneLine);
    const bool tall = band.height() >= 40;
    p.setFont(uiFont(tall ? 11 : 9.5));
    p.setPen(m_palette.text);
    p.setOpacity(backing.muted || !backing.audio ? 0.45 : 1.0);
    const QRect words(8, band.top() + (tall ? 5 : 0), kKeyWidth - 12, fader.top() - band.top() - (tall ? 9 : 0));
    p.drawText(words, Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("\u266A %1 dB").arg(std::lround(backing.gainDb)));
    const double part = std::clamp((backing.gainDb - core::kMinBackingGainDb) / (core::kMaxBackingGainDb - core::kMinBackingGainDb), 0.0, 1.0);
    const int knobX = fader.left() + static_cast<int>(std::lround(part * fader.width()));
    p.fillRect(fader, m_palette.laneLine);
    p.fillRect(QRect(fader.left(), fader.top(), knobX - fader.left(), fader.height()), look().accent);
    if (tall) {
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(look().accent);
        p.drawEllipse(QPointF(knobX, fader.top() + 1.5), 4.5, 4.5);
    }
    p.restore();
}

void PianoRollWidget::drawBackingName(QPainter& p, const QRect& band, const BackingBand& backing) {
    p.save();
    p.setClipRect(band.adjusted(kKeyWidth, 0, 0, 0));
    if (backing.audio) { // the name, whole, over the start of the wave
        p.setFont(uiFont(10, true));
        const QString text = p.fontMetrics().elidedText(QFileInfo(QString::fromStdString(backing.path)).completeBaseName(), Qt::ElideMiddle,
                                                        band.width() - kKeyWidth - 24);
        const int h = std::min(band.height() - 2, p.fontMetrics().height() + 2);
        const QRect plate(kKeyWidth + 4, band.top() + (band.height() >= 40 ? 3 : (band.height() - h) / 2), p.fontMetrics().horizontalAdvance(text) + 12, h);
        QColor back = m_palette.panel;
        back.setAlphaF(0.86f);
        p.setPen(Qt::NoPen);
        p.setBrush(back);
        p.setRenderHint(QPainter::Antialiasing);
        p.drawRoundedRect(plate, 4, 4);
        p.setRenderHint(QPainter::Antialiasing, false);
        p.setPen(m_palette.text);
        p.drawText(plate, Qt::AlignCenter, text);
    } else if (!backing.status.isEmpty()) {
        p.setFont(uiFont(10));
        p.setPen(m_palette.text);
        p.drawText(band.adjusted(kKeyWidth + 10, 0, -10, 0), Qt::AlignLeft | Qt::AlignVCenter, backing.status);
    }
    p.restore();
}

/// What stays in place over what moves with the notes.
void PianoRollWidget::drawFixed(QPainter& p) {
    const int h = backingBandHeight();
    for (size_t b = 0; b < m_backings.size(); ++b) drawBackingName(p, QRect(0, kRulerHeight + static_cast<int>(b) * h, viewportWidth(), h), m_backings[b]);
    // The handle at the top of each lane.
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(Qt::NoPen);
    p.setBrush(look().edge);
    for (int i = 0; i < static_cast<int>(m_lanes.size()); ++i) {
        const QRect r = laneRect(i);
        p.drawRoundedRect(QRectF(r.center().x() - 18, r.top() - 2, 36, 4), 2, 2);
    }
    p.restore();
}

void PianoRollWidget::drawRuler(QPainter& p, const QRect& area) {
    p.save();
    p.setClipRect(area);
    // Its own colour and a line under it: a strip to click, apart from the grid and the layers above.
    p.fillRect(area, mix(look().accent, m_palette.rulerBack, look().dark ? 0.28 : 0.18));
    p.fillRect(area.left(), area.top(), area.width(), 1, look().accent);
    p.fillRect(area.left(), area.bottom() - 1, area.width(), 2, look().accent);
    p.setFont(uiFont(12, true));
    constexpr int kBeat = core::kTicksPerBeat;
    const int endTick = xToTick(area.right()) + kBeat;
    for (int tick = std::max(0, xToTick(area.left()) / kBeat - 4) * kBeat; tick <= endTick; tick += kBeat) {
        const int x = tickToX(tick);
        const bool isBar = tick % (kBeat * 4) == 0;
        QColor mark = m_palette.text;
        mark.setAlphaF(isBar ? 0.8f : 0.4f);
        p.fillRect(x, isBar ? 0 : area.height() - 9, 1, area.height(), mark);
        if (!isBar) continue;
        p.setPen(m_palette.text);
        p.drawText(QPointF(x + 5, 18), QString::number(tick / (kBeat * 4)));
    }
    // Where the tempo changes, its new value, after the bar number when both fall on the same spot.
    p.setFont(uiFont(10, true));
    p.setPen(m_palette.tempoChange);
    for (const auto& [at, bpm] : m_tempo.changes()) {
        const int tick = static_cast<int>(std::lround(at));
        const int x = tickToX(tick);
        if (x > area.right() || x + 60 < area.left()) continue;
        const int past = tick % (kBeat * 4) == 0 ? p.fontMetrics().horizontalAdvance(QString::number(tick / (kBeat * 4))) + 10 : 0;
        p.fillRect(x, 0, 2, area.height(), m_palette.tempoChange);
        p.drawText(QPointF(x + 5 + past, 18), QString::number(bpm, 'g', 5));
    }
    if (m_loopTo > m_loopFrom) {
        const int left = tickToX(m_loopFrom), right = tickToX(m_loopTo);
        QColor ink = m_loopOn ? m_palette.text : m_palette.beatLine; // the accent is the strip itself
        p.fillRect(left, area.bottom() - 4, right - left, 5, ink);
        p.fillRect(left, area.top(), 2, area.height(), ink);
        p.fillRect(right - 2, area.top(), 2, area.height(), ink);
        ink.setAlphaF(0.18f);
        p.fillRect(left, area.top(), right - left, area.height(), ink);
    }
    p.restore();
}

void PianoRollWidget::drawKeyboard(QPainter& p, const QRect& area) {
    p.save();
    p.setClipRect(area);
    p.fillRect(area, m_palette.whiteKey);
    p.setFont(uiFont(std::min(11, std::max(7, m_rowHeight - 2))));
    const QColor line = mix(m_palette.blackKey, m_palette.whiteKey, 0.26);
    for (int note = kMinNote; note <= kMaxNote; ++note) {
        const int y = noteToY(note);
        if (y + m_rowHeight < area.top() || y > area.bottom()) continue;
        p.fillRect(0, y, kKeyWidth - 1, m_rowHeight, isBlackKey(note) ? m_palette.blackKey : m_palette.whiteKey);
        p.fillRect(0, y + m_rowHeight - 1, kKeyWidth - 1, 1, line);
        // Every key says its name (C4, C#4, D4...); the Cs stand out, the others are quieter, and
        // when the rows are too thin to read only the Cs are written.
        const bool c = note % 12 == 0;
        if (c || m_rowHeight >= 10) {
            const bool black = isBlackKey(note);
            QColor ink = black ? m_palette.whiteKey : m_palette.text;
            if (!c) ink.setAlphaF(black ? 0.75f : 0.55f);
            p.setPen(ink);
            QFont f = p.font();
            f.setBold(c);
            p.setFont(f);
            p.drawText(QRect(0, y, kKeyWidth - 6, m_rowHeight - 1), Qt::AlignVCenter | Qt::AlignRight, noteName(note));
        }
    }
    p.restore();
}

QRect PianoRollWidget::portraitTarget(const QRect& area, const QSize& logical) const {
    return {area.right() - logical.width() + 1, area.bottom() - logical.height() + 1, logical.width(), logical.height()};
}

QRect PianoRollWidget::portraitRect(const QRect& area) const {
    if (m_portrait.isNull() || m_portraitOpacity <= 0.0 || m_portraitScaled.isNull() || area.width() < 80 || area.height() < 60) return {};
    return portraitTarget(area, m_portraitScaled.deviceIndependentSize().toSize()).intersected(area);
}

QPixmap PianoRollWidget::portraitOnScreen() const {
    const qreal dpr = devicePixelRatioF();
    const double e = m_portraitProgress;
    const QSizeF old = m_portraitOld.isNull() ? QSizeF() : m_portraitOld.deviceIndependentSize();
    const QSizeF next = m_portraitScaled.isNull() ? QSizeF() : m_portraitScaled.deviceIndependentSize();
    const QSizeF both = old.expandedTo(next);
    if (both.isEmpty()) return {};
    QPixmap out((both * dpr).toSize());
    out.setDevicePixelRatio(dpr);
    out.fill(Qt::transparent);
    QPainter p(&out);
    p.setOpacity(m_portraitOldOpacity * (1.0 - e));
    if (!m_portraitOld.isNull()) p.drawPixmap(QPointF(both.width() - old.width(), both.height() - old.height()), m_portraitOld);
    p.setOpacity(m_portraitOpacity * e);
    if (!m_portraitScaled.isNull()) p.drawPixmap(QPointF(both.width() - next.width(), both.height() - next.height()), m_portraitScaled);
    return out;
}

void PianoRollWidget::drawPortrait(QPainter& p, const QRect& area) {
    if (area.width() < 80 || area.height() < 60) return;
    const qreal dpr = devicePixelRatioF();
    const double e = m_portraitProgress;
    const PortraitTransition how = e < 1.0 ? m_portraitTransition : PortraitTransition::None;
    p.save();
    p.setClipRect(area);

    // The one leaving.
    if (e < 1.0 && !m_portraitOld.isNull()) {
        const QRect target = portraitTarget(area, m_portraitOld.deviceIndependentSize().toSize());
        p.save();
        if (how == PortraitTransition::Wipe) { // only above the line the new one has reached
            const int line = area.bottom() - static_cast<int>(e * std::min(area.height(), target.height()));
            p.setClipRect(QRect(area.left(), area.top(), area.width(), line - area.top()), Qt::IntersectClip);
            p.setOpacity(m_portraitOldOpacity);
        } else {
            p.setOpacity(m_portraitOldOpacity * (1.0 - e));
        }
        p.drawPixmap(target.topLeft(), m_portraitOld);
        p.restore();
    }

    if (!m_portrait.isNull() && m_portraitOpacity > 0.0) {
        // At its own size, smaller when the grid is: never taller than the grid nor wider than half of it.
        const QSizeF natural = QSizeF(m_portrait.size()) / m_portrait.devicePixelRatio();
        const double scale = std::min({1.0, area.height() / natural.height(), area.width() * 0.5 / natural.width()});
        const QSize logical(std::max(1, static_cast<int>(natural.width() * scale)), std::max(1, static_cast<int>(natural.height() * scale)));
        // Scaled once per size, so that a repaint only copies it.
        if (m_portraitScaled.isNull() || m_portraitScaled.size() != logical * dpr) {
            m_portraitScaled = m_portrait.scaled(logical * dpr, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            m_portraitScaled.setDevicePixelRatio(dpr);
        }
        QRect target = portraitTarget(area, logical);
        double opacity = m_portraitOpacity;
        if (how == PortraitTransition::Slide) target.translate(static_cast<int>((1.0 - e) * target.width()), 0);
        if (how == PortraitTransition::Zoom) target = portraitTarget(area, logical * (0.88 + 0.12 * e));
        if (how == PortraitTransition::Wipe) { // revealed from the bottom up
            const int shown = static_cast<int>(e * target.height());
            p.setClipRect(QRect(target.left(), target.bottom() - shown + 1, target.width(), shown), Qt::IntersectClip);
        } else if (how != PortraitTransition::None) {
            opacity *= e;
        }
        if (target.intersects(m_dirtyRect)) {
            p.setOpacity(opacity);
            p.setRenderHint(QPainter::SmoothPixmapTransform, how == PortraitTransition::Zoom);
            p.drawPixmap(target, m_portraitScaled);
        }
    }
    p.restore();
}

void PianoRollWidget::drawGrid(QPainter& p, const QRect& area) {
    p.save();
    p.setClipRect(area);

    for (int note = kMinNote; note <= kMaxNote; ++note) {
        const int y = noteToY(note);
        if (y + m_rowHeight < area.top() || y > area.bottom()) continue;

        const QColor bg = isBlackKey(note) ? m_palette.rowBlack : m_palette.rowWhite;
        p.fillRect(area.left(), y, area.width(), m_rowHeight, bg);

        p.fillRect(area.left(), y + m_rowHeight - 1, area.width(), 1, m_palette.rowDivider);
    }

    const int startTick = std::max(0, xToTick(area.left()));
    const int endTick = xToTick(area.right()) + core::kTicksPerBeat;
    const int step = std::max(30, m_snapTicks <= 1 ? 120 : m_snapTicks);
    const int firstTick = (startTick / step) * step;

    for (int tick = firstTick; tick <= endTick; tick += step) {
        const int x = tickToX(tick);
        if (x < area.left() || x > area.right()) continue;

        const bool isBar = (tick % (core::kTicksPerBeat * 4)) == 0;
        const bool isBeat = (tick % core::kTicksPerBeat) == 0;

        p.fillRect(x, area.top(), 1, area.height(), isBar ? m_palette.barLine : isBeat ? m_palette.beatLine : m_palette.rowDivider);
    }

    p.restore();
}

void PianoRollWidget::drawNotes(QPainter& p, const QRect& area) {
    p.save();
    p.setClipRect(area);
    // Draw ghost notes from other visible arrangement layers first
    for (const auto& track : m_ghostTracks) {
        const double gOp = std::clamp(track.opacity, 0.1, 1.0);
        const QColor base = track.color.isValid() ? track.color : QColor(150, 160, 175);
        QColor gFill = base.lighter(150);
        gFill.setAlpha(static_cast<int>(std::round(95.0 * gOp)));
        QColor gBorder = base;
        gBorder.setAlpha(static_cast<int>(std::round(200.0 * gOp)));
        for (const auto& gn : track.notes) {
            const QRect r = noteRect(gn);
            if (!r.intersects(area)) continue;
            p.setBrush(gFill);
            p.setPen(hair(gBorder, Qt::DashLine));
            p.drawRect(r.adjusted(0, 0, -1, -1));
        }
    }

    const double activeOp = std::clamp(m_activeTrackOpacity, 0.1, 1.0);
    for (const auto& note : m_notes) {
        const QRect r = noteRect(note);
        if (!r.intersects(area)) continue;

        const double x1 = tickToX(note.startTick), x2 = tickToX(note.startTick + note.lengthTicks);
        const double w = x2 - x1;
        const bool selected = (m_selectedIds.count(note.id) > 0 || note.id == m_selectedNoteId);
        const bool sounding = isSounding(note);
        const bool rest = note.lyric == "R" || note.lyric == "r";
        const bool hoverBalloon = m_dragMode == DragMode::None && m_inlineEditNoteId < 0 &&
                                  note.id == m_hoverNoteId && !rest && w < kLodNearPx &&
                                  m_selectedJunction != note.id;
        const QColor base = sounding ? palette().color(QPalette::Highlight)
                                     : hoverBalloon ? m_palette.noteSel : noteBaseColor(note, selected);
        QColor fill = (w < kLodMediumPx && !hoverBalloon) ? base : noteFill(base, sounding);
        fill.setAlphaF(static_cast<float>(activeOp));
        QColor border = base;
        border.setAlphaF(static_cast<float>(activeOp));
        if (m_solidNotes && !hoverBalloon) {
            fill = base;
            border = m_palette.dark ? base.lighter(140) : base.darker(140);
        }
        p.setBrush(fill);
        p.setPen(QPen(border, hoverBalloon ? 1.6 : 1.0));
        p.setRenderHint(QPainter::Antialiasing, true);
        p.drawRect(QRectF(x1 + 0.5, noteToY(note.noteNum) + 0.5, std::max(2.0, w - 1), m_rowHeight - 1));
        if (!note.phonemizer.empty() && w >= 8.0 && m_rowHeight >= 6) {
            // A note with its own phonemizer: a small fold in its top right corner, in a color of its
            // own for each phonemizer (grey for the built-in one). The tooltip says which.
            const double s = std::min({7.0, m_rowHeight * 0.55, w * 0.4});
            const double right = x1 + std::max(2.0, w - 1) + 0.5, top = noteToY(note.noteNum) + 0.5;
            QColor mark = note.phonemizer == core::kAutomaticPhonemizer
                              ? QColor(150, 155, 165)
                              : QColor::fromHsv(static_cast<int>(qHash(QString::fromStdString(note.phonemizer)) % 360), 150, 235);
            mark.setAlphaF(static_cast<float>(0.9 * activeOp));
            p.setPen(Qt::NoPen);
            p.setBrush(mark);
            p.drawPolygon(QPolygonF({QPointF(right - s, top), QPointF(right, top), QPointF(right, top + s)}));
        }
    }

    p.restore();
}

void PianoRollWidget::drawEnvelopeLines(QPainter& p, const QRect& area) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setBrush(Qt::NoBrush);
    for (const EnvelopeLine& line : m_envelopeLines) {
        const core::Note* note = noteById(line.noteId);
        if (!note || line.points.empty() || noteWidthPx(*note) < kLodNearPx) continue;
        const double x1 = tickToXF(note->startTick + line.fromTick), x2 = tickToXF(note->startTick + line.toTick);
        const double top = noteToY(note->noteNum) + 0.5, height = m_rowHeight - 1.0;
        if (x2 < area.left() || x1 > area.right() || top > area.bottom() || top + height < area.top()) continue;
        QPolygonF shape;
        for (const QPointF& pt : line.points) {
            shape << QPointF(tickToXF(note->startTick + pt.x()), top + height * (1.0 - std::clamp(pt.y(), 0.0, 1.0)));
        }
        const QColor base = noteBaseColor(*note, m_selectedIds.count(note->id) > 0 || note->id == m_selectedNoteId);
        p.setClipRect(QRectF(x1 - 1.0, top - 1.0, x2 - x1 + 2.0, height + 2.0).intersected(QRectF(area)));
        p.setPen(QPen(m_palette.dark ? base.lighter(135) : base.darker(125), 1.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPolyline(shape);
    }
    p.restore();
}

void PianoRollWidget::drawGhosts(QPainter& p, const QRect& area) {
    if (!m_showAliases) return;
    p.save();
    p.setClipRect(area);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setFont(uiFont(9.5, false));
    // Quieter than a note, but readable on both kinds of row: the theme's edge color alone vanished on
    // dark themes. Text at 4.5:1, the dashed outline at 3:1.
    const auto readableOnRows = [this](QColor c, double ratio) {
        uint32_t rgb = c.rgb() & 0xFFFFFF;
        for (int pass = 0; pass < 2; ++pass) {
            for (const QColor& row : {m_palette.rowWhite, m_palette.rowBlack}) rgb = core::readableOn(rgb, row.rgb() & 0xFFFFFF, ratio);
        }
        return QColor::fromRgb(rgb);
    };
    const QColor soft = QColor::fromRgb(core::blend(m_palette.text.rgb() & 0xFFFFFF, m_palette.rowWhite.rgb() & 0xFFFFFF, 0.35));
    const QColor ghostInk = readableOnRows(soft, 4.5), ghostEdge = readableOnRows(soft, 3.0);
    for (const Ghost& g : m_ghosts) {
        const core::Note* note = noteById(g.noteId);
        if (!note || noteWidthPx(*note) < kLodNearPx) continue;
        const double x1 = tickToXF(note->startTick + g.fromTick), x2 = tickToXF(note->startTick + g.toTick);
        const double top = noteToY(note->noteNum) + m_rowHeight + 2.0, height = 12.0;
        if (x2 - x1 < 2.0 || x2 < area.left() || x1 > area.right() || top > area.bottom()) continue;
        const QColor edge = g.missing ? markColors(m_palette.dark).missing : ghostEdge;
        QColor fill = edge;
        fill.setAlphaF(m_palette.dark ? 0.2f : 0.14f);
        p.setPen(dashedPen(edge, 1.0, 3, 2));
        p.setBrush(fill);
        p.drawRect(QRectF(x1, top, x2 - x1, height));
        const double w = p.fontMetrics().horizontalAdvance(g.label);
        if (w + 6 < x2 - x1) {
            p.setPen(g.missing ? edge : ghostInk);
            p.drawText(QPointF(x1 + 3, top + 9.0), g.label);
        }
    }
    p.restore();
}

void PianoRollWidget::drawNoteLabels(QPainter& p, const QRect& area) {
    p.save();
    p.setClipRect(area);
    // Building a label's outline is the costly part: skip the notes the repaint does not touch.
    const QRect visible = area.intersected(m_dirtyRect);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QFont lyricFont = uiFont(std::clamp(m_rowHeight - 3, 7, 13), true);
    const QFont mediumFont = uiFont(std::clamp(m_rowHeight - 4, 7, 12), true);
    for (const auto& note : m_notes) {
        const double x = tickToX(note.startTick), width = tickToX(note.startTick + note.lengthTicks) - x;
        const double top = noteToY(note.noteNum);
        if (width < kLodMediumPx) continue;
        if (x + width < visible.left() || x > visible.right() || top + m_rowHeight + 50 < visible.top() || top > visible.bottom()) continue;
        const bool selected = m_selectedIds.count(note.id) > 0 || note.id == m_selectedNoteId;
        const bool sounding = isSounding(note);
        const bool near = width >= kLodNearPx;
        const bool rest = note.lyric == "R" || note.lyric == "r";
        const bool hoverBalloon = m_dragMode == DragMode::None && m_inlineEditNoteId < 0 &&
                                  note.id == m_hoverNoteId && !rest && !near &&
                                  m_selectedJunction != note.id;

        // The lyric sits on the pitch line, with a halo of the note's color around it.
        const QString lyric = QString::fromStdString(note.lyric);
        const QFont& font = near ? lyricFont : mediumFont;
        p.setFont(font);
        const QFontMetricsF metrics(font);
        const QString elided = metrics.elidedText(lyric, Qt::ElideRight, std::max(8.0, near ? width - 15.0 : width - 4.0));
        const double textX = near ? x + 13.0 : x + std::max(2.0, (width - metrics.horizontalAdvance(elided)) / 2.0);
        QPainterPath text;
        text.addText(QPointF(textX, top + (m_rowHeight + metrics.capHeight()) / 2.0), font, elided);
        const QColor base = sounding ? palette().color(QPalette::Highlight)
                                     : hoverBalloon ? m_palette.noteSel : noteBaseColor(note, selected);
        p.strokePath(text, QPen((m_solidNotes && !hoverBalloon) ? base : noteFill(base, sounding), 5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        const QColor ink = hoverBalloon ? m_palette.noteTextSel : noteTextColor(note, selected);
        // The Japanese fallback font has no semibold of its own: a thin outline gives it the weight.
        p.strokePath(text, QPen(ink, 0.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.fillPath(text, ink);

        // oto.ini entries that sing it, under its waveform (Near zoom only)
        const NoteAlias* alias = (near && m_showAliases) ? noteAlias(note.id) : nullptr;
        if (!alias || alias->label.isEmpty()) continue;
        const bool waves = m_showWaves && !rest;
        p.setFont(uiFont(11.5, alias->missing));
        p.setPen(alias->missing ? markColors(m_palette.dark).missing : m_palette.text);
        p.drawText(QPointF(x + 3, top + m_rowHeight + (waves ? 48 : 13)),
                   p.fontMetrics().elidedText(alias->label, Qt::ElideRight, static_cast<int>(width) - 3));
    }
    p.restore();
}

void PianoRollWidget::drawPitchCurves(QPainter& p, const QRect& area) {
    if (m_notes.empty()) return;
    if (m_pixelsPerBeat < 36.0 && m_tool != EditTool::DrawPitch) return;

    auto byStart = [](const core::Note& a, const core::Note& b) {
        return a.startTick < b.startTick;
    };
    std::vector<core::Note> sortedFallback;
    const std::vector<core::Note>* sortedPtr = &m_notes;
    if (!std::is_sorted(m_notes.begin(), m_notes.end(), byStart)) {
        sortedFallback = m_notes;
        std::stable_sort(sortedFallback.begin(), sortedFallback.end(), byStart);
        sortedPtr = &sortedFallback;
    }
    const std::vector<core::Note>& sorted = *sortedPtr;

    p.save();
    p.setClipRect(area);
    p.setRenderHint(QPainter::Antialiasing, true);


    for (size_t idx = 0; idx < sorted.size(); ++idx) {
        const auto& note = sorted[idx];
        if (note.lyric == "R" || note.lyric == "r") continue;

        // Draw the span where this note owns the pitch: from its takeover (before the note start)
        // to the next note's, where that note's curve goes on from the same point.
        double minMs = 0.0;
        double maxMs = 0.0;
        core::pitchSpanMs(sorted, idx, m_tempo, m_mode2, minMs, maxMs);
        auto xAtMs = [&](double ms) {
            return tickToXF(tickAfterMs(note.startTick, ms));
        };
        const double xStart = xAtMs(minMs);
        const double xEnd = xAtMs(maxMs);
        if (xEnd < area.left() || xStart > area.right()) continue;

        const double step = 1.0 / std::max(1.0, devicePixelRatioF());
        const double clampedStart = firstSample(xStart, area.left(), step);
        const double clampedEnd = std::min<double>(area.right(), xEnd);
        if (clampedEnd <= clampedStart) continue;

        // Same curve the synth renders: bends and portamento plus the note's own vibrato.
        auto pitchAt = [&](double timeSec) {
            return core::evaluatePitchAtTime(sorted, idx, timeSec, m_tempo, m_mode2) +
                   core::vibratoCentsAtTime(note, timeSec, m_tempo) / 100.0;
        };
        // One sample per device pixel with fractional coordinates: rounding to whole ticks and
        // pixels every 3 px drew steep bends as visible stairs.
        const double pxPerTick = m_pixelsPerBeat / static_cast<double>(core::kTicksPerBeat);
        auto pointAt = [&](double x) {
            const double tick = (x - kKeyWidth + m_scrollX) / pxPerTick;
            const double timeSec = m_tempo.secondsAt(tick);
            return QPointF(x, pitchToYF(pitchAt(timeSec)));
        };
        QPainterPath path(pointAt(clampedStart));
        for (double x = clampedStart + step; x < clampedEnd; x += step) path.lineTo(pointAt(x));
        path.lineTo(pointAt(clampedEnd));
        p.setBrush(Qt::NoBrush);
        const bool noteSelected = m_selectedIds.count(note.id) > 0 || note.id == m_selectedNoteId;
        const double curveWidth = m_pixelsPerBeat < 120.0 ? 1.15 : 1.6;
        p.setPen(QPen(noteSelected ? m_palette.pitchSel : m_palette.pitch, curveWidth,
                      Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin)); // COLOR_PTCH_*
        p.drawPath(path);

        // Draw Mode2 draggable control points (Near zoom, or when selected)
        if (m_mode2 && m_showPitchPoints && !note.pitchPoints.empty() &&
            (noteSelected || noteWidthPx(note) >= kLodNearPx)) {
            auto drawDot = [&](int tick, double pitchVal, bool isStart) {
                const QPointF c(tickToX(tick), pitchToYF(pitchVal));
                p.setBrush(isStart ? QColor(255, 236, 160) : QColor(255, 255, 255));
                p.setPen(QPen(QColor(190, 90, 60), 1.0));
                p.drawEllipse(c, 3.0, 3.0);
            };

            const int pbsTick = static_cast<int>(std::round(tickAfterMs(note.startTick, note.pbsTimeMs)));
            drawDot(pbsTick, note.noteNum + note.pbsPitchSemis, true);

            double curMs = note.pbsTimeMs;
            for (const auto& pt : note.pitchPoints) {
                curMs += pt.widthMs;
                const int ptTick = static_cast<int>(std::round(tickAfterMs(note.startTick, curMs)));
                drawDot(ptTick, note.noteNum + pt.pitchOffsetSemis, false);
            }
        }
    }

    p.restore();
}

void PianoRollWidget::drawVibratoBox(QPainter& p, const QRect& area) {
    // In the pitch screen, the vibrato of the selected note is a dashed box over its tail, with
    // handles and its depth and period, as in the mockup.
    if (!m_pitchScreen || m_selectedNoteId < 0) return;
    const core::Note* note = nullptr;
    for (const auto& n : m_notes) {
        if (n.id == m_selectedNoteId) note = &n;
    }
    if (!note || !note->vibratoCurve.empty() || note->vibratoLengthPct <= 0.0) return;

    const double tailTicks = note->lengthTicks * std::clamp(note->vibratoLengthPct, 0.0, 100.0) / 100.0;
    const int x1 = tickToX(static_cast<int>(std::lround(note->startTick + note->lengthTicks - tailTicks)));
    const int x2 = tickToX(note->startTick + note->lengthTicks);
    if (x2 < area.left() || x1 > area.right()) return;
    const double center = pitchToYF(note->noteNum);
    const double half = std::abs(center - pitchToYF(note->noteNum + note->vibratoDepthCents / 100.0));
    const QRectF box(x1, center - half, std::max(1, x2 - x1), std::max(2.0 * half, 2.0));
    const QColor accent(176, 40, 150);

    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(accent, 1.0, Qt::DashLine));
    p.setBrush(QColor(accent.red(), accent.green(), accent.blue(), 36));
    p.drawRect(box);
    // Handles: the three at the top and the one at the bottom middle.
    p.setPen(QPen(accent, 1.0));
    p.setBrush(m_palette.panel);
    const QPointF top[] = {box.topLeft(), QPointF(box.center().x(), box.top()), box.topRight(), QPointF(box.center().x(), box.bottom())};
    for (const QPointF& h : top) p.drawRect(QRectF(h.x() - 3.5, h.y() - 3.5, 7, 7));

    p.setFont(uiFont(12, true));
    p.setPen(accent);
    const QString label = T("%1 ct, %2 ms").arg(QString::number(note->vibratoDepthCents, 'f', 0)).arg(QString::number(note->vibratoPeriodMs, 'f', 0));
    const int w = QFontMetrics(p.font()).horizontalAdvance(label);
    p.drawText(QPointF(box.center().x() - w / 2.0, box.top() - 8), label);
    p.restore();
}

void PianoRollWidget::drawPitchLegend(QPainter& p, const QRect& area) {
    if (!m_pitchScreen) return;
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setFont(uiFont(12));
    const QString label = T("Your curve");
    const QRectF box(area.left() + 12, area.top() + 12, 14 + 34 + 8 + QFontMetrics(p.font()).horizontalAdvance(label) + 14, 30);
    p.setPen(QPen(m_palette.laneLine, 1.0));
    p.setBrush(m_palette.panel);
    p.drawRoundedRect(box, 6, 6);
    p.setPen(QPen(QColor(220, 60, 50), 2.0));
    p.drawLine(QPointF(box.left() + 14, box.center().y()), QPointF(box.left() + 42, box.center().y()));
    p.setPen(m_palette.text);
    p.drawText(QPointF(box.left() + 50, box.center().y() + 4), label);
    p.restore();
}

/// A length as a note value ("1/4", "1/8.", "1/4T", "3 × 1/1"), or empty when it is none of them.
QString noteValueName(int ticks) {
    static constexpr std::pair<int, const char*> kValues[] = {
        {1920, "1/1"}, {1440, "1/2."}, {960, "1/2"}, {720, "1/4."}, {640, "1/2T"}, {480, "1/4"}, {360, "1/8."}, {320, "1/4T"},
        {240, "1/8"}, {180, "1/16."}, {160, "1/8T"}, {120, "1/16"}, {90, "1/32."}, {80, "1/16T"}, {60, "1/32"}, {40, "1/32T"}, {30, "1/64"}};
    for (const auto& [t, name] : kValues) {
        if (ticks == t) return QString::fromLatin1(name);
    }
    if (ticks > 1920 && ticks % 1920 == 0) return QStringLiteral("%1 × 1/1").arg(ticks / 1920);
    return {};
}

void PianoRollWidget::drawNoteDragBalloon(QPainter& p, const QRect& area) {
    // While a note is drawn, moved or resized: its length, so the Note tab need not be open to see it.
    const bool moving = m_dragMode == DragMode::Move;
    if (!moving && m_dragMode != DragMode::ResizeLeft && m_dragMode != DragMode::ResizeRight && m_dragMode != DragMode::DrawNewNote) return;
    const core::Note* note = findNoteById(m_dragNoteId);
    if (!note) return;
    const int end = note->startTick + note->lengthTicks;
    const QString value = noteValueName(note->lengthTicks);
    const QString lengthText = value.isEmpty() ? T("%1 ticks").arg(note->lengthTicks)
                                               : QStringLiteral("%1 · %2").arg(value, T("%1 ticks").arg(note->lengthTicks));
    // Bars of four beats counted from 0, as the ruler numbers them; beats from 1.
    const int bar = note->startTick / (core::kTicksPerBeat * 4);
    const int beat = note->startTick % (core::kTicksPerBeat * 4) / core::kTicksPerBeat + 1;
    const int rest = note->startTick % core::kTicksPerBeat;
    const QString place = rest ? QStringLiteral("%1.%2.%3").arg(bar).arg(beat).arg(rest) : QStringLiteral("%1.%2").arg(bar).arg(beat);
    const QString ms = QStringLiteral("%1 ms").arg(QString::number(spanMs(note->startTick, end), 'f', 0));
    const QString detailText = moving ? QStringLiteral("%1 · %2 · %3").arg(noteName(note->noteNum), T("bar %1").arg(place), ms) : ms;

    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    const QFont bold = uiFont(12, true), plain = uiFont(12);
    const int w = std::max(QFontMetrics(bold).horizontalAdvance(lengthText), QFontMetrics(plain).horizontalAdvance(detailText)) + 24;
    // Above the edge being dragged (the end, or the start for the left edge), kept inside the grid.
    const int anchorX = m_dragMode == DragMode::ResizeLeft ? tickToX(note->startTick) : tickToX(end);
    const int top = noteToY(note->noteNum);
    QRectF box(anchorX + 8, top - 50, w, 44);
    if (box.right() > area.right() - 4) box.moveRight(anchorX - 8);
    if (box.left() < area.left() + 4) box.moveLeft(area.left() + 4);
    if (box.top() < area.top() + 4) box.moveTop(top + m_rowHeight + 6);
    p.setPen(QPen(m_palette.laneLine, 1.0));
    p.setBrush(m_palette.panel);
    p.drawRoundedRect(box, 6, 6);
    p.setPen(m_palette.text);
    p.setFont(bold);
    p.drawText(QPointF(box.left() + 12, box.top() + 18), lengthText);
    p.setFont(plain);
    p.drawText(QPointF(box.left() + 12, box.top() + 36), detailText);
    p.restore();
}

void PianoRollWidget::drawPointBalloon(QPainter& p, const QRect& area) {
    // While a Mode2 point is dragged: a balloon with its time and pitch, as in the pitch screen.
    // The point being dragged, else the one under the pointer.
    int noteId = -1, pointIdx = -1;
    if (m_dragMode == DragMode::PitchPoint && m_dragPointIdx >= 0) {
        noteId = m_dragNoteId;
        pointIdx = m_dragPointIdx;
    } else if (m_hoverPitchIdx >= 0) {
        noteId = m_hoverPitchNoteId;
        pointIdx = m_hoverPitchIdx;
    } else {
        return;
    }
    const core::Note* note = nullptr;
    for (const auto& n : m_notes) {
        if (n.id == noteId) note = &n;
    }
    if (!note || pointIdx >= static_cast<int>(note->pitchPoints.size())) return;

    double curMs = note->pbsTimeMs;
    for (int i = 0; i <= pointIdx; ++i) curMs += note->pitchPoints[static_cast<size_t>(i)].widthMs;
    const auto& pt = note->pitchPoints[static_cast<size_t>(pointIdx)];
    const int tick = static_cast<int>(std::round(tickAfterMs(note->startTick, curMs)));
    const QPointF anchor(tickToX(tick), pitchToYF(note->noteNum + pt.pitchOffsetSemis));
    if (!area.contains(anchor.toPoint())) return;

    // Time from the note start, as the pitch screen of the mockup reads it.
    const QString timeText = QStringLiteral("%1 ms").arg(QString::number(curMs, 'f', 0));
    const int cents = static_cast<int>(std::lround(pt.pitchOffsetSemis * 100.0));
    const QString curve = pt.curveType == core::PitchCurveType::Linear ? T("linear") : pt.curveType == core::PitchCurveType::R ? QStringLiteral("R") : QStringLiteral("S");
    const QString pitchText = T("%1 ct, %2 curve").arg(QStringLiteral("%1%2").arg(cents > 0 ? "+" : "").arg(cents)).arg(curve);

    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setFont(uiFont(12, true));
    const int w = std::max(QFontMetrics(p.font()).horizontalAdvance(timeText), QFontMetrics(uiFont(12)).horizontalAdvance(pitchText)) + 24;
    const QRectF box(anchor.x() + 14, anchor.y() - 52, w, 44);
    p.setPen(QPen(m_palette.laneLine, 1.0));
    p.setBrush(m_palette.panel);
    p.drawLine(QPointF(anchor.x(), anchor.y()), QPointF(box.left(), box.bottom() - 8));
    p.drawRoundedRect(box, 6, 6);
    p.setPen(m_palette.text);
    p.drawText(QPointF(box.left() + 12, box.top() + 18), timeText);
    p.setFont(uiFont(12));
    p.drawText(QPointF(box.left() + 12, box.top() + 36), pitchText);
    p.restore();
}

void PianoRollWidget::drawEnvelopeLane(QPainter& p, const QRect& area) {
    const Ties ties = findTies();
    for (const auto& note : m_notes) {
        const int x1 = tickToX(note.startTick);
        const int x2 = tickToX(note.startTick + note.lengthTicks);
        if (x2 < area.left() || x1 > area.right()) continue;

        const double durSec = m_tempo.secondsBetween(note.startTick, note.lengthTicks);
        const core::Envelope envelope = ties.audible(note);
        QPainterPath envPath;
        bool first = true;
        for (int x = static_cast<int>(firstSample(x1, area.left(), 3.0)); x <= std::min(area.right(), x2); x += 3) {
            const double frac = static_cast<double>(x - x1) / std::max(1, x2 - x1);
            const double val = core::evaluateEnvelopeAtTime(envelope, frac * durSec, durSec);
            const int y = area.bottom() - 4 - static_cast<int>((val / 1.5) * (area.height() - 10));
            if (first) {
                envPath.moveTo(x, y);
                first = false;
            } else {
                envPath.lineTo(x, y);
            }
        }
        const bool selected = (m_selectedIds.count(note.id) > 0 || note.id == m_selectedNoteId);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(selected ? m_palette.waveSel : m_palette.laneValue, 2.0));
        p.drawPath(envPath);

        // Draggable envelope points (p1, p2, p5, p3, p4)
        if (x2 - x1 >= 24 && note.lyric != "R" && note.lyric != "r") {
            p.setPen(QPen(m_palette.laneValue, 1.0));
            for (int idx = 1; idx <= 5; ++idx) {
                if (ties.hidesPoint(note.id, idx)) continue;
                const QPointF hp = envelopeHandlePos(note, idx);
                const bool active = (m_dragMode == DragMode::EnvelopePoint && m_dragNoteId == note.id &&
                                     m_dragPointIdx == idx);
                p.setBrush(active ? m_palette.noteSel
                                  : (selected ? m_palette.laneValue : QColor(255, 255, 255)));
                p.drawRect(QRectF(hp.x() - 3, hp.y() - 3, 6, 6));
            }
        }
    }
}

void PianoRollWidget::drawPitchBendLane(QPainter& p, const QRect& area) {
    const int midY = area.top() + area.height() / 2;
    p.setRenderHint(QPainter::Antialiasing, true);

    std::vector<core::Note> sorted = m_notes;
    std::stable_sort(sorted.begin(), sorted.end(), [](const core::Note& a, const core::Note& b) {
        return a.startTick < b.startTick;
    });
    for (size_t idx = 0; idx < sorted.size(); ++idx) {
        const core::Note& note = sorted[idx];
        if (note.lyric == "R" || note.lyric == "r") continue;
        double minMs = 0.0, maxMs = 0.0;
        core::pitchSpanMs(sorted, idx, m_tempo, m_mode2, minMs, maxMs);
        auto bendAt = [&](double ms) { return core::effectiveBendCents(sorted, idx, ms, m_tempo, m_mode2); };
        // Nothing to show on a note without a bend, unless the previous one's carries into it.
        const bool carried = std::abs(bendAt(minMs)) > 0.05;
        if (note.pitchBend.empty() && !carried) continue;
        double from = minMs, to = maxMs;
        if (!carried) from = std::max(from, note.pbStartMs);
        if (!note.pitchBend.empty()) {
            to = std::min(to, std::max(note.pbStartMs + 5.0 * static_cast<double>(note.pitchBend.size() - 1),
                                       carried ? minMs + 200.0 : from));
        } else {
            to = std::min(to, minMs + 200.0); // the longest a carried bend lasts
        }
        auto xAt = [&](double ms) { return tickToXF(tickAfterMs(note.startTick, ms)); };
        if (to <= from || xAt(to) < area.left() || xAt(from) > area.right()) continue;

        auto pointAt = [&](double ms) {
            const double norm = std::clamp(bendAt(ms) / kPitchBendCentsPerHalfLane, -1.0, 1.0);
            return QPointF(xAt(ms), midY - norm * (area.height() * 0.44));
        };
        QPainterPath pbPath(pointAt(from));
        for (double ms = from + 5.0; ms < to; ms += 5.0) pbPath.lineTo(pointAt(ms));
        pbPath.lineTo(pointAt(to));

        QPainterPath fillPath = pbPath;
        fillPath.lineTo(xAt(to), midY);
        fillPath.lineTo(xAt(from), midY);
        fillPath.closeSubpath();
        p.fillPath(fillPath, laneFill(m_palette.pitch));
        p.setPen(QPen(m_palette.pitch, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(pbPath);
    }
}

void PianoRollWidget::drawVoiceLane(QPainter& p, const QRect& area) {
    const QFont font = uiFont(11);
    const QFont strong = uiFont(11, true);
    const QFontMetrics fm(font);
    const double lineH = fm.height();
    for (const auto& note : m_notes) {
        if (note.lyric == "R" || note.lyric == "r") continue;
        const double x1 = tickToX(note.startTick) + 2.0;
        const double x2 = std::max(x1 + 4.0, tickToX(note.startTick + note.lengthTicks) - 2.0);
        if (x2 < area.left() || x1 > area.right()) continue;
        const bool chosen = !note.voiceColor.empty() || note.toneNote >= 0;
        const bool selected = m_selectedIds.count(note.id) > 0;
        const QRectF box(x1, area.top() + 4.0, x2 - x1, area.height() - 8.0);
        p.setPen(selected ? QPen(look().accent, 1.4) : QPen(look().edge, 1.0));
        p.setBrush(chosen ? laneFill(m_palette.note) : QBrush(Qt::NoBrush));
        p.drawRoundedRect(box, 4, 4);
        // The voice color above, the tone below; what is automatic is dim.
        const QString color = note.voiceColor.empty() ? T("Default") : QString::fromStdString(note.voiceColor);
        QString tone = note.toneNote < 0 ? T("by pitch") : (m_toneLabel ? m_toneLabel(note) : QString());
        if (tone.isEmpty()) tone = noteName(note.toneNote);
        const double w = box.width() - 8.0;
        if (w < 12.0) continue;
        p.setFont(note.voiceColor.empty() ? font : strong);
        p.setPen(note.voiceColor.empty() ? look().dim : m_palette.laneText);
        double y = box.top() + 4.0 + fm.ascent();
        p.drawText(QPointF(box.left() + 4.0, y), QFontMetrics(p.font()).elidedText(color, Qt::ElideRight, static_cast<int>(w)));
        if (box.height() < lineH * 2 + 8) continue;
        y += lineH + 1.0;
        p.setFont(note.toneNote < 0 ? font : strong);
        p.setPen(note.toneNote < 0 ? look().dim : m_palette.laneText);
        p.drawText(QPointF(box.left() + 4.0, y), QFontMetrics(p.font()).elidedText(tone, Qt::ElideRight, static_cast<int>(w)));
    }
}

void PianoRollWidget::drawFlagLane(QPainter& p, const QRect& area) {
    const double zeroY = laneValueToY(std::max(0, m_flagMin), m_flagMin, m_flagMax);
    QPen dotted(look().edge, 1.0);
    dotted.setDashPattern({2, 3});
    p.setPen(dotted);
    // The dots move with the notes: five pixels from one to the next.
    p.drawLine(QPointF(area.left() - (area.left() + m_scrollX) % 5, zeroY), QPointF(area.right(), zeroY));
    p.setFont(uiFont(11));
    for (const auto& note : m_notes) {
        if (note.lyric == "R" || note.lyric == "r") continue;
        const double x1 = tickToX(note.startTick) + 4.0;
        const double x2 = std::max(x1 + 2.0, tickToX(note.startTick + note.lengthTicks) - 4.0);
        if (x2 < area.left() || x1 > area.right()) continue;
        const double value = core::getFlagValue(note.flags, m_flagKey, m_flagAbsent);
        if (const auto* curve = core::flagCurve(note, m_flagKey); curve && !curve->empty()) {
            // Drawn as a curve (Tainah's tension, nasality, growl): the line through the note.
            const double nx1 = tickToX(note.startTick), nx2 = tickToX(note.startTick + note.lengthTicks);
            const auto valueAt = [&](double ms) {
                const auto& pts = *curve;
                if (ms <= pts.front().offsetMs) return pts.front().value;
                if (ms >= pts.back().offsetMs) return pts.back().value;
                for (size_t i = 1; i < pts.size(); ++i) {
                    if (ms > pts[i].offsetMs) continue;
                    const double f = (ms - pts[i-1].offsetMs) / std::max(1e-6, pts[i].offsetMs - pts[i-1].offsetMs);
                    return pts[i-1].value + (pts[i].value - pts[i-1].value) * f;
                }
                return pts.back().value;
            };
            QPolygonF line, fill;
            const double begin = firstSample(nx1, area.left() - 2, 2.0);
            fill << QPointF(begin, zeroY);
            for (double x = begin; x <= std::min<double>(nx2, area.right() + 2) + 0.01; x += 2.0) {
                const double ms = spanMs(note.startTick, xToTickF(x));
                const QPointF pt(x, laneValueToY(valueAt(ms), m_flagMin, m_flagMax));
                line << pt;
                fill << pt;
            }
            if (line.size() < 2) continue;
            fill << QPointF(line.back().x(), zeroY);
            p.save();
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setPen(Qt::NoPen);
            p.setBrush(laneFill(m_palette.note));
            p.drawPolygon(fill);
            p.setPen(QPen(m_palette.laneValue, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.setBrush(Qt::NoBrush);
            p.drawPolyline(line);
            p.restore();
            continue;
        }
        const double y = laneValueToY(value, m_flagMin, m_flagMax);
        p.fillRect(QRectF(QPointF(x1, std::min(y, zeroY)), QPointF(x2, std::max(y, zeroY))), laneFill(m_palette.note));
        p.setPen(QPen(m_palette.laneValue, 2.2, Qt::SolidLine, Qt::FlatCap));
        p.drawLine(QPointF(x1, y), QPointF(x2, y));
        const int shown = static_cast<int>(std::lround(value));
        const QString text = shown < 0 ? QStringLiteral("−%1").arg(-shown) : QString::number(shown);
        const double w = p.fontMetrics().horizontalAdvance(text);
        if (w > x2 - x1 + 6) continue;
        p.setPen(m_palette.laneText);
        p.drawText(QPointF((x1 + x2 - w) / 2.0, y <= zeroY ? y - 5 : y + 14), text);
    }
}

void PianoRollWidget::drawAutomationLane(QPainter& p, const QRect& area) {
    // Automation drawn per note (Vocaloid / OpenUTAU style): the curve follows each note's own
    // points, and a handle sits at each note start. Velocity is a single value per note.
    auto valueOf = [&](const core::Note& n) {
        if (m_paramMode == ParamMode::Velocity) return static_cast<double>(n.velocity);
        return static_cast<double>(m_paramMode == ParamMode::Modulation ? n.modulation : n.intensity);
    };
    auto yOf = [&](double v) {
        return laneValueToY(v, 0.0, m_paramMode == ParamMode::Vibrato ? 100.0 : 200.0);
    };
    std::vector<const core::Note*> ordered;
    for (const auto& note : m_notes) {
        if (note.lyric == "R" || note.lyric == "r") continue;
        ordered.push_back(&note);
    }
    std::sort(ordered.begin(), ordered.end(), [](const core::Note* a, const core::Note* b) {
        return a->startTick < b->startTick;
    });
    const bool automated = (m_paramMode == ParamMode::Intensity || m_paramMode == ParamMode::Modulation);
    auto curveOf = [&](const core::Note& n) -> const std::vector<core::ValuePoint>& {
        return (m_paramMode == ParamMode::Modulation) ? n.modulationCurve : n.intensityCurve;
    };
    // Value of the note at `offsetMs` from its start: its curve, or the scalar when it has none.
    auto valueAt = [&](const core::Note& n, double offsetMs) {
        if (m_paramMode == ParamMode::Vibrato) {
            return core::vibratoDepthAt(n, offsetMs / 1000.0, noteDurMs(n) / 1000.0);
        }
        const auto& pts = curveOf(n);
        const double base = valueOf(n);
        if (!automated || pts.empty()) return base;
        if (offsetMs <= pts.front().offsetMs) return pts.front().value;
        if (offsetMs >= pts.back().offsetMs) return pts.back().value;
        for (size_t i = 1; i < pts.size(); ++i) {
            if (offsetMs > pts[i].offsetMs) continue;
            const double f = (offsetMs - pts[i-1].offsetMs) / std::max(1e-6, pts[i].offsetMs - pts[i-1].offsetMs);
            return pts[i-1].value + (pts[i].value - pts[i-1].value) * f;
        }
        return base;
    };
    if (!ordered.empty()) {
        p.setRenderHint(QPainter::Antialiasing, true);
        QPainterPath curve;
        QPainterPath fill;
        // Only the visible stretch: Qt cannot draw a path wider than 32767 px, and a whole song is.
        // The line that enters or leaves the lane is cut at its edge.
        const double left = area.left() - 8.0, right = area.right() + 8.0;
        bool started = false, finished = false, hasLast = false;
        double lastX = 0.0, lastY = 0.0, firstX = 0.0;
        auto addPoint = [&](double x, double y) {
            if (finished || (hasLast && x < lastX)) return;
            auto cutAt = [&](double edge) { return lastY + (y - lastY) * (edge - lastX) / (x - lastX); };
            if (x >= left) {
                if (!started) {
                    const bool cut = hasLast && lastX < left;
                    firstX = cut ? left : x;
                    curve.moveTo(firstX, cut ? cutAt(left) : y);
                    started = true;
                }
                if (x > right) {
                    if (hasLast && lastX < right) curve.lineTo(right, cutAt(right));
                    finished = true;
                    x = right;
                } else {
                    curve.lineTo(x, y);
                }
            }
            lastX = x;
            lastY = y;
            hasLast = true;
        };
        for (const core::Note* np : ordered) {
            if (finished) break;
            const core::Note& n = *np;
            const double x0 = tickToX(n.startTick);
            const double x1 = tickToX(n.startTick + n.lengthTicks);
            const double noteStartMs = timeMs(n.startTick);
            const double noteLenMs = timeMs(n.startTick + n.lengthTicks) - noteStartMs;
            const int samples = std::max(2, static_cast<int>((x1 - x0) / 3.0));
            auto sampleAt = [&](double x) {
                return static_cast<int>(std::clamp((x - x0) / std::max(1.0, x1 - x0), 0.0, 1.0) * samples);
            };
            const int lastSample = std::min(samples, sampleAt(right) + 1);
            for (int k = sampleAt(left); k <= lastSample; ++k) {
                const double f = static_cast<double>(k) / samples;
                addPoint(x0 + (x1 - x0) * f, yOf(valueAt(n, noteLenMs * f)));
            }
        }
        fill = curve;
        fill.lineTo(lastX, area.bottom());
        fill.lineTo(firstX, area.bottom());
        fill.closeSubpath();
        p.fillPath(fill, laneFill(m_palette.note));
        p.setPen(QPen(m_palette.laneValue, 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawPath(curve);

        for (const core::Note* np : ordered) {
            const core::Note& n = *np;
            const bool selected = (m_selectedIds.count(n.id) > 0 || n.id == m_selectedNoteId);
            const double x1 = tickToX(n.startTick);
            if (x1 < area.left() - 50 || x1 > area.right() + 8) continue; // room for the number
            const double y = yOf(valueAt(n, 0.0));
            p.setPen(QPen(m_palette.laneValue, 1.4));
            p.setBrush(selected ? m_palette.laneValue : QColor(Qt::white));
            p.drawEllipse(QPointF(x1, y), 3.2, 3.2);
            p.setFont(uiFont(11));
            p.setPen(m_palette.laneText);
            p.drawText(QPointF(x1 + 6, y - 5), QString::number(static_cast<int>(std::lround(valueAt(n, 0.0)))));
        }
    }
}

void PianoRollWidget::drawPlayhead(QPainter& p, const QRect& gridArea, const QRect& rulerArea) {
    const int x = tickToX(m_playheadTick);
    if (x < gridArea.left() || x > gridArea.right()) return;

    p.save(); // the selection box is outlined next: the red brush must not reach it
    p.setPen(QPen(QColor(218, 56, 56), 1.0));
    p.drawLine(x, rulerArea.top(), x, viewportHeight());
    // A head on the ruler: where to click to move it.
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(218, 56, 56));
    p.drawPolygon(QPolygonF({{x - 6.0, rulerArea.bottom() - 10.0}, {x + 7.0, rulerArea.bottom() - 10.0}, {x + 0.5, rulerArea.bottom() - 1.0}}));
    p.restore();
}

} // namespace utau::ui

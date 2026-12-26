// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// The showcase: the song drawn as a video frame (background, singer, piano roll, lyrics, spectrum,
// particles). A frame depends only on the time, so the preview shows what the video will have.

#include "core/tools/Showcase.hpp"

#include <QColor>
#include <QHash>
#include <QImage>
#include <QRectF>
#include <QSettings>
#include <QSize>
#include <QString>

#include <memory>
#include <vector>

class QPainter;

namespace utau::ui {

/// A lyric changed in the showcase only (the project keeps its own): what the note shows, and its line.
struct ShowcaseLyricEdit {
    QString text; ///< Empty: the note lengthens the syllable before it, as a held note does
    core::ShowcaseSyllable::Break lineBreak = core::ShowcaseSyllable::Break::Auto;
    bool operator==(const ShowcaseLyricEdit&) const = default;
};
using ShowcaseLyricEdits = QHash<QString, ShowcaseLyricEdit>; ///< By ShowcaseSource::noteId

/// What a layer draws. The built-in kinds are once each in the picture; images and texts can be many.
enum class LayerKind { Background, Particles, Vignette, Visualizer, Singer, PianoRoll, Lyrics, Title, Progress, Image, Text };

/// A layer of the video, as in an editor: its place in the stack (the list, the first one at the back), when
/// it shows and where. The look of each kind (colors, sizes, lyrics...) stays in ShowcaseStyle.
struct ShowcaseLayer {
    LayerKind kind = LayerKind::Background;
    QString name;         ///< Empty: the name of the kind
    bool visible = true;
    bool locked = false;  ///< Not moved, trimmed or removed in the window
    int opacity = 100;    ///< 0..100 %
    double start = 0.0;   ///< Second of the song it starts
    double end = 0.0;     ///< Second it ends; not after start: until the end of the video
    double offsetX = 0.0; ///< Moved by this much of the frame, -100..100 %
    double offsetY = 0.0;
    int scale = 100;      ///< 20..300 %
    QString path;         ///< Image: the picture
    QString text;         ///< Text: what it says
    QColor color;         ///< Text: its own color; not valid: the text color of the video
    bool operator==(const ShowcaseLayer&) const = default;

    bool builtIn() const { return kind != LayerKind::Image && kind != LayerKind::Text; }
    bool activeAt(double t) const { return visible && t >= start && (end <= start || t < end); }
};

/// Where the program keeps its preferences: always this name, for a QSettings without one keeps
/// nothing on Windows and Linux.
QSettings showcaseSettings();

/// The choices of the showcase window. The project keeps them (ShowcaseFile.hpp); the last ones used,
/// which a new project starts with, are kept between sessions too (QSettings, "showcase/").
struct ShowcaseStyle {
    enum class Aspect { Vertical, Horizontal, Square }; ///< 9:16 (TikTok, Shorts), 16:9 (YouTube), 1:1
    enum class Side { Left, Center, Right };
    enum class Visualizer { Bars, Wave, Ring }; ///< Off: the layer is hidden
    enum class LyricEffect { Wipe, Fade, Bounce }; ///< Karaoke fill, each syllable lights up, each one jumps
    enum class Particles { Lights, Stars, Hearts, Snow, Petals };

    Aspect aspect = Aspect::Vertical;
    int resolution = 1080; ///< Short side, in pixels
    int fps = 30;

    QString backgroundPath; ///< Empty: a gradient in the color of the main layer
    int blur = 30;          ///< 0..100
    int dim = 40;           ///< 0..100

    QString portraitPath; ///< Empty: the singer's (character.yaml portrait, else the bank's picture)
    int portraitSize = 80; ///< 20..150 %
    Side portraitSide = Side::Center;
    bool portraitReact = true; ///< Bounces when a note starts

    double rollSeconds = 6.0; ///< Seconds the piano roll shows

    int lyricSize = 100; ///< 50..200 %
    int lyricLayer = -1; ///< -1: the layer with the most notes

    Visualizer visualizer = Visualizer::Bars;
    int bars = 48;

    bool glow = true;

    // The look, which a theme sets all at once (ShowcaseTheme).
    QString theme = QStringLiteral("default"); ///< Id of the theme, "custom" once a choice of it is changed
    bool customColors = false; ///< Off: the colors come from the layer
    QColor accentColor = QColor(0x00, 0xA5, 0xE1);
    QColor secondColor = QColor(0x00, 0x30, 0x45); ///< Top of the background gradient
    QColor textColor = Qt::white;
    QString font; ///< Family of the title and the lyrics; empty: the system's
    int titleSize = 100; ///< 50..200 %
    LyricEffect lyricEffect = LyricEffect::Wipe;
    bool outline = false; ///< A dark outline around the text instead of a shadow
    Particles particleShape = Particles::Lights;
    int particleAmount = 100; ///< 0..300 %
    int rollOpacity = 45;     ///< Darkness of the piano roll panel, 0..90 %
    int noteRound = 100;      ///< Roundness of the notes, 0 (square) .. 100 (round)
    int vignette = 0;         ///< Dark corners, 0..100

    // Of this song only: in the project, never in the preferences.
    QString title;
    QString subtitle;
    bool ownTitle = false;    ///< Written by hand; off: the title is the name of the project
    bool ownSubtitle = false; ///< The same; off: the singers
    double rangeStart = 0.0; ///< Seconds of the song the video starts at
    double rangeEnd = 0.0;   ///< Where it ends; not after rangeStart: the end of the song
    ShowcaseLyricEdits lyricEdits;

    /// The stack of layers, the first at the back. Each built-in kind is in it once.
    std::vector<ShowcaseLayer> layers = defaultLayers(Visualizer::Bars);
    static constexpr size_t kMaxLayers = 64;

    bool operator==(const ShowcaseStyle&) const = default;

    /// The visualizer is in front of the singer, except the ring, which goes around the picture from behind.
    static std::vector<ShowcaseLayer> defaultLayers(Visualizer visualizer);
    /// Changes the visualizer, and its place next to the singer when it becomes a ring or stops being one.
    void setVisualizer(Visualizer v);
    /// The layer of `kind` (the first one), or null.
    const ShowcaseLayer* find(LayerKind kind) const;
    /// Whether a layer of `kind` is in the picture (visible). Built-in kinds are always in the list.
    bool shows(LayerKind kind) const;
    /// Shows or hides the built-in layer of `kind`.
    void setShown(LayerKind kind, bool on);

    /// The colors of the background gradient: the custom ones, or worked out from `accent`.
    QColor gradientTop(const QColor& accent) const;

    QSize frameSize() const;
    void limit(); ///< Brings every number within what the window offers
    void save() const;
    static ShowcaseStyle load();
};

/// A look for the video: colors, font, lyrics, particles, visualizer, all chosen together.
struct ShowcaseTheme {
    QString id;
    const char* title; ///< English; shown with T()
    void (*apply)(ShowcaseStyle&);
};
/// The themes, in the order of the list. The first is the default look.
const std::vector<ShowcaseTheme>& showcaseThemes();
/// The style with theme `id`'s choices; the others (shape, pictures, title...) stay. Unknown id: unchanged.
ShowcaseStyle withShowcaseTheme(ShowcaseStyle style, const QString& id);
/// Whether every choice a theme makes is still theme `id`'s.
bool matchesShowcaseTheme(const ShowcaseStyle& style, const QString& id);

/// What the showcase shows, taken from the project once when the window opens.
struct ShowcaseSource {
    struct Note {
        double start = 0.0; ///< Seconds
        double end = 0.0;
        int key = 60;
        QString lyric; ///< As shown (core::showcaseLyric); empty for rests and held notes
        int layer = 0;
        int tick = 0;
    };
    struct Layer {
        QString name;
        QColor color;
        QString singer;
        QImage portrait; ///< Null when the singer has none
    };
    std::vector<Note> notes; ///< Sorted by start; rests left out
    std::vector<Layer> layers;
    std::vector<float> stereo; ///< The song, interleaved left/right, from second 0
    std::vector<float> mono;
    int sampleRate = 44100;
    double duration = 0.0; ///< Seconds of audio
    QString projectName;
    int mainLayer = 0; ///< The layer with the most notes

    /// Names a note by its layer, tick and key, so an edit stays on it when other notes, or the tempo, change.
    static QString noteId(int layer, int tick, int key);
    static QString noteId(const Note& n) { return noteId(n.layer, n.tick, n.key); }
};

class ShowcaseScene {
public:
    explicit ShowcaseScene(std::shared_ptr<const ShowcaseSource> source);

    /// Takes new choices; pictures are loaded again only when their paths change.
    void setStyle(const ShowcaseStyle& style);
    const ShowcaseStyle& style() const { return m_style; }
    /// Where layer `index` is on a frame of `frame` size, for the window to point at; empty when it has no place of its own.
    QRectF hitRect(int index, const QSizeF& frame) const;
    /// The layer whose notes give the lyrics.
    int lyricLayer() const;

    /// Draws the frame at second `t` of the song, filling `size` (any size: everything scales).
    void paint(QPainter& p, const QSizeF& size, double t);

private:
    struct Layout {
        QRectF title, portrait, roll, lyrics, viz;
        double unit = 1.0; ///< 1 at 1080 pixels on the short side
    };
    Layout layoutFor(const QSizeF& size) const;
    /// The place a layer's own rectangle has before it is moved and scaled; empty for the ones on the whole frame.
    QRectF basePlace(const ShowcaseLayer& layer, const Layout& l, const QSizeF& size) const;
    void drawLayer(QPainter& p, const ShowcaseLayer& layer, const Layout& l, const QSizeF& size, double t, double level);
    void paintImage(QPainter& p, const QRectF& place, const ShowcaseLayer& layer);
    void paintFreeText(QPainter& p, const QRectF& place, const ShowcaseLayer& layer, double unit);
    void loadImages();
    QColor accent() const;
    QColor noteColor(int layer) const; ///< Of the notes of `layer` in the piano roll
    void rebuildPhrases();

    void paintBackground(QPainter& p, const QSizeF& size, double level);
    /// The part of the background that is the same in every frame.
    QImage stillBackground(const QSize& target);
    void paintAmbient(QPainter& p, const QSizeF& size, const Layout& l, double t, double level);
    void paintPortrait(QPainter& p, const Layout& l, double t);
    void paintVisualizer(QPainter& p, const QSizeF& size, const Layout& l, double t);
    void paintRoll(QPainter& p, const Layout& l, double t);
    void paintLyrics(QPainter& p, const Layout& l, double t);
    void paintTitle(QPainter& p, const Layout& l);
    void paintProgress(QPainter& p, const QSizeF& size, double t);
    void paintVignette(QPainter& p, const QSizeF& size);
    QFont textFont(double pixelSize, bool bold = true) const;
    /// Text with the shadow, or the outline, of the style.
    void drawText(QPainter& p, const QPointF& at, const QString& text, const QColor& color, double unit) const;

    std::shared_ptr<const ShowcaseSource> m_src;
    ShowcaseStyle m_style;
    std::vector<core::ShowcasePhrase> m_phrases;
    int m_lowKey = 48, m_highKey = 72;

    QImage m_background;       ///< As loaded
    // What is the same in every frame, drawn once for the last size and look.
    struct Still {
        QImage image;
        QSize size;
        std::vector<QRgb> look;
    };
    Still m_backgroundStill, m_pulseStill, m_vignetteStill;
    QImage m_portraitScaled;
    bool m_loaded = false; ///< The pictures of the style were read once
    QImage m_portrait;
    QHash<QString, QImage> m_images; ///< The pictures of the image layers, as loaded (reduced to what a frame can show)
};

} // namespace utau::ui

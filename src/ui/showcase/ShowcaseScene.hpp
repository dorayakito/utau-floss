// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// The showcase: the song drawn as a video frame (background, singer, piano roll, lyrics, spectrum,
// particles). A frame depends only on the time, so the preview shows what the video will have.

#include "core/tools/Showcase.hpp"

#include <QColor>
#include <QImage>
#include <QRectF>
#include <QSize>
#include <QString>

#include <memory>
#include <vector>

class QPainter;

namespace utau::ui {

/// The choices of the showcase window. Kept between sessions (QSettings, "showcase/").
struct ShowcaseStyle {
    enum class Aspect { Vertical, Horizontal, Square }; ///< 9:16 (TikTok, Shorts), 16:9 (YouTube), 1:1
    enum class Side { Left, Center, Right };
    enum class Visualizer { Off, Bars, Wave, Ring };

    Aspect aspect = Aspect::Vertical;
    int resolution = 1080; ///< Short side, in pixels
    int fps = 30;

    QString backgroundPath; ///< Empty: a gradient in the color of the main layer
    int blur = 30;          ///< 0..100
    int dim = 40;           ///< 0..100

    bool portrait = true;
    QString portraitPath; ///< Empty: the singer's (character.yaml portrait, else the bank's picture)
    int portraitSize = 80; ///< 20..150 %
    Side portraitSide = Side::Center;
    bool portraitReact = true; ///< Bounces when a note starts

    bool roll = true;
    double rollSeconds = 6.0; ///< Seconds the piano roll shows

    bool lyrics = true;
    int lyricSize = 100; ///< 50..200 %
    int lyricLayer = -1; ///< -1: the layer with the most notes

    Visualizer visualizer = Visualizer::Bars;
    int bars = 48;

    bool particles = true;
    bool glow = true;
    bool progress = true;

    // Of this song only: not kept between sessions.
    QString title;
    QString subtitle;
    double rangeStart = 0.0; ///< Seconds of the song the video starts at
    double rangeEnd = 0.0;   ///< Where it ends; not after rangeStart: the end of the song

    QSize frameSize() const;
    void save() const;
    static ShowcaseStyle load();
};

/// What the showcase shows, taken from the project once when the window opens.
struct ShowcaseSource {
    struct Note {
        double start = 0.0; ///< Seconds
        double end = 0.0;
        int key = 60;
        QString lyric; ///< As shown (core::showcaseLyric); empty for rests and held notes
        int layer = 0;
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
};

class ShowcaseScene {
public:
    explicit ShowcaseScene(std::shared_ptr<const ShowcaseSource> source);

    /// Takes new choices; pictures are loaded again only when their paths change.
    void setStyle(const ShowcaseStyle& style);
    const ShowcaseStyle& style() const { return m_style; }

    /// Draws the frame at second `t` of the song, filling `size` (any size: everything scales).
    void paint(QPainter& p, const QSizeF& size, double t);

private:
    struct Layout {
        QRectF title, portrait, roll, lyrics, viz;
        double unit = 1.0; ///< 1 at 1080 pixels on the short side
    };
    Layout layoutFor(const QSizeF& size) const;
    QColor accent() const;
    int lyricLayer() const;
    void rebuildPhrases();

    void paintBackground(QPainter& p, const QSizeF& size, double level);
    void paintAmbient(QPainter& p, const QSizeF& size, const Layout& l, double t, double level);
    void paintPortrait(QPainter& p, const Layout& l, double t);
    void paintVisualizer(QPainter& p, const QSizeF& size, const Layout& l, double t);
    void paintRoll(QPainter& p, const Layout& l, double t);
    void paintLyrics(QPainter& p, const Layout& l, double t);
    void paintTitle(QPainter& p, const Layout& l);
    void paintProgress(QPainter& p, const QSizeF& size, double t);

    std::shared_ptr<const ShowcaseSource> m_src;
    ShowcaseStyle m_style;
    std::vector<core::ShowcasePhrase> m_phrases;
    int m_lowKey = 48, m_highKey = 72;

    QImage m_background;       ///< As loaded
    QImage m_backgroundScaled; ///< Covering the last size, blurred
    QSize m_backgroundSize;
    int m_backgroundBlur = -1;
    QImage m_portrait;
};

} // namespace utau::ui

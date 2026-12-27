// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/showcase/ShowcaseScene.hpp"

#include "core/formats/JsonLite.hpp"
#include "ui/showcase/ShowcaseFile.hpp"

#include <QFontDatabase>
#include <QFontMetricsF>
#include <QLinearGradient>
#include <QPaintDevice>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <QTransform>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace utau::ui {

namespace json = core::json;

namespace {

/// Where an element with `base` as its place is once the layer moves and scales it (around its center).
QRectF placedAt(const QRectF& base, const ShowcaseLayer& layer, const QSizeF& size) {
    const double s = layer.scale / 100.0;
    const QPointF c = base.center() + QPointF(layer.offsetX * size.width() / 100.0, layer.offsetY * size.height() / 100.0);
    return QRectF(c.x() - base.width() * s / 2, c.y() - base.height() * s / 2, base.width() * s, base.height() * s);
}

constexpr double kPi = std::numbers::pi;

bool blackKey(int key) {
    const int k = ((key % 12) + 12) % 12;
    return k == 1 || k == 3 || k == 6 || k == 8 || k == 10;
}

QColor withAlpha(QColor c, double alpha) {
    c.setAlphaF(static_cast<float>(std::clamp(alpha, 0.0, 1.0)));
    return c;
}

QColor mix(const QColor& a, const QColor& b, double t) {
    return QColor::fromRgbF(static_cast<float>(a.redF() + (b.redF() - a.redF()) * t),
                            static_cast<float>(a.greenF() + (b.greenF() - a.greenF()) * t),
                            static_cast<float>(a.blueF() + (b.blueF() - a.blueF()) * t),
                            static_cast<float>(a.alphaF() + (b.alphaF() - a.alphaF()) * t));
}

double clamp01(double v) { return std::clamp(v, 0.0, 1.0); }

QFont boldFont(double pixelSize) {
    QFont f;
    f.setPixelSize(std::max(1, static_cast<int>(std::lround(pixelSize))));
    f.setBold(true);
    return f;
}

/// Shadow under the text, then the text.
void shadowedText(QPainter& p, const QPointF& at, const QString& text, const QColor& color, double unit) {
    p.setPen(withAlpha(Qt::black, 0.55 * color.alphaF()));
    p.drawText(at + QPointF(0, 3 * unit), text);
    p.setPen(color);
    p.drawText(at, text);
}

/// A five-pointed star of radius `r` around `c`.
QPainterPath starPath(const QPointF& c, double r, double turn) {
    QPainterPath path;
    for (int i = 0; i < 10; ++i) {
        const double angle = -kPi / 2 + turn + i * kPi / 5;
        const double radius = i % 2 == 0 ? r : r * 0.45;
        const QPointF pt = c + QPointF(std::cos(angle), std::sin(angle)) * radius;
        if (i == 0) path.moveTo(pt);
        else path.lineTo(pt);
    }
    path.closeSubpath();
    return path;
}

/// A heart of width about 2r around `c`.
QPainterPath heartPath(const QPointF& c, double r) {
    QPainterPath path;
    path.moveTo(c + QPointF(0, r * 0.9));
    path.cubicTo(c + QPointF(-r * 1.3, r * 0.1), c + QPointF(-r * 0.9, -r * 1.0), c + QPointF(0, -r * 0.35));
    path.cubicTo(c + QPointF(r * 0.9, -r * 1.0), c + QPointF(r * 1.3, r * 0.1), c + QPointF(0, r * 0.9));
    return path;
}

/// A petal: an ellipse pointed at both ends, turned.
QPainterPath petalPath(const QPointF& c, double r, double turn) {
    QPainterPath path;
    path.moveTo(-r, 0);
    path.quadTo(0, -r * 0.6, r, 0);
    path.quadTo(0, r * 0.6, -r, 0);
    QTransform m;
    m.translate(c.x(), c.y());
    m.rotateRadians(turn);
    return m.map(path);
}

using Style = ShowcaseStyle;

void themeLook(Style& s, bool custom, QColor accent, QColor second, QColor text, QString font, Style::LyricEffect effect,
               bool outline, bool particles, Style::Particles shape, int amount, bool glow, Style::Visualizer viz, bool vizShown,
               int rollOpacity, int noteRound, int vignette) {
    s.customColors = custom;
    s.accentColor = accent;
    s.secondColor = second;
    s.textColor = text;
    s.font = std::move(font);
    s.lyricEffect = effect;
    s.outline = outline;
    s.setShown(LayerKind::Particles, particles);
    s.particleShape = shape;
    s.particleAmount = amount;
    s.glow = glow;
    s.setVisualizer(viz);
    s.setShown(LayerKind::Visualizer, vizShown);
    s.rollOpacity = rollOpacity;
    s.noteRound = noteRound;
    s.vignette = vignette;
}

QString fixedFamily() { return QFontDatabase::systemFont(QFontDatabase::FixedFont).family(); }

} // namespace

const std::vector<ShowcaseTheme>& showcaseThemes() {
    using E = Style::LyricEffect;
    using P = Style::Particles;
    using V = Style::Visualizer;
    static const std::vector<ShowcaseTheme> themes{
        {"default", "Classic (the layer's color)", [](Style& s) {
             themeLook(s, false, QColor(0x00, 0xA5, 0xE1), QColor(0x00, 0x30, 0x45), Qt::white, {}, E::Wipe, false, true,
                       P::Lights, 100, true, V::Bars, true, 45, 100, 0);
         }},
        {"neon", "Neon", [](Style& s) {
             themeLook(s, true, QColor(0xFF, 0x2B, 0xD6), QColor(0x1A, 0x00, 0x4D), Qt::white, {}, E::Wipe, true, true,
                       P::Lights, 160, true, V::Bars, true, 60, 100, 45);
         }},
        {"pastel", "Pastel", [](Style& s) {
             themeLook(s, true, QColor(0xFF, 0xA8, 0xCF), QColor(0x7A, 0x9C, 0xD8), Qt::white, {}, E::Bounce, true, true,
                       P::Hearts, 90, true, V::Wave, true, 30, 100, 0);
         }},
        {"sunset", "Sunset", [](Style& s) {
             themeLook(s, true, QColor(0xFF, 0x8A, 0x3D), QColor(0x6B, 0x1F, 0x8E), QColor(0xFF, 0xF3, 0xE0), {}, E::Wipe, false,
                       true, P::Lights, 80, true, V::Ring, true, 40, 100, 35);
         }},
        {"night", "Starry Night", [](Style& s) {
             themeLook(s, true, QColor(0x9F, 0xC2, 0xFF), QColor(0x0B, 0x10, 0x3A), Qt::white, {}, E::Fade, false, true,
                       P::Stars, 130, true, V::Wave, true, 40, 100, 50);
         }},
        {"winter", "Winter", [](Style& s) {
             themeLook(s, true, QColor(0xBF, 0xE6, 0xFF), QColor(0x23, 0x43, 0x5E), Qt::white, {}, E::Fade, true, true,
                       P::Snow, 180, false, V::Bars, true, 35, 100, 20);
         }},
        {"sakura", "Sakura", [](Style& s) {
             themeLook(s, true, QColor(0xFF, 0xB7, 0xC5), QColor(0x5C, 0x2A, 0x45), Qt::white, {}, E::Bounce, false, true,
                       P::Petals, 120, true, V::Ring, true, 35, 100, 25);
         }},
        {"retro", "Retro Arcade", [](Style& s) {
             themeLook(s, true, QColor(0xFF, 0xD2, 0x3F), QColor(0x3A, 0x0C, 0xA3), Qt::white, fixedFamily(), E::Bounce, true,
                       true, P::Stars, 70, false, V::Bars, true, 70, 0, 30);
         }},
        {"minimal", "Minimal", [](Style& s) {
             themeLook(s, true, QColor(0xF2, 0xF2, 0xF2), QColor(0x1C, 0x1C, 0x1E), Qt::white, {}, E::Fade, false, false,
                       P::Lights, 100, false, V::Bars, false, 25, 40, 0);
         }},
    };
    return themes;
}

ShowcaseStyle withShowcaseTheme(ShowcaseStyle style, const QString& id) {
    for (const auto& theme : showcaseThemes()) {
        if (theme.id != id) continue;
        theme.apply(style);
        style.theme = id;
        break;
    }
    return style;
}

bool matchesShowcaseTheme(const ShowcaseStyle& s, const QString& id) {
    const ShowcaseStyle t = withShowcaseTheme(s, id);
    if (t.theme != id) return false;
    return s.customColors == t.customColors && s.accentColor == t.accentColor && s.secondColor == t.secondColor &&
           s.textColor == t.textColor && s.font == t.font && s.lyricEffect == t.lyricEffect && s.outline == t.outline &&
           s.shows(LayerKind::Particles) == t.shows(LayerKind::Particles) && s.particleShape == t.particleShape &&
           s.particleAmount == t.particleAmount && s.glow == t.glow && s.visualizer == t.visualizer &&
           s.shows(LayerKind::Visualizer) == t.shows(LayerKind::Visualizer) && s.rollOpacity == t.rollOpacity &&
           s.noteRound == t.noteRound && s.vignette == t.vignette;
}

QColor ShowcaseStyle::gradientTop(const QColor& accent) const { return customColors ? secondColor : accent.darker(330); }

QSize ShowcaseStyle::frameSize() const {
    const int s = std::max(240, resolution) & ~1;
    const int l = (s * 16 / 9 + 1) & ~1;
    switch (aspect) {
    case Aspect::Vertical: return {s, l};
    case Aspect::Horizontal: return {l, s};
    case Aspect::Square: break;
    }
    return {s, s};
}

QSettings showcaseSettings() { return QSettings(QStringLiteral("utau-rt"), QStringLiteral("utau-rt")); }

std::vector<ShowcaseLayer> ShowcaseStyle::defaultLayers(Visualizer visualizer) {
    std::vector<ShowcaseLayer> out;
    for (LayerKind kind : {LayerKind::Background, LayerKind::Particles, LayerKind::Vignette, LayerKind::Singer, LayerKind::Visualizer,
                           LayerKind::PianoRoll, LayerKind::Lyrics, LayerKind::Title, LayerKind::Progress}) {
        ShowcaseLayer layer;
        layer.kind = kind;
        out.push_back(layer);
    }
    if (visualizer == Visualizer::Ring) std::swap(out[3], out[4]);
    return out;
}

void ShowcaseStyle::setVisualizer(Visualizer v) {
    const bool moves = (v == Visualizer::Ring) != (visualizer == Visualizer::Ring);
    visualizer = v;
    if (!moves) return;
    const auto placeOf = [this](LayerKind kind) {
        return std::find_if(layers.begin(), layers.end(), [kind](const ShowcaseLayer& l) { return l.kind == kind; });
    };
    const auto from = placeOf(LayerKind::Visualizer);
    if (from == layers.end() || placeOf(LayerKind::Singer) == layers.end()) return;
    const ShowcaseLayer layer = *from;
    layers.erase(from);
    layers.insert(placeOf(LayerKind::Singer) + (v == Visualizer::Ring ? 0 : 1), layer);
}

const ShowcaseLayer* ShowcaseStyle::find(LayerKind kind) const {
    for (const ShowcaseLayer& layer : layers) {
        if (layer.kind == kind) return &layer;
    }
    return nullptr;
}

bool ShowcaseStyle::shows(LayerKind kind) const {
    const ShowcaseLayer* layer = find(kind);
    return layer && layer->visible;
}

void ShowcaseStyle::setShown(LayerKind kind, bool on) {
    for (ShowcaseLayer& layer : layers) {
        if (layer.kind == kind) {
            layer.visible = on;
            return;
        }
    }
}

void ShowcaseStyle::limit() {
    if (layers.size() > kMaxLayers) layers.resize(kMaxLayers);
    for (ShowcaseLayer& layer : layers) {
        layer.name = layer.name.left(64);
        layer.text = layer.text.left(200);
        layer.opacity = std::clamp(layer.opacity, 0, 100);
        layer.scale = std::clamp(layer.scale, 20, 300);
        layer.offsetX = std::clamp(layer.offsetX, -100.0, 100.0);
        layer.offsetY = std::clamp(layer.offsetY, -100.0, 100.0);
        layer.start = std::max(layer.start, 0.0);
        layer.end = std::max(layer.end, 0.0);
    }
    resolution = std::clamp(resolution, 360, 2160);
    fps = fps == 60 ? 60 : 30;
    blur = std::clamp(blur, 0, 100);
    dim = std::clamp(dim, 0, 100);
    portraitSize = std::clamp(portraitSize, 20, 150);
    rollSeconds = std::clamp(rollSeconds, 2.0, 20.0);
    lyricSize = std::clamp(lyricSize, 50, 200);
    lyricLayer = std::max(lyricLayer, -1);
    bars = std::clamp(bars, 8, 128);
    titleSize = std::clamp(titleSize, 50, 200);
    particleAmount = std::clamp(particleAmount, 0, 300);
    rollOpacity = std::clamp(rollOpacity, 0, 90);
    noteRound = std::clamp(noteRound, 0, 100);
    vignette = std::clamp(vignette, 0, 100);
    rangeStart = std::max(rangeStart, 0.0);
    rangeEnd = std::max(rangeEnd, 0.0);
}

void ShowcaseStyle::save() const {
    QSettings qs = showcaseSettings();
    qs.beginGroup(QStringLiteral("showcase"));
    qs.setValue("aspect", static_cast<int>(aspect));
    qs.setValue("resolution", resolution);
    qs.setValue("fps", fps);
    qs.setValue("background", backgroundPath);
    qs.setValue("blur", blur);
    qs.setValue("dim", dim);
    qs.setValue("portraitPath", portraitPath);
    qs.setValue("portraitSize", portraitSize);
    qs.setValue("portraitSide", static_cast<int>(portraitSide));
    qs.setValue("portraitReact", portraitReact);
    qs.setValue("rollSeconds", rollSeconds);
    qs.setValue("lyricSize", lyricSize);
    qs.setValue("visualizerStyle", static_cast<int>(visualizer)); // "visualizer" was the old list, with "off" first
    qs.setValue("bars", bars);
    qs.setValue("glow", glow);
    // The texts, the pictures and the times are of this song: a new project starts without them.
    std::vector<ShowcaseLayer> kept = layers;
    std::erase_if(kept, [](const ShowcaseLayer& l) { return !l.builtIn(); });
    for (ShowcaseLayer& l : kept) l.start = l.end = 0.0;
    qs.setValue("layers", QString::fromStdString(json::dump(layersToJson(kept, {}))));
    qs.setValue("theme", theme);
    qs.setValue("customColors", customColors);
    qs.setValue("accentColor", accentColor.name());
    qs.setValue("secondColor", secondColor.name());
    qs.setValue("textColor", textColor.name());
    qs.setValue("font", font);
    qs.setValue("titleSize", titleSize);
    qs.setValue("lyricEffect", static_cast<int>(lyricEffect));
    qs.setValue("outline", outline);
    qs.setValue("particleShape", static_cast<int>(particleShape));
    qs.setValue("particleAmount", particleAmount);
    qs.setValue("rollOpacity", rollOpacity);
    qs.setValue("noteRound", noteRound);
    qs.setValue("vignette", vignette);
    qs.endGroup();
}

ShowcaseStyle ShowcaseStyle::load() {
    ShowcaseStyle s;
    const QSettings store = showcaseSettings();
    const auto read = [&store](const char* key, const QVariant& fallback = {}) {
        return store.value(QLatin1String("showcase/") + QLatin1String(key), fallback);
    };
    s.aspect = static_cast<Aspect>(std::clamp(read("aspect", static_cast<int>(s.aspect)).toInt(), 0, 2));
    s.resolution = read("resolution", s.resolution).toInt();
    s.fps = read("fps", s.fps).toInt();
    s.backgroundPath = read("background", s.backgroundPath).toString();
    s.blur = read("blur", s.blur).toInt();
    s.dim = read("dim", s.dim).toInt();
    s.portraitPath = read("portraitPath", s.portraitPath).toString();
    s.portraitSize = read("portraitSize", s.portraitSize).toInt();
    s.portraitSide = static_cast<Side>(std::clamp(read("portraitSide", static_cast<int>(s.portraitSide)).toInt(), 0, 2));
    s.portraitReact = read("portraitReact", s.portraitReact).toBool();
    s.rollSeconds = read("rollSeconds", s.rollSeconds).toDouble();
    s.lyricSize = read("lyricSize", s.lyricSize).toInt();
    const int oldVisualizer = read("visualizer", 1).toInt(); // 0: off
    s.visualizer = static_cast<Visualizer>(std::clamp(read("visualizerStyle", oldVisualizer - 1).toInt(), 0, 2));
    s.bars = read("bars", s.bars).toInt();
    s.glow = read("glow", s.glow).toBool();
    s.theme = read("theme", s.theme).toString();
    s.customColors = read("customColors", s.customColors).toBool();
    const auto color = [&](const char* key, const QColor& fallback) {
        const QColor c(read(key).toString());
        return c.isValid() ? c : fallback;
    };
    s.accentColor = color("accentColor", s.accentColor);
    s.secondColor = color("secondColor", s.secondColor);
    s.textColor = color("textColor", s.textColor);
    s.font = read("font", s.font).toString();
    s.titleSize = read("titleSize", s.titleSize).toInt();
    s.lyricEffect = static_cast<LyricEffect>(std::clamp(read("lyricEffect", static_cast<int>(s.lyricEffect)).toInt(), 0, 2));
    s.outline = read("outline", s.outline).toBool();
    s.particleShape = static_cast<Particles>(std::clamp(read("particleShape", static_cast<int>(s.particleShape)).toInt(), 0, 4));
    s.particleAmount = read("particleAmount", s.particleAmount).toInt();
    s.rollOpacity = read("rollOpacity", s.rollOpacity).toInt();
    s.noteRound = read("noteRound", s.noteRound).toInt();
    s.vignette = read("vignette", s.vignette).toInt();
    // Before layers, each of them was a switch.
    json::Value saved;
    std::string error;
    const QString layers = read("layers").toString();
    if (!layers.isEmpty() && json::parse(layers.toStdString(), saved, error)) {
        s.layers = layersFromJson(saved, {});
    } else {
        s.layers = defaultLayers(s.visualizer);
        s.setShown(LayerKind::Singer, read("portrait", true).toBool());
        s.setShown(LayerKind::PianoRoll, read("roll", true).toBool());
        s.setShown(LayerKind::Lyrics, read("lyrics", true).toBool());
        s.setShown(LayerKind::Particles, read("particles", true).toBool());
        s.setShown(LayerKind::Progress, read("progress", true).toBool());
        if (oldVisualizer == 0) s.setShown(LayerKind::Visualizer, false);
    }
    s.limit();
    return s;
}

ShowcaseScene::ShowcaseScene(std::shared_ptr<const ShowcaseSource> source) : m_src(std::move(source)) {
    // The rows of the piano roll: every key that is sung, two more on each side, at least 14 keys.
    int low = 127, high = 0;
    for (const auto& n : m_src->notes) {
        low = std::min(low, n.key);
        high = std::max(high, n.key);
    }
    if (low > high) {
        low = 60;
        high = 72;
    }
    low -= 2;
    high += 2;
    while (high - low + 1 < 14) {
        --low;
        if (high - low + 1 < 14) ++high;
    }
    m_lowKey = low;
    m_highKey = high;
    setStyle(m_style);
}

void ShowcaseScene::setStyle(const ShowcaseStyle& style) {
    const bool first = !std::exchange(m_loaded, true);
    const bool backgroundChanged = first || style.backgroundPath != m_style.backgroundPath;
    const bool portraitChanged = first || style.portraitPath != m_style.portraitPath;
    const bool phrasesChanged = first || style.aspect != m_style.aspect || style.lyricLayer != m_style.lyricLayer ||
                                style.lyricEdits != m_style.lyricEdits;
    m_style = style;
    if (backgroundChanged) {
        m_background = style.backgroundPath.isEmpty() ? QImage() : QImage(style.backgroundPath);
        m_backgroundStill = {};
    }
    if (portraitChanged) {
        m_portraitScaled = QImage();
        m_portrait = style.portraitPath.isEmpty() ? QImage() : QImage(style.portraitPath);
        if (m_portrait.isNull() && !m_src->layers.empty()) {
            const auto main = static_cast<size_t>(std::clamp(m_src->mainLayer, 0, static_cast<int>(m_src->layers.size()) - 1));
            m_portrait = m_src->layers[main].portrait;
        }
    }
    loadImages();
    if (phrasesChanged) rebuildPhrases();
}

void ShowcaseScene::loadImages() {
    // Only the pictures in the stack are kept, each read once; a big one is made smaller, as a frame never needs it.
    QHash<QString, QImage> kept;
    for (const ShowcaseLayer& layer : m_style.layers) {
        if (layer.kind != LayerKind::Image || layer.path.isEmpty() || kept.contains(layer.path)) continue;
        const auto old = m_images.constFind(layer.path);
        if (old != m_images.constEnd()) {
            kept.insert(layer.path, *old);
            continue;
        }
        QImage image(layer.path);
        if (std::max(image.width(), image.height()) > 1920) {
            image = image.scaled(1920, 1920, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        }
        kept.insert(layer.path, image);
    }
    m_images = std::move(kept);
}

int ShowcaseScene::lyricLayer() const {
    const int count = static_cast<int>(m_src->layers.size());
    if (m_style.lyricLayer >= 0 && m_style.lyricLayer < count) return m_style.lyricLayer;
    return m_src->mainLayer;
}

void ShowcaseScene::rebuildPhrases() {
    std::vector<core::ShowcaseSyllable> syllables;
    const int layer = lyricLayer();
    for (const auto& n : m_src->notes) {
        if (n.layer != layer) continue;
        const auto edit = m_style.lyricEdits.constFind(ShowcaseSource::noteId(n));
        const bool edited = edit != m_style.lyricEdits.constEnd();
        const QString text = edited ? edit->text.trimmed() : n.lyric;
        if (text.isEmpty()) {
            // A held note ("+", "-"), or one emptied by hand, lengthens the syllable before it.
            if (!syllables.empty() && n.start - syllables.back().end < (edited ? 0.6 : 0.05)) syllables.back().end = n.end;
            continue;
        }
        syllables.push_back({n.start, n.end, text.toStdString(), edited ? edit->lineBreak : core::ShowcaseSyllable::Break::Auto});
    }
    const int maxChars = m_style.aspect == ShowcaseStyle::Aspect::Horizontal ? 30
                         : m_style.aspect == ShowcaseStyle::Aspect::Square  ? 20
                                                                            : 16;
    m_phrases = core::groupShowcasePhrases(syllables, 0.6, maxChars);
}

QString ShowcaseSource::noteId(int layer, int tick, int key) {
    return QStringLiteral("%1:%2:%3").arg(layer).arg(tick).arg(key);
}

QColor ShowcaseScene::accent() const {
    if (m_style.customColors) return m_style.accentColor;
    QColor c(0x00, 0xA5, 0xE1);
    const int layer = lyricLayer();
    if (layer >= 0 && layer < static_cast<int>(m_src->layers.size()) && m_src->layers[static_cast<size_t>(layer)].color.isValid()) {
        c = m_src->layers[static_cast<size_t>(layer)].color;
    }
    if (c.lightness() < 110) c = c.lighter(160);
    return c;
}

QColor ShowcaseScene::noteColor(int layer) const {
    QColor c = layer >= 0 && layer < static_cast<int>(m_src->layers.size()) ? m_src->layers[static_cast<size_t>(layer)].color : QColor();
    if (!m_style.customColors) return c.isValid() ? c : accent();
    // Own colors: the notes of the lyrics in the highlight, the other layers halfway to their own color.
    if (layer == lyricLayer() || !c.isValid()) return accent();
    return mix(accent(), c, 0.5);
}

ShowcaseScene::Layout ShowcaseScene::layoutFor(const QSizeF& size) const {
    const double w = size.width(), h = size.height();
    Layout l;
    l.unit = std::min(w, h) / 1080.0;
    if (h > w * 1.2) { // vertical
        l.title = {0.06 * w, 0.045 * h, 0.88 * w, 0.09 * h};
        l.portrait = {0.0, 0.10 * h, w, 0.43 * h};
        l.roll = {0.04 * w, 0.53 * h, 0.92 * w, 0.23 * h};
        l.lyrics = {0.04 * w, 0.775 * h, 0.92 * w, 0.12 * h};
        l.viz = {0.0, 0.87 * h, w, 0.11 * h};
    } else if (w > h * 1.2) { // horizontal
        l.title = {0.04 * w, 0.05 * h, 0.6 * w, 0.12 * h};
        double left = 0.04 * w, width = 0.92 * w;
        switch (m_style.shows(LayerKind::Singer) ? m_style.portraitSide : ShowcaseStyle::Side::Center) {
        case ShowcaseStyle::Side::Left:
            l.portrait = {0.0, 0.05 * h, 0.38 * w, 0.95 * h};
            left = 0.38 * w;
            width = 0.58 * w;
            break;
        case ShowcaseStyle::Side::Right:
            l.portrait = {0.62 * w, 0.05 * h, 0.38 * w, 0.95 * h};
            width = 0.58 * w;
            break;
        case ShowcaseStyle::Side::Center: l.portrait = {0.25 * w, 0.05 * h, 0.5 * w, 0.95 * h}; break;
        }
        l.roll = {left, 0.2 * h, width, 0.48 * h};
        l.lyrics = {left, 0.71 * h, width, 0.15 * h};
        l.viz = {0.0, 0.86 * h, w, 0.13 * h};
    } else { // square
        l.title = {0.05 * w, 0.04 * h, 0.9 * w, 0.08 * h};
        l.portrait = {0.0, 0.08 * h, w, 0.38 * h};
        l.roll = {0.04 * w, 0.46 * h, 0.92 * w, 0.27 * h};
        l.lyrics = {0.04 * w, 0.75 * h, 0.92 * w, 0.12 * h};
        l.viz = {0.0, 0.87 * h, w, 0.12 * h};
    }
    return l;
}

void ShowcaseScene::paint(QPainter& p, const QSizeF& size, double t) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    const Layout l = layoutFor(size);
    const double level = core::showcaseLevel(m_src->mono, m_src->sampleRate, t);
    // Only the layers that show now are drawn: a hidden or not yet started one costs nothing.
    for (const ShowcaseLayer& layer : m_style.layers) {
        if (layer.activeAt(t)) drawLayer(p, layer, l, size, t, level);
    }
    p.restore();
}

QRectF ShowcaseScene::hitRect(int index, const QSizeF& frame) const {
    if (index < 0 || index >= static_cast<int>(m_style.layers.size())) return {};
    const ShowcaseLayer& layer = m_style.layers[static_cast<size_t>(index)];
    const QRectF base = basePlace(layer, layoutFor(frame), frame);
    return base.isEmpty() ? QRectF() : placedAt(base, layer, frame);
}

QRectF ShowcaseScene::basePlace(const ShowcaseLayer& layer, const Layout& l, const QSizeF& size) const {
    const double w = size.width(), h = size.height();
    switch (layer.kind) {
    case LayerKind::Visualizer: return m_style.visualizer == ShowcaseStyle::Visualizer::Ring ? l.portrait : l.viz;
    case LayerKind::Singer: return l.portrait;
    case LayerKind::PianoRoll: return l.roll;
    case LayerKind::Lyrics: return l.lyrics;
    case LayerKind::Title: return l.title;
    case LayerKind::Image: {
        // As large as 40% of the frame allows, keeping its shape.
        const QImage image = m_images.value(layer.path);
        const QSizeF room(0.4 * w, 0.4 * h);
        QRectF place(QPointF(0, 0), image.isNull() ? room : QSizeF(image.size()).scaled(room, Qt::KeepAspectRatio));
        place.moveCenter(QPointF(0.5 * w, 0.5 * h));
        return place;
    }
    case LayerKind::Text: {
        const QFontMetricsF fm(textFont(64 * l.unit));
        QRectF place(0, 0, std::clamp(fm.horizontalAdvance(layer.text), 40 * l.unit, 0.9 * w), fm.height());
        place.moveCenter(QPointF(0.5 * w, 0.48 * h));
        return place;
    }
    case LayerKind::Background:
    case LayerKind::Particles:
    case LayerKind::Vignette:
    case LayerKind::Progress: break; // the whole frame: they are not moved
    }
    return {};
}

void ShowcaseScene::drawLayer(QPainter& p, const ShowcaseLayer& layer, const Layout& l, const QSizeF& size, double t, double level) {
    const QRectF base = basePlace(layer, l, size);
    p.save();
    if (layer.opacity < 100) p.setOpacity(layer.opacity / 100.0);
    if (!base.isEmpty() && (layer.offsetX != 0.0 || layer.offsetY != 0.0 || layer.scale != 100)) {
        // The element is drawn where it always is, then moved and scaled around its own center.
        const QRectF placed = placedAt(base, layer, size);
        const double s = layer.scale / 100.0;
        p.translate(placed.center());
        p.scale(s, s);
        p.translate(-base.center());
    }
    switch (layer.kind) {
    case LayerKind::Background: paintBackground(p, size, level); break;
    case LayerKind::Particles: paintAmbient(p, size, l, t, level); break;
    case LayerKind::Vignette:
        if (m_style.vignette > 0) paintVignette(p, size);
        break;
    case LayerKind::Visualizer: paintVisualizer(p, size, l, t); break;
    case LayerKind::Singer: paintPortrait(p, l, t); break;
    case LayerKind::PianoRoll: paintRoll(p, l, t); break;
    case LayerKind::Lyrics: paintLyrics(p, l, t); break;
    case LayerKind::Title: paintTitle(p, l); break;
    case LayerKind::Progress: paintProgress(p, size, t); break;
    case LayerKind::Image: paintImage(p, base, layer); break;
    case LayerKind::Text: paintFreeText(p, base, layer, l.unit); break;
    }
    p.restore();
}

void ShowcaseScene::paintImage(QPainter& p, const QRectF& place, const ShowcaseLayer& layer) {
    const auto image = m_images.constFind(layer.path);
    if (image == m_images.constEnd() || image->isNull()) return;
    p.drawImage(place, *image);
}

void ShowcaseScene::paintFreeText(QPainter& p, const QRectF& place, const ShowcaseLayer& layer, double unit) {
    if (layer.text.isEmpty()) return;
    p.setFont(textFont(64 * unit));
    const QFontMetricsF fm(p.font());
    const QString shown = fm.elidedText(layer.text, Qt::ElideRight, place.width() + 1.0);
    const double x = place.center().x() - fm.horizontalAdvance(shown) / 2;
    const double y = place.center().y() + (fm.ascent() - fm.descent()) / 2.0;
    drawText(p, QPointF(x, y), shown, layer.color.isValid() ? layer.color : m_style.textColor, unit);
}

QImage ShowcaseScene::stillBackground(const QSize& target) {
    const QRectF all(QPointF(0, 0), QSizeF(target));
    const QColor a = accent();
    double dim = m_style.dim / 100.0;
    QImage img;
    if (!m_background.isNull()) {
        img = m_background.scaled(target, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
        img = img.copy((img.width() - target.width()) / 2, (img.height() - target.height()) / 2, target.width(), target.height());
        if (m_style.blur > 0) {
            // Down and up again, twice: a soft blur at any size, for little work.
            const double factor = 1.0 + m_style.blur * 0.25;
            for (int pass = 0; pass < 2; ++pass) {
                const QSize small((std::max)(1, static_cast<int>(target.width() / factor)),
                                  (std::max)(1, static_cast<int>(target.height() / factor)));
                img = img.scaled(small, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                          .scaled(target, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
            }
        }
        // A picture with transparency keeps it: what is behind the layer shows through.
        img = img.convertToFormat(img.hasAlphaChannel() ? QImage::Format_ARGB32_Premultiplied : QImage::Format_RGB32);
    } else {
        img = QImage(target, QImage::Format_RGB32);
        QPainter p(&img);
        QLinearGradient g(all.topLeft(), all.bottomLeft());
        const QColor top = m_style.gradientTop(a);
        g.setColorAt(0.0, top);
        g.setColorAt(0.55, mix(top, QColor(8, 8, 14), 0.6));
        g.setColorAt(1.0, QColor(8, 8, 14));
        p.fillRect(all, g);
        QRadialGradient spot(QPointF(all.width() * 0.5, all.height() * 0.32), std::max(all.width(), all.height()) * 0.55);
        spot.setColorAt(0.0, withAlpha(a, 0.22));
        spot.setColorAt(1.0, withAlpha(a, 0.0));
        p.fillRect(all, spot);
        dim *= 0.4;
    }
    if (dim > 0.0) {
        QPainter p(&img);
        p.fillRect(all, withAlpha(Qt::black, dim));
    }
    return img;
}

void ShowcaseScene::paintBackground(QPainter& p, const QSizeF& size, double level) {
    const QRectF all(QPointF(0, 0), size);
    const QColor a = accent();
    const QSize target = size.toSize().expandedTo(QSize(1, 1));
    const std::vector<QRgb> look{a.rgb(), m_style.gradientTop(a).rgb(), static_cast<QRgb>(m_style.blur), static_cast<QRgb>(m_style.dim)};
    if (m_backgroundStill.image.isNull() || m_backgroundStill.size != target || m_backgroundStill.look != look) {
        m_backgroundStill = {stillBackground(target), target, look};
    }
    p.drawImage(all, m_backgroundStill.image);
    if (m_style.glow && level > 0.0) {
        // The glow at its strongest, drawn once; the music only changes how much of it shows.
        const std::vector<QRgb> color{a.rgb()};
        if (m_pulseStill.image.isNull() || m_pulseStill.size != target || m_pulseStill.look != color) {
            QImage img(target, QImage::Format_ARGB32_Premultiplied);
            img.fill(Qt::transparent);
            QRadialGradient pulse(all.center(), std::max(size.width(), size.height()) * 0.7);
            pulse.setColorAt(0.0, withAlpha(a, 0.20));
            pulse.setColorAt(1.0, withAlpha(a, 0.0));
            QPainter(&img).fillRect(all, pulse);
            m_pulseStill = {img, target, color};
        }
        const double opacity = p.opacity();
        p.setOpacity(opacity * std::min(level, 1.0));
        p.drawImage(all, m_pulseStill.image);
        p.setOpacity(opacity);
    }
}

void ShowcaseScene::paintAmbient(QPainter& p, const QSizeF& size, const Layout& l, double t, double level) {
    // Lights that rise slowly (snow and petals fall), each on its own path; where one is depends only on the time.
    const QColor a = accent();
    p.setPen(Qt::NoPen);
    const double w = size.width(), h = size.height();
    const auto shape = m_style.particleShape;
    const bool falls = shape == ShowcaseStyle::Particles::Snow || shape == ShowcaseStyle::Particles::Petals;
    const auto count = static_cast<std::uint32_t>(std::lround(36.0 * m_style.particleAmount / 100.0));
    for (std::uint32_t i = 0; i < count; ++i) {
        const double r1 = core::showcaseRandom(core::showcaseSeed(i, 1));
        const double r2 = core::showcaseRandom(core::showcaseSeed(i, 2));
        const double r3 = core::showcaseRandom(core::showcaseSeed(i, 3));
        const double speed = (0.015 + 0.035 * r2) * h * (falls ? 1.6 : 1.0);
        const double span = h * 1.1;
        const double travelled = std::fmod(r1 * span + t * speed, span);
        const double y = falls ? travelled - h * 0.05 : h * 1.05 - travelled;
        const double x = r3 * w + std::sin(t * (0.3 + r2) + r1 * 6.28) * (falls ? 48.0 : 24.0) * l.unit;
        const double radius = (3.0 + 9.0 * core::showcaseRandom(core::showcaseSeed(i, 4))) * l.unit;
        const double alpha = (0.10 + 0.25 * core::showcaseRandom(core::showcaseSeed(i, 5))) * (0.6 + 0.6 * level);
        const QPointF c(x, y);
        const double turn = r1 * 6.28 + t * (0.4 + r2) * (r3 < 0.5 ? -1.0 : 1.0);
        switch (shape) {
        case ShowcaseStyle::Particles::Lights: {
            QRadialGradient g(c, radius * 2.5);
            const QColor tint = mix(Qt::white, a, 0.5);
            g.setColorAt(0.0, withAlpha(tint, alpha));
            g.setColorAt(0.4, withAlpha(tint, alpha * 0.5));
            g.setColorAt(1.0, withAlpha(tint, 0.0));
            p.setBrush(g);
            p.drawEllipse(c, radius * 2.5, radius * 2.5);
            break;
        }
        case ShowcaseStyle::Particles::Stars: {
            // Twinkling: each star brightens and fades on its own beat.
            const double twinkle = 0.55 + 0.45 * std::sin(t * (1.5 + 2.0 * r2) + r1 * 6.28);
            p.setBrush(withAlpha(mix(Qt::white, a, 0.35), std::min(1.0, alpha * 2.6 * twinkle)));
            p.drawPath(starPath(c, radius * 1.3, turn * 0.3));
            break;
        }
        case ShowcaseStyle::Particles::Hearts:
            p.setBrush(withAlpha(mix(Qt::white, a, 0.65), std::min(1.0, alpha * 2.4)));
            p.drawPath(heartPath(c, radius * 1.2));
            break;
        case ShowcaseStyle::Particles::Snow:
            p.setBrush(withAlpha(Qt::white, std::min(1.0, alpha * 2.4)));
            p.drawEllipse(c, radius * 0.6, radius * 0.6);
            break;
        case ShowcaseStyle::Particles::Petals:
            p.setBrush(withAlpha(mix(Qt::white, a, 0.75), std::min(1.0, alpha * 2.6)));
            p.drawPath(petalPath(c, radius * 1.4, turn));
            break;
        }
    }
}

void ShowcaseScene::paintVignette(QPainter& p, const QSizeF& size) {
    const QRectF all(QPointF(0, 0), size);
    const QSize target = size.toSize().expandedTo(QSize(1, 1));
    const std::vector<QRgb> look{static_cast<QRgb>(m_style.vignette)};
    if (m_vignetteStill.image.isNull() || m_vignetteStill.size != target || m_vignetteStill.look != look) {
        QImage img(target, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        QRadialGradient g(all.center(), std::hypot(size.width(), size.height()) * 0.5);
        g.setColorAt(0.45, withAlpha(Qt::black, 0.0));
        g.setColorAt(1.0, withAlpha(Qt::black, 0.85 * m_style.vignette / 100.0));
        QPainter(&img).fillRect(all, g);
        m_vignetteStill = {img, target, look};
    }
    p.drawImage(all, m_vignetteStill.image);
}

QFont ShowcaseScene::textFont(double pixelSize, bool bold) const {
    QFont f = boldFont(pixelSize);
    if (!m_style.font.isEmpty()) f.setFamily(m_style.font);
    f.setBold(bold);
    return f;
}

void ShowcaseScene::drawText(QPainter& p, const QPointF& at, const QString& text, const QColor& color, double unit) const {
    if (!m_style.outline) {
        shadowedText(p, at, text, color, unit);
        return;
    }
    QPainterPath path;
    path.addText(at, p.font(), text);
    p.save();
    p.setPen(QPen(withAlpha(Qt::black, 0.8 * color.alphaF()), 7 * unit, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    p.drawPath(path);
    p.restore();
    p.setPen(color);
    p.drawText(at, text);
}

void ShowcaseScene::paintPortrait(QPainter& p, const Layout& l, double t) {
    if (m_portrait.isNull()) return;
    const QRectF area = l.portrait;
    const double size = m_style.portraitSize / 100.0;
    const double dpr = p.device() ? p.device()->devicePixelRatioF() : 1.0;

    // Bounces a little at each note of the main layer.
    double bounce = 1.0;
    if (m_style.portraitReact) {
        const int layer = lyricLayer();
        double last = -1e9;
        for (const auto& n : m_src->notes) {
            if (n.start > t) break;
            if (n.layer == layer && n.end > t - 0.05) last = n.start;
        }
        if (last > -1e8) bounce = 1.0 + 0.035 * std::exp(-6.0 * (t - last));
    }

    // Small pictures (the bank's icon) are shown round, as an avatar; portraits stand on the roll.
    const bool avatar = std::max(m_portrait.width(), m_portrait.height()) < 360;
    const auto scaled = [this](const QSize& px, Qt::AspectRatioMode mode) -> const QImage& {
        const QSize want = m_portrait.size().scaled(px, mode).expandedTo(QSize(1, 1));
        if (m_portraitScaled.size() != want) {
            m_portraitScaled = m_portrait.scaled(want, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                                   .convertToFormat(QImage::Format_ARGB32_Premultiplied);
        }
        return m_portraitScaled;
    };
    p.save();
    if (avatar) {
        const double d = std::min(area.width(), area.height()) * 0.62 * size;
        double cx = area.center().x();
        if (m_style.portraitSide == ShowcaseStyle::Side::Left) cx = area.left() + d * 0.5 + 0.08 * area.width();
        if (m_style.portraitSide == ShowcaseStyle::Side::Right) cx = area.right() - d * 0.5 - 0.08 * area.width();
        const QPointF c(cx, area.center().y());
        p.translate(c);
        p.scale(bounce, bounce);
        const QRectF circle(-d / 2, -d / 2, d, d);
        if (m_style.glow) {
            QRadialGradient g(QPointF(0, 0), d * 0.75);
            g.setColorAt(0.6, withAlpha(accent(), 0.45));
            g.setColorAt(1.0, withAlpha(accent(), 0.0));
            p.setPen(Qt::NoPen);
            p.setBrush(g);
            p.drawEllipse(QPointF(0, 0), d * 0.75, d * 0.75);
        }
        QPainterPath clip;
        clip.addEllipse(circle);
        p.setClipPath(clip);
        const QSize px(static_cast<int>(d * dpr), static_cast<int>(d * dpr));
        const QImage& img = scaled(px, Qt::KeepAspectRatioByExpanding);
        const QRectF src((img.width() - px.width()) / 2.0, (img.height() - px.height()) / 2.0, px.width(), px.height());
        p.drawImage(circle, img, src);
        p.setClipping(false);
        p.setPen(QPen(accent(), 6 * l.unit));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(circle);
    } else {
        double h = area.height() * size;
        double w = h * m_portrait.width() / m_portrait.height();
        if (w > area.width() * 1.2) {
            w = area.width() * 1.2;
            h = w * m_portrait.height() / m_portrait.width();
        }
        double x = area.center().x() - w / 2;
        if (m_style.portraitSide == ShowcaseStyle::Side::Left) x = area.left();
        if (m_style.portraitSide == ShowcaseStyle::Side::Right) x = area.right() - w;
        const QPointF foot(x + w / 2, area.bottom());
        p.translate(foot);
        p.scale(bounce, bounce);
        const QRectF target(-w / 2, -h, w, h);
        const QSize px(static_cast<int>(w * dpr), static_cast<int>(h * dpr));
        p.drawImage(target, scaled(px, Qt::KeepAspectRatio));
    }
    p.restore();
}

void ShowcaseScene::paintVisualizer(QPainter& p, const QSizeF& size, const Layout& l, double t) {
    const QColor a = accent();
    const int bars = std::max(8, m_style.bars);
    p.save();
    if (m_style.visualizer == ShowcaseStyle::Visualizer::Wave) {
        // The wave of the last 40 ms, a line across the bottom.
        const QRectF r = l.viz;
        const int rate = m_src->sampleRate;
        const int count = std::max(64, rate / 25);
        const long long first = std::llround(t * rate) - count;
        QPainterPath path;
        const int points = 240;
        for (int i = 0; i <= points; ++i) {
            const long long idx = first + static_cast<long long>(i) * count / points;
            const float v = idx >= 0 && idx < static_cast<long long>(m_src->mono.size()) ? m_src->mono[static_cast<size_t>(idx)] : 0.0f;
            const QPointF pt(r.left() + r.width() * i / points, r.center().y() - std::clamp(v * 1.6f, -1.0f, 1.0f) * r.height() * 0.45);
            if (i == 0) path.moveTo(pt);
            else path.lineTo(pt);
        }
        p.setBrush(Qt::NoBrush);
        if (m_style.glow) {
            p.setPen(QPen(withAlpha(a, 0.25), 12 * l.unit, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawPath(path);
        }
        p.setPen(QPen(mix(a, Qt::white, 0.3), 3.5 * l.unit, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(path);
        p.restore();
        return;
    }

    // Two windows a frame apart, averaged: bars that move smoothly, still from the time alone.
    std::vector<float> spec = core::showcaseSpectrum(m_src->mono, m_src->sampleRate, t, bars);
    const std::vector<float> before = core::showcaseSpectrum(m_src->mono, m_src->sampleRate, t - 1.0 / 30.0, bars);
    for (size_t i = 0; i < spec.size(); ++i) spec[i] = std::pow(0.5f * (spec[i] + before[i]), 1.6f);

    if (m_style.visualizer == ShowcaseStyle::Visualizer::Ring) {
        QPointF c = l.portrait.center();
        // Around a standing portrait: wide enough for the bars to show past its edges.
        double radius = std::min(l.portrait.width(), l.portrait.height()) * 0.5 * m_style.portraitSize / 100.0;
        if (!m_portrait.isNull() && m_style.shows(LayerKind::Singer) && std::max(m_portrait.width(), m_portrait.height()) < 360) {
            const double d = std::min(l.portrait.width(), l.portrait.height()) * 0.62 * m_style.portraitSize / 100.0;
            if (m_style.portraitSide == ShowcaseStyle::Side::Left) c.setX(l.portrait.left() + d * 0.5 + 0.08 * l.portrait.width());
            if (m_style.portraitSide == ShowcaseStyle::Side::Right) c.setX(l.portrait.right() - d * 0.5 - 0.08 * l.portrait.width());
            radius = d * 0.5 + 14 * l.unit;
        }
        const double maxLen = std::min(size.width(), size.height()) * 0.11;
        const double width = std::max(2.0, 2 * kPi * radius / bars * 0.55);
        p.setPen(QPen(withAlpha(mix(a, Qt::white, 0.25), 0.9), width, Qt::SolidLine, Qt::RoundCap));
        for (int i = 0; i < bars; ++i) {
            // Mirrored: low notes at the top, on both sides.
            const int band = i < bars / 2 ? i : bars - 1 - i;
            const double v = spec[static_cast<size_t>(std::min(band * 2, bars - 1))];
            const double angle = -kPi / 2 + 2 * kPi * (i + 0.5) / bars;
            const QPointF dir(std::cos(angle), std::sin(angle));
            p.drawLine(c + dir * radius, c + dir * (radius + 4 * l.unit + v * maxLen));
        }
        p.restore();
        return;
    }

    // Bars from the bottom, low notes in the middle.
    const QRectF r = l.viz;
    const double bw = r.width() / bars;
    p.setPen(Qt::NoPen);
    for (int i = 0; i < bars; ++i) {
        const int fromCenter = std::abs(2 * i + 1 - bars) / 2;
        const double v = spec[static_cast<size_t>(std::min(fromCenter * 2, bars - 1))];
        const double h = std::max(2.0 * l.unit, v * r.height());
        const QRectF bar(r.left() + i * bw + bw * 0.15, r.bottom() - h, bw * 0.7, h);
        QLinearGradient g(bar.topLeft(), bar.bottomLeft());
        g.setColorAt(0.0, withAlpha(mix(a, Qt::white, 0.35), 0.85));
        g.setColorAt(1.0, withAlpha(a, 0.15));
        p.setBrush(g);
        p.drawRoundedRect(bar, bw * 0.3, bw * 0.3);
    }
    p.restore();
}

void ShowcaseScene::paintRoll(QPainter& p, const Layout& l, double t) {
    const QRectF r = l.roll;
    const double u = l.unit;
    p.save();
    QPainterPath panel;
    panel.addRoundedRect(r, 18 * u, 18 * u);
    p.fillPath(panel, QColor(0, 0, 0, m_style.rollOpacity * 255 / 100));
    p.setClipPath(panel);

    const int keys = m_highKey - m_lowKey + 1;
    const double rowH = r.height() / keys;
    const auto rowTop = [&](int key) { return r.bottom() - (key - m_lowKey + 1) * rowH; };
    for (int k = m_lowKey; k <= m_highKey; ++k) {
        if (blackKey(k)) p.fillRect(QRectF(r.left(), rowTop(k), r.width(), rowH), QColor(0, 0, 0, 45));
        if (((k % 12) + 12) % 12 == 0) p.fillRect(QRectF(r.left(), rowTop(k) + rowH - u, r.width(), u), QColor(255, 255, 255, 30));
    }

    const double playX = r.left() + r.width() * 0.3;
    const double pps = r.width() / std::max(1.0, m_style.rollSeconds);
    const double tLeft = t - (playX - r.left()) / pps;
    const double tRight = t + (r.right() - playX) / pps;

    p.setPen(Qt::NoPen);
    const auto& notes = m_src->notes;
    for (const auto& n : notes) {
        if (n.start > tRight) break;
        if (n.end < tLeft) continue;
        const QColor c = noteColor(n.layer);
        const double x0 = playX + (n.start - t) * pps;
        const double x1 = playX + (n.end - t) * pps;
        const double h = rowH * 0.76;
        const QRectF rect(x0, rowTop(n.key) + rowH * 0.12, std::max(2 * u, x1 - x0 - 1.5 * u), h);
        const double radius = std::min(h * 0.5, 10 * u) * m_style.noteRound / 100.0;
        const bool active = n.start <= t && t < n.end;
        const bool past = n.end <= t;
        if (active && m_style.glow) {
            for (int i = 3; i >= 1; --i) {
                p.setBrush(withAlpha(c, 0.10));
                p.drawRoundedRect(rect.adjusted(-i * 4 * u, -i * 4 * u, i * 4 * u, i * 4 * u), radius + i * 4 * u, radius + i * 4 * u);
            }
        }
        p.setBrush(active ? c.lighter(140) : withAlpha(c, past ? 0.55 : 0.88));
        p.drawRoundedRect(rect, radius, radius);
        if (active) { // the part already sung, lighter
            p.save();
            p.setClipRect(QRectF(rect.left(), rect.top(), playX - rect.left(), rect.height()), Qt::IntersectClip);
            p.setBrush(QColor(255, 255, 255, 70));
            p.drawRoundedRect(rect, radius, radius);
            p.restore();
        }
        if (!n.lyric.isEmpty() && h > 9 * u) {
            const QFont f = textFont(h * 0.62);
            const QFontMetricsF fm(f);
            if (fm.horizontalAdvance(n.lyric) + 10 * u < rect.width()) {
                p.setFont(f);
                p.setPen(withAlpha(Qt::white, active ? 1.0 : 0.8));
                p.drawText(QRectF(rect.left() + 5 * u, rect.top(), rect.width() - 5 * u, rect.height()), Qt::AlignVCenter | Qt::AlignLeft, n.lyric);
                p.setPen(Qt::NoPen);
            }
        }
    }

    // Sparks where each note begins, flying back with the roll.
    if (m_style.shows(LayerKind::Particles)) {
        constexpr double kLife = 0.9;
        for (size_t i = 0; i < notes.size(); ++i) {
            const auto& n = notes[i];
            if (n.start > t) break;
            const double age = t - n.start;
            if (age >= kLife) continue;
            const QColor c = noteColor(n.layer);
            const QPointF origin(playX, rowTop(n.key) + rowH * 0.5);
            const double fade = 1.0 - age / kLife;
            for (std::uint32_t k = 0; k < 9; ++k) {
                const std::uint32_t seed = core::showcaseSeed(static_cast<std::uint32_t>(i), k);
                const double angle = core::showcaseRandom(seed) * 2 * kPi;
                const double speed = (0.25 + 0.75 * core::showcaseRandom(seed + 1)) * rowH * 6.0;
                const double vx = std::cos(angle) * speed - pps * 0.35;
                const double vy = std::sin(angle) * speed;
                const QPointF pos = origin + QPointF(vx * age, vy * age + 0.5 * rowH * 20.0 * age * age);
                const double size = (2.5 + 4.0 * core::showcaseRandom(seed + 2)) * u * fade;
                p.setBrush(withAlpha(mix(c, Qt::white, 0.6), std::pow(fade, 1.3)));
                p.drawEllipse(pos, size, size);
            }
        }
    }

    // The playhead.
    if (m_style.glow) p.fillRect(QRectF(playX - 5 * u, r.top(), 10 * u, r.height()), QColor(255, 255, 255, 35));
    p.fillRect(QRectF(playX - 1.25 * u, r.top(), 2.5 * u, r.height()), QColor(255, 255, 255, 230));
    p.setClipping(false);
    p.setPen(QPen(QColor(255, 255, 255, 35), 1.5 * u));
    p.setBrush(Qt::NoBrush);
    p.drawPath(panel);
    p.restore();
}

void ShowcaseScene::paintLyrics(QPainter& p, const Layout& l, double t) {
    constexpr double kLead = 0.4, kHold = 1.2;
    int index = -1;
    for (int i = 0; i < static_cast<int>(m_phrases.size()); ++i) {
        if (m_phrases[static_cast<size_t>(i)].start - kLead <= t) index = i;
        else break;
    }
    if (index < 0) return;
    const auto& cur = m_phrases[static_cast<size_t>(index)];
    const bool nextStarted = index + 1 < static_cast<int>(m_phrases.size()) && m_phrases[static_cast<size_t>(index) + 1].start - kLead <= t;
    const double alpha = std::min(clamp01((t - (cur.start - kLead)) / 0.25), nextStarted ? 1.0 : clamp01((cur.end + kHold - t) / 0.3));
    if (alpha <= 0.0) return;

    const QRectF r = l.lyrics;
    const double u = l.unit;
    QFont f = textFont(67.0 * u * m_style.lyricSize / 100.0);
    QString text = QString::fromStdString(core::showcasePhraseText(cur));
    QFontMetricsF fm(f);
    const double fullWidth = fm.horizontalAdvance(text);
    if (fullWidth > r.width() * 0.94) {
        f.setPixelSize(std::max(1, static_cast<int>(f.pixelSize() * r.width() * 0.94 / fullWidth)));
        fm = QFontMetricsF(f);
    }
    const double width = fm.horizontalAdvance(text);
    const double x = r.center().x() - width / 2;
    const double baseline = r.top() + r.height() * 0.42 + fm.ascent() * 0.35;
    const QColor ink = m_style.textColor;
    const QColor hi = mix(ink, accent(), 0.5);

    p.save();
    p.setFont(f);
    if (m_style.lyricEffect == ShowcaseStyle::LyricEffect::Wipe) {
        // Where the sung part ends: whole syllables already sung, and the one being sung up to the time.
        double sungX = x;
        QString prefix;
        for (size_t i = 0; i < cur.syllables.size(); ++i) {
            const auto& s = cur.syllables[i];
            if (cur.spaced && !prefix.isEmpty()) prefix += QLatin1Char(' ');
            const double from = fm.horizontalAdvance(prefix);
            prefix += QString::fromStdString(s.text);
            const double to = fm.horizontalAdvance(prefix);
            if (t >= s.end) sungX = x + to;
            else if (t > s.start) sungX = x + from + (to - from) * clamp01((t - s.start) / std::max(0.01, s.end - s.start));
        }
        drawText(p, QPointF(x, baseline), text, withAlpha(ink, 0.55 * alpha), u);
        p.setClipRect(QRectF(x - 4 * u, r.top() - r.height(), sungX - x + 4 * u, r.height() * 3));
        if (m_style.glow) {
            p.setPen(withAlpha(accent(), 0.35 * alpha));
            for (const QPointF& d : {QPointF(-2, 0), QPointF(2, 0), QPointF(0, -2), QPointF(0, 2)}) p.drawText(QPointF(x, baseline) + d * u, text);
        }
        p.setPen(withAlpha(hi, alpha));
        p.drawText(QPointF(x, baseline), text);
        p.setClipping(false);
    } else {
        // Syllable by syllable: each one lights up as it is sung, and with Bounce, jumps.
        const bool bounce = m_style.lyricEffect == ShowcaseStyle::LyricEffect::Bounce;
        QString prefix;
        for (size_t i = 0; i < cur.syllables.size(); ++i) {
            const auto& s = cur.syllables[i];
            if (cur.spaced && !prefix.isEmpty()) prefix += QLatin1Char(' ');
            const double from = fm.horizontalAdvance(prefix);
            const QString syl = QString::fromStdString(s.text);
            prefix += syl;
            const double k = clamp01((t - s.start) / std::clamp(s.end - s.start, 0.05, 0.25));
            const double lift = bounce && t >= s.start ? std::sin(kPi * clamp01((t - s.start) / 0.3)) * 16.0 * u : 0.0;
            const QPointF at(x + from, baseline - lift);
            const QColor c = mix(withAlpha(ink, 0.55 * alpha), withAlpha(hi, alpha), k);
            if (m_style.glow && k > 0.0) {
                p.setPen(withAlpha(accent(), 0.35 * alpha * k));
                for (const QPointF& d : {QPointF(-2, 0), QPointF(2, 0), QPointF(0, -2), QPointF(0, 2)}) p.drawText(at + d * u, syl);
            }
            drawText(p, at, syl, c, u);
        }
    }

    // The next line, smaller, so the singer can be followed.
    if (index + 1 < static_cast<int>(m_phrases.size())) {
        const auto& next = m_phrases[static_cast<size_t>(index) + 1];
        if (next.start - t < 6.0 && !nextStarted) {
            QFont nf = f;
            nf.setPixelSize(std::max(1, static_cast<int>(f.pixelSize() * 0.6)));
            const QString nt = QString::fromStdString(core::showcasePhraseText(next));
            const QFontMetricsF nfm(nf);
            p.setFont(nf);
            const double nx = r.center().x() - nfm.horizontalAdvance(nt) / 2;
            drawText(p, QPointF(nx, baseline + fm.descent() + nfm.ascent() + 10 * u), nt, withAlpha(ink, 0.45 * alpha), u);
        }
    }
    p.restore();
}

void ShowcaseScene::paintTitle(QPainter& p, const Layout& l) {
    if (m_style.title.isEmpty() && m_style.subtitle.isEmpty()) return;
    const double u = l.unit;
    const QRectF r = l.title;
    const bool centered = r.width() > 0.8 * (r.left() * 2 + r.width());
    const double scale = m_style.titleSize / 100.0;
    const QFont tf = textFont(48 * u * scale);
    const QFont sf = textFont(28 * u * scale, false);
    p.save();
    double y = r.top() + QFontMetricsF(tf).ascent();
    const auto line = [&](const QString& text, const QFont& f, const QColor& c) {
        if (text.isEmpty()) return;
        const QFontMetricsF fm(f);
        const QString shown = fm.elidedText(text, Qt::ElideRight, r.width());
        p.setFont(f);
        const double x = centered ? r.center().x() - fm.horizontalAdvance(shown) / 2 : r.left();
        drawText(p, QPointF(x, y), shown, c, u);
        y += fm.height() * 1.05;
    };
    line(m_style.title, tf, m_style.textColor);
    line(m_style.subtitle, sf, withAlpha(m_style.textColor, 0.8));
    p.restore();
}

void ShowcaseScene::paintProgress(QPainter& p, const QSizeF& size, double t) {
    const double from = m_style.rangeStart;
    const double to = m_style.rangeEnd > from ? m_style.rangeEnd : m_src->duration;
    if (to <= from) return;
    const double u = std::min(size.width(), size.height()) / 1080.0;
    const QRectF bar(0, size.height() - 7 * u, size.width(), 7 * u);
    p.fillRect(bar, QColor(255, 255, 255, 40));
    p.fillRect(QRectF(bar.left(), bar.top(), bar.width() * clamp01((t - from) / (to - from)), bar.height()), accent());
}

} // namespace utau::ui

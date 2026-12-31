// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// The style of a showcase: themes, layers and what is kept in the preferences.
#include "ui/showcase/ShowcaseScene.hpp"

#include "core/formats/JsonLite.hpp"
#include "ui/showcase/ShowcaseFile.hpp"

#include <QFontDatabase>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace utau::ui {

namespace json = core::json;

namespace {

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

QSettings showcaseSettings() { return QSettings(QStringLiteral("utau-rt"), QStringLiteral("utau-rt")); }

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

} // namespace utau::ui

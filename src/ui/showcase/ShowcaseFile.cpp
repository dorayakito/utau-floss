// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/showcase/ShowcaseFile.hpp"

#include "core/formats/UflossFile.hpp"
#include "core/formats/UstParser.hpp"
#include "core/model/TempoMap.hpp"

#include <QCryptographicHash>
#include <QSettings>
#include <QStringList>
#include <QVariantMap>

#include <algorithm>
#include <array>
#include <cmath>

namespace utau::ui {

namespace json = core::json;

namespace {

using Break = core::ShowcaseSyllable::Break;

// The names of the choices in the file, in the order of their enums.
constexpr std::array kAspects{"vertical", "horizontal", "square"};
constexpr std::array kSides{"left", "center", "right"};
constexpr std::array kVisualizers{"bars", "wave", "ring"};
constexpr std::array kLyricEffects{"wipe", "fade", "bounce"};
constexpr std::array kParticles{"lights", "stars", "hearts", "snow", "petals"};
constexpr std::array kBreaks{"auto", "new", "same"};
// The same order as LayerKind.
constexpr std::array kLayerKinds{"background", "particles", "vignette", "visualizer", "singer", "pianoRoll",
                                 "lyrics",     "title",     "progress", "image",      "text"};

double finiteOr(const json::Value& v, double fallback) {
    const double x = v.numberOr(fallback);
    return std::isfinite(x) ? x : fallback;
}

int wholeOr(const json::Value& v, int fallback) {
    const double x = finiteOr(v, fallback);
    return std::abs(x) <= 1e6 ? static_cast<int>(std::lround(x)) : fallback;
}

template <class Names, class Enum>
void readChoice(const json::Value& v, const Names& names, Enum& out) {
    for (size_t i = 0; i < names.size(); ++i) {
        if (v.kind == json::Value::Kind::String && v.string == names[i]) out = static_cast<Enum>(i);
    }
}

/// The fields that are the same in both directions, visited once for writing and once for reading, so
/// that none can be written and forgotten when read. `Style` is const when writing.
template <class Style, class Visitor>
void visitFields(Style& s, Visitor& visit) {
    visit.choice("aspect", kAspects, s.aspect);
    visit.value("resolution", s.resolution);
    visit.value("framesPerSecond", s.fps);
    visit.value("rangeStartSeconds", s.rangeStart);
    visit.value("rangeEndSeconds", s.rangeEnd);
    visit.path("background", s.backgroundPath);
    visit.value("backgroundBlur", s.blur);
    visit.value("backgroundDim", s.dim);
    visit.path("singerPicture", s.portraitPath);
    visit.value("singerSizePercent", s.portraitSize);
    visit.choice("singerSide", kSides, s.portraitSide);
    visit.value("singerReacts", s.portraitReact);
    visit.value("pianoRollSeconds", s.rollSeconds);
    visit.value("pianoRollDim", s.rollOpacity);
    visit.value("noteRoundness", s.noteRound);
    visit.value("lyricSizePercent", s.lyricSize);
    visit.choice("lyricEffect", kLyricEffects, s.lyricEffect);
    visit.choice("visualizer", kVisualizers, s.visualizer);
    visit.value("visualizerBars", s.bars);
    visit.choice("particleShape", kParticles, s.particleShape);
    visit.value("particleAmountPercent", s.particleAmount);
    visit.value("glow", s.glow);
    visit.value("vignette", s.vignette);
    visit.text("theme", s.theme);
    visit.value("customColors", s.customColors);
    visit.color("accentColor", s.accentColor);
    visit.color("backgroundColor", s.secondColor);
    visit.color("textColor", s.textColor);
    visit.text("font", s.font);
    visit.value("titleSizePercent", s.titleSize);
    visit.value("textOutline", s.outline);
}

/// Writes what differs from the defaults, which are visited first.
struct Writer {
    json::Value& out;
    const std::string& folder;

    template <class T> void value(const char* key, const T& v) { out.object[key] = json::of(v); }
    template <class Names, class Enum> void choice(const char* key, const Names& names, const Enum& v) {
        out.object[key] = json::of(names[static_cast<size_t>(v)]);
    }
    void text(const char* key, const QString& v) { out.object[key] = json::of(v.toStdString()); }
    void path(const char* key, const QString& v) { out.object[key] = json::of(core::pathForFile(v.toStdString(), folder)); }
    void color(const char* key, const QColor& v) { out.object[key] = json::of(v.name().toStdString()); }
};

struct Reader {
    const json::Value& in;
    const std::string& folder;

    void value(const char* key, bool& v) { v = in[key].boolOr(v); }
    void value(const char* key, double& v) {
        const double x = in[key].numberOr(v);
        if (std::isfinite(x)) v = x;
    }
    void value(const char* key, int& v) {
        const double x = in[key].numberOr(v);
        if (std::abs(x) <= 1e6) v = static_cast<int>(std::lround(x)); // false for NaN too
    }
    template <class Names, class Enum> void choice(const char* key, const Names& names, Enum& v) { readChoice(in[key], names, v); }
    void text(const char* key, QString& v) {
        if (in[key].kind == json::Value::Kind::String) v = QString::fromStdString(in[key].string);
    }
    void path(const char* key, QString& v) { v = QString::fromStdString(core::pathFromFile(in[key].stringOr({}), folder)); }
    void color(const char* key, QColor& v) {
        const QColor c(QString::fromStdString(in[key].stringOr({})));
        if (c.isValid()) v = c;
    }
};

QString editsKey(const char* group, const QString& path) {
    return QLatin1String(group) + QLatin1Char('/') +
           QString::fromLatin1(QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha1).toHex());
}

} // namespace

json::Value layersToJson(const std::vector<ShowcaseLayer>& layers, const std::string& folder) {
    json::Value list;
    list.kind = json::Value::Kind::Array;
    for (const ShowcaseLayer& layer : layers) {
        // What has its default value is left out, as in the rest of the file.
        ShowcaseLayer d;
        d.kind = layer.kind;
        json::Value item;
        item.kind = json::Value::Kind::Object;
        item.object["kind"] = json::of(kLayerKinds[static_cast<size_t>(layer.kind)]);
        if (!layer.name.isEmpty()) item.object["name"] = json::of(layer.name.toStdString());
        if (layer.visible != d.visible) item.object["visible"] = json::of(layer.visible);
        if (layer.locked != d.locked) item.object["locked"] = json::of(layer.locked);
        if (layer.opacity != d.opacity) item.object["opacityPercent"] = json::of(layer.opacity);
        if (layer.start != d.start) item.object["startSeconds"] = json::of(layer.start);
        if (layer.end != d.end) item.object["endSeconds"] = json::of(layer.end);
        if (layer.offsetX != d.offsetX) item.object["offsetXPercent"] = json::of(layer.offsetX);
        if (layer.offsetY != d.offsetY) item.object["offsetYPercent"] = json::of(layer.offsetY);
        if (layer.scale != d.scale) item.object["scalePercent"] = json::of(layer.scale);
        if (!layer.path.isEmpty()) item.object["path"] = json::of(core::pathForFile(layer.path.toStdString(), folder));
        if (!layer.text.isEmpty()) item.object["text"] = json::of(layer.text.toStdString());
        if (layer.color.isValid()) item.object["color"] = json::of(layer.color.name().toStdString());
        list.array.push_back(std::move(item));
    }
    return list;
}

std::vector<ShowcaseLayer> layersFromJson(const json::Value& list, const std::string& folder) {
    std::vector<ShowcaseLayer> out;
    // Room is left for the built-in ones, which are always in the stack.
    size_t room = ShowcaseStyle::kMaxLayers - ShowcaseStyle::defaultLayers(ShowcaseStyle::Visualizer::Bars).size();
    for (const json::Value& item : list.array) {
        const std::string id = item["kind"].stringOr({});
        const auto kind = std::find(kLayerKinds.begin(), kLayerKinds.end(), id);
        if (kind == kLayerKinds.end()) continue; // a kind from a newer version: not drawn
        ShowcaseLayer layer;
        layer.kind = static_cast<LayerKind>(kind - kLayerKinds.begin());
        const bool repeated = std::any_of(out.begin(), out.end(), [&layer](const ShowcaseLayer& o) { return o.kind == layer.kind; });
        if (layer.builtIn() ? repeated : room == 0) continue;
        if (!layer.builtIn()) --room;
        layer.name = QString::fromStdString(item["name"].stringOr({}));
        layer.visible = item["visible"].boolOr(true);
        layer.locked = item["locked"].boolOr(false);
        layer.opacity = wholeOr(item["opacityPercent"], layer.opacity);
        layer.start = finiteOr(item["startSeconds"], layer.start);
        layer.end = finiteOr(item["endSeconds"], layer.end);
        layer.offsetX = finiteOr(item["offsetXPercent"], layer.offsetX);
        layer.offsetY = finiteOr(item["offsetYPercent"], layer.offsetY);
        layer.scale = wholeOr(item["scalePercent"], layer.scale);
        layer.path = QString::fromStdString(core::pathFromFile(item["path"].stringOr({}), folder));
        layer.text = QString::fromStdString(item["text"].stringOr({}));
        layer.color = QColor(QString::fromStdString(item["color"].stringOr({})));
        out.push_back(std::move(layer));
    }
    // A built-in kind the file does not name is in the stack, hidden: the list says what shows.
    for (size_t i = 0; i < kLayerKinds.size(); ++i) {
        const auto kind = static_cast<LayerKind>(i);
        if (kind == LayerKind::Image || kind == LayerKind::Text) continue;
        if (std::any_of(out.begin(), out.end(), [kind](const ShowcaseLayer& o) { return o.kind == kind; })) continue;
        ShowcaseLayer layer;
        layer.kind = kind;
        layer.visible = false;
        out.push_back(layer);
    }
    return out;
}

json::Value showcaseToJson(const ShowcaseStyle& style, const std::string& folder) {
    json::Value out, defaults;
    out.kind = defaults.kind = json::Value::Kind::Object;
    Writer write{out, folder}, writeDefaults{defaults, folder};
    static const ShowcaseStyle kDefaults;
    visitFields(style, write);
    visitFields(kDefaults, writeDefaults);
    std::erase_if(out.object, [&defaults](const auto& field) { return field.second == defaults.object[field.first]; });

    if (style.ownTitle) out.object["title"] = json::of(style.title.toStdString());
    if (style.ownSubtitle) out.object["subtitle"] = json::of(style.subtitle.toStdString());
    if (style.lyricLayer >= 0) out.object["lyricTrack"] = json::of(style.lyricLayer);
    if (style.layers != ShowcaseStyle::defaultLayers(style.visualizer)) out.object["layers"] = layersToJson(style.layers, folder);

    struct Edit {
        int layer, tick, key;
        const ShowcaseLyricEdit* edit;
        auto place() const { return std::array{layer, tick, key}; }
    };
    std::vector<Edit> edits;
    for (auto it = style.lyricEdits.cbegin(); it != style.lyricEdits.cend(); ++it) {
        const QStringList id = it.key().split(QLatin1Char(':'));
        if (id.size() == 3) edits.push_back({id[0].toInt(), id[1].toInt(), id[2].toInt(), &it.value()});
    }
    if (!edits.empty()) {
        // By time: the same edits always give the same file.
        std::sort(edits.begin(), edits.end(), [](const Edit& a, const Edit& b) { return a.place() < b.place(); });
        json::Value& list = out.object["lyricEdits"];
        list.kind = json::Value::Kind::Array;
        for (const Edit& e : edits) {
            json::Value item;
            item.kind = json::Value::Kind::Object;
            item.object["track"] = json::of(e.layer);
            item.object["tick"] = json::of(e.tick);
            item.object["key"] = json::of(e.key);
            item.object["text"] = json::of(e.edit->text.toStdString());
            if (e.edit->lineBreak != Break::Auto) item.object["line"] = json::of(kBreaks[static_cast<size_t>(e.edit->lineBreak)]);
            list.array.push_back(std::move(item));
        }
    }
    return out;
}

ShowcaseStyle showcaseFromJson(const json::Value& v, const std::string& folder) {
    ShowcaseStyle s;
    Reader read{v, folder};
    visitFields(s, read);
    s.ownTitle = v["title"].kind == json::Value::Kind::String;
    s.title = QString::fromStdString(v["title"].stringOr({}));
    s.ownSubtitle = v["subtitle"].kind == json::Value::Kind::String;
    s.subtitle = QString::fromStdString(v["subtitle"].stringOr({}));
    read.value("lyricTrack", s.lyricLayer);
    if (v["layers"].kind == json::Value::Kind::Array) {
        s.layers = layersFromJson(v["layers"], folder);
    } else {
        // Before layers, each of these was a switch.
        s.layers = ShowcaseStyle::defaultLayers(s.visualizer);
        s.setShown(LayerKind::Singer, v["singer"].boolOr(true));
        s.setShown(LayerKind::PianoRoll, v["pianoRoll"].boolOr(true));
        s.setShown(LayerKind::Lyrics, v["lyrics"].boolOr(true));
        s.setShown(LayerKind::Particles, v["particles"].boolOr(true));
        s.setShown(LayerKind::Progress, v["progressBar"].boolOr(true));
        if (v["visualizer"].kind == json::Value::Kind::String && v["visualizer"].string == "off") s.setShown(LayerKind::Visualizer, false);
    }
    const auto whole = [](const json::Value& n, double hi) {
        const double x = n.numberOr(-1.0);
        return x >= 0.0 && x <= hi ? static_cast<int>(std::lround(x)) : -1;
    };
    for (const json::Value& item : v["lyricEdits"].array) {
        const int track = whole(item["track"], static_cast<double>(core::kMaxUstTracks)), tick = whole(item["tick"], core::kMaxUstTick),
                  key = whole(item["key"], 127);
        if (track < 0 || tick < 0 || key < 0) continue;
        ShowcaseLyricEdit edit;
        edit.text = QString::fromStdString(item["text"].stringOr({}));
        readChoice(item["line"], kBreaks, edit.lineBreak);
        s.lyricEdits.insert(ShowcaseSource::noteId(track, tick, key), edit);
    }
    s.limit();
    return s;
}

ShowcaseLyricEdits loadLyricEdits(const QString& path, const core::Project& project) {
    ShowcaseLyricEdits edits;
    if (path.isEmpty()) return edits;
    const QSettings qs = showcaseSettings();
    const auto read = [&edits](const QVariantMap& map, const auto& idOf) {
        for (auto it = map.cbegin(); it != map.cend(); ++it) {
            const QStringList v = it.value().toStringList(); // line break, text
            const QString id = idOf(it.key());
            if (v.size() == 2 && !id.isEmpty()) edits.insert(id, {v[1], static_cast<Break>(std::clamp(v[0].toInt(), 0, 2))});
        }
    };
    const QString key = editsKey("showcaseEdits", path);
    if (qs.contains(key)) {
        read(qs.value(key).toMap(), [](const QString& id) { return id; });
        return edits;
    }
    // Up to rc.4 a note was known by its time in milliseconds.
    const QVariantMap old = qs.value(editsKey("showcaseLyrics", path)).toMap();
    if (old.isEmpty()) return edits;
    QHash<QString, QString> ids;
    const core::TempoMap tempo = core::tempoMapOf(project);
    for (size_t i = 0; i < project.tracks.size(); ++i) {
        for (const core::Note& n : project.tracks[i].notes) {
            const int layer = static_cast<int>(i);
            ids.insert(QStringLiteral("%1:%2:%3").arg(layer).arg(std::llround(tempo.secondsAt(n.startTick) * 1000.0)).arg(n.noteNum),
                       ShowcaseSource::noteId(layer, n.startTick, n.noteNum));
        }
    }
    read(old, [&ids](const QString& id) { return ids.value(id); });
    return edits;
}

void saveLyricEdits(const QString& path, const ShowcaseLyricEdits& edits) {
    if (path.isEmpty()) return;
    QSettings qs = showcaseSettings();
    QVariantMap map;
    for (auto it = edits.cbegin(); it != edits.cend(); ++it) {
        map.insert(it.key(), QStringList{QString::number(static_cast<int>(it->lineBreak)), it->text});
    }
    qs.remove(editsKey("showcaseLyrics", path)); // the old form of the same edits
    if (map.isEmpty()) qs.remove(editsKey("showcaseEdits", path));
    else qs.setValue(editsKey("showcaseEdits", path), map);
}

void moveOldPreferences(const QSettings& old) {
    QSettings qs = showcaseSettings();
    const QString done = QStringLiteral("showcase/moved");
    if (qs.contains(done)) return;
    for (const QString& key : old.allKeys()) {
        const bool ours = key.startsWith(QLatin1String("showcase/")) || key.startsWith(QLatin1String("showcaseLyrics/")) ||
                          key == QLatin1String("oto/frqMethod");
        if (ours && !qs.contains(key)) qs.setValue(key, old.value(key));
    }
    qs.setValue(done, true);
}

} // namespace utau::ui

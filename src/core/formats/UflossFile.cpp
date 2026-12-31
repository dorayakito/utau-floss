// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/formats/UflossFile.hpp"

#include "core/formats/UstParser.hpp" // the limits, the same for both project files
#include "core/model/LayerColors.hpp"
#include "core/model/TempoMap.hpp"
#include "core/system/AtomicFile.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <exception>
#include <fstream>
#include <string_view>
#include <utility>

namespace utau::core {

namespace {

constexpr const char* kDamaged = "The file is damaged or not in the format its name says.";
constexpr const char* kNewer = "This project was saved by a newer version of the program. Update UTAU FLOSS to open it.";
constexpr const char* kTooLarge = "The project is too large to open.";

bool isRest(const std::string& lyric) { return lyric == "R" || lyric == "r"; }

bool isAbsolute(std::string_view path) {
    if (path.empty()) return false;
    if (path.front() == '/' || path.front() == '\\') return true;
    return path.size() > 2 && std::isalpha(static_cast<unsigned char>(path[0])) && path[1] == ':' &&
           (path[2] == '/' || path[2] == '\\');
}

std::string withSlashes(std::string path) {
#if defined(_WIN32)
    std::replace(path.begin(), path.end(), '\\', '/');
#endif
    return path;
}

std::string folderOf(const std::string& filePath) {
    const std::string path = withSlashes(filePath);
    const auto slash = path.rfind('/');
    if (slash == std::string::npos) return ".";
    return slash == 0 ? "/" : path.substr(0, slash);
}

// ---- Writing

using json::numberText;
using json::quoted;

/// The members of an object in the order they are added. A value equal to its default is not written.
class Members {
public:
    void raw(const char* key, const std::string& text) {
        if (!m_text.empty()) m_text += ", ";
        m_text += '"';
        m_text += key;
        m_text += "\": ";
        m_text += text;
    }
    void number(const char* key, double v) { raw(key, numberText(v)); }
    void number(const char* key, double v, double fallback) {
        if (v != fallback) number(key, v);
    }
    void text(const char* key, const std::string& v) {
        if (!v.empty()) raw(key, quoted(v));
    }
    void flag(const char* key, bool v, bool fallback) {
        if (v != fallback) raw(key, v ? "true" : "false");
    }
    /// An object, left out when nothing was written in it.
    void object(const char* key, const Members& m) {
        if (!m.m_text.empty()) raw(key, m.braced());
    }
    std::string braced() const { return m_text.empty() ? "{}" : "{ " + m_text + " }"; }

private:
    std::string m_text;
};

template <class List, class Fn>
std::string arrayText(const List& items, Fn text) {
    std::string out = "[";
    for (const auto& item : items) {
        if (out.size() > 1) out += ", ";
        out += text(item);
    }
    return out + "]";
}

const char* shapeName(PitchCurveType type) {
    switch (type) {
    case PitchCurveType::Linear: return "linear";
    case PitchCurveType::R: return "r";
    case PitchCurveType::J: return "j";
    case PitchCurveType::S: break;
    }
    return "s";
}

std::string noteText(const Note& n) {
    static const Note d{};
    Members m;
    m.number("tick", n.startTick);
    m.number("length", n.lengthTicks);
    m.number("key", n.noteNum);
    m.raw("lyric", quoted(n.lyric));
    m.number("intensity", n.intensity, d.intensity);
    m.number("modulation", n.modulation, d.modulation);
    m.number("velocity", n.velocity, d.velocity);
    m.text("flags", n.flags);
    m.text("voiceColor", n.voiceColor);
    m.text("transitionAlias", n.transitionAlias);
    m.number("toneKey", n.toneNote, d.toneNote);
    m.text("phonemizer", n.phonemizer);
    m.number("consonantPercent", n.consonantStretch, d.consonantStretch);
    m.number("vowelPercent", n.vowelStretch, d.vowelStretch);
    if (!n.partStretch.empty()) {
        m.raw("parts", arrayText(n.partStretch, [](const auto& item) {
            Members part;
            part.number("part", item.first);
            part.number("consonantPercent", item.second.consonant, 100);
            part.number("vowelPercent", item.second.vowel, 100);
            return part.braced();
        }));
    }
    if (n.preUtteranceOverrideMs) m.number("preutteranceMs", *n.preUtteranceOverrideMs);
    if (n.voiceOverlapOverrideMs) m.number("overlapMs", *n.voiceOverlapOverrideMs);
    m.number("startPointMs", n.stpMs, d.stpMs);
    m.number("portamentoMs", n.portamentoMs, d.portamentoMs);

    Members pitch;
    pitch.number("startMs", n.pbsTimeMs, d.pbsTimeMs);
    pitch.number("startSemitones", n.pbsPitchSemis, d.pbsPitchSemis);
    if (!n.pitchPoints.empty()) {
        pitch.raw("points", arrayText(n.pitchPoints, [](const PitchControlPoint& p) {
            Members point;
            point.number("widthMs", p.widthMs);
            point.number("semitones", p.pitchOffsetSemis, 0.0);
            if (p.curveType != PitchCurveType::S) point.text("shape", shapeName(p.curveType));
            return point.braced();
        }));
    }
    m.object("pitch", pitch);

    Members bend;
    bend.number("startMs", n.pbStartMs, d.pbStartMs);
    if (!n.pitchBend.empty()) bend.raw("cents", arrayText(n.pitchBend, numberText));
    m.object("pitchBend", bend);

    Members vibrato;
    vibrato.number("lengthPercent", n.vibratoLengthPct, d.vibratoLengthPct);
    vibrato.number("periodMs", n.vibratoPeriodMs, d.vibratoPeriodMs);
    vibrato.number("depthCents", n.vibratoDepthCents, d.vibratoDepthCents);
    vibrato.number("fadeInPercent", n.vbrFadeInPct, d.vbrFadeInPct);
    vibrato.number("fadeOutPercent", n.vbrFadeOutPct, d.vbrFadeOutPct);
    vibrato.number("phasePercent", n.vbrPhasePct, d.vbrPhasePct);
    vibrato.number("offsetPercent", n.vbrPitchOffsetPct, d.vbrPitchOffsetPct);
    vibrato.number("volumePercent", n.vibratoVolLinkPct, d.vibratoVolLinkPct);
    m.object("vibrato", vibrato);

    const Envelope& e = n.envelope;
    const Envelope& de = d.envelope;
    Members envelope;
    envelope.number("p1Ms", e.p1, de.p1);
    envelope.number("p2Ms", e.p2, de.p2);
    envelope.number("p3Ms", e.p3, de.p3);
    envelope.number("p4Ms", e.p4, de.p4);
    envelope.number("p5Ms", e.p5, de.p5);
    envelope.number("v1Percent", e.v1, de.v1);
    envelope.number("v2Percent", e.v2, de.v2);
    envelope.number("v3Percent", e.v3, de.v3);
    envelope.number("v4Percent", e.v4, de.v4);
    envelope.number("v5Percent", e.v5, de.v5);
    m.object("envelope", envelope);

    Members curves;
    const auto curve = [&curves](const char* key, const std::vector<ValuePoint>& points) {
        if (points.empty()) return;
        curves.raw(key, arrayText(points, [](const ValuePoint& p) {
            return "[" + numberText(p.offsetMs) + ", " + numberText(p.value) + "]";
        }));
    };
    curve("intensity", n.intensityCurve);
    curve("modulation", n.modulationCurve);
    curve("vibratoCents", n.vibratoCurve);
    curve("tension", n.tensionCurve);
    curve("nasality", n.nasalityCurve);
    curve("growl", n.growlCurve);
    m.object("curves", curves);
    return m.braced();
}

std::string effectText(const EffectSlot& fx) {
    Members m;
    m.text("kind", fx.kind);
    m.text("name", fx.name);
    m.flag("bypassed", fx.bypass, false);
    if (!fx.params.empty()) {
        m.raw("params", arrayText(fx.params, [](const auto& p) {
            Members param;
            param.raw("id", quoted(p.first));
            param.number("value", p.second);
            return param.braced();
        }));
    }
    m.text("state", fx.state);
    return m.braced();
}

/// Items one per line, so that a change to a note is one line in a comparison of two versions.
template <class List, class Fn>
std::string lines(const List& items, int indent, Fn text) {
    std::string out = "[";
    const std::string margin(static_cast<size_t>(indent), ' ');
    bool first = true;
    for (const auto& item : items) {
        out += first ? "\n" : ",\n";
        out += margin + "  " + text(item);
        first = false;
    }
    return first ? "[]" : out + "\n" + margin + "]";
}

/// Members one per line.
std::string block(const std::vector<std::pair<std::string, std::string>>& members, int indent) {
    const std::string margin(static_cast<size_t>(indent), ' ');
    std::string out = "{";
    const char* separator = "\n";
    for (const auto& [key, text] : members) {
        out += separator + margin + "  \"" + key + "\": " + text;
        separator = ",\n";
    }
    return out + "\n" + margin + "}";
}

// ---- Reading

/// A finite number within reason, so that no absurd value reaches pitch or time arithmetic.
double finite(const json::Value& v, double fallback) {
    const double x = v.numberOr(fallback);
    return std::isfinite(x) && std::abs(x) <= 1e6 ? x : fallback;
}
double within(const json::Value& v, double fallback, double lo, double hi) { return std::clamp(finite(v, fallback), lo, hi); }
int whole(const json::Value& v, int fallback, int lo, int hi) {
    return static_cast<int>(std::lround(within(v, fallback, lo, hi)));
}
/// One line: a .ust, which has a line per field, must be able to keep it too.
std::string line(const json::Value& v, const std::string& fallback = {}) {
    std::string s = v.stringOr(fallback);
    for (char& c : s) {
        if (c == '\n' || c == '\r' || c == '\0') c = ' ';
    }
    return s;
}

void readCurve(const json::Value& v, std::vector<ValuePoint>& out, double lo, double hi) {
    for (const json::Value& pair : v.array) {
        if (pair.at(0).kind != json::Value::Kind::Number || pair.at(1).kind != json::Value::Kind::Number) continue;
        const double at = finite(pair.at(0), 0.0);
        if (out.empty() || at >= out.back().offsetMs) out.push_back({at, within(pair.at(1), 0.0, lo, hi)});
    }
}

PitchCurveType shapeOf(const std::string& name) {
    if (name == "linear") return PitchCurveType::Linear;
    if (name == "r") return PitchCurveType::R;
    if (name == "j") return PitchCurveType::J;
    return PitchCurveType::S;
}

/// The fields of a note other than its time.
std::vector<EffectSlot> readEffects(const json::Value& v) {
    std::vector<EffectSlot> out;
    for (const json::Value& f : v.array) {
        EffectSlot fx;
        fx.kind = line(f["kind"]);
        if (fx.kind.empty() || out.size() >= 64) continue;
        fx.name = line(f["name"]);
        fx.bypass = f["bypassed"].boolOr(false);
        for (const json::Value& param : f["params"].array) {
            std::string id = line(param["id"]);
            if (!id.empty()) fx.params.emplace_back(std::move(id), finite(param["value"], 0.0));
        }
        fx.state = line(f["state"]);
        out.push_back(std::move(fx));
    }
    return out;
}

Note readNote(const json::Value& v) {
    Note n;
    n.noteNum = whole(v["key"], n.noteNum, 0, 127);
    n.lyric = line(v["lyric"], n.lyric);
    n.intensity = whole(v["intensity"], n.intensity, 0, 200);
    n.modulation = whole(v["modulation"], n.modulation, -200, 200);
    n.velocity = whole(v["velocity"], n.velocity, 0, 200);
    n.flags = line(v["flags"]);
    n.voiceColor = line(v["voiceColor"]);
    n.transitionAlias = line(v["transitionAlias"]);
    n.toneNote = whole(v["toneKey"], n.toneNote, -1, 127);
    n.phonemizer = line(v["phonemizer"]);
    n.consonantStretch = whole(v["consonantPercent"], n.consonantStretch, kMinPhonemeStretch, kMaxPhonemeStretch);
    n.vowelStretch = whole(v["vowelPercent"], n.vowelStretch, kMinPhonemeStretch, kMaxPhonemeStretch);
    for (const json::Value& p : v["parts"].array) {
        const int part = whole(p["part"], 0, -1000000, 1000000);
        const PartStretch stretch{whole(p["consonantPercent"], 100, kMinPhonemeStretch, kMaxPhonemeStretch),
                                  whole(p["vowelPercent"], 100, kMinPhonemeStretch, kMaxPhonemeStretch)};
        if (part != 0 && stretch != PartStretch{}) n.partStretch[part] = stretch;
    }
    if (v["preutteranceMs"].kind == json::Value::Kind::Number) n.preUtteranceOverrideMs = finite(v["preutteranceMs"], 0.0);
    if (v["overlapMs"].kind == json::Value::Kind::Number) n.voiceOverlapOverrideMs = finite(v["overlapMs"], 0.0);
    n.stpMs = finite(v["startPointMs"], n.stpMs);
    n.portamentoMs = within(v["portamentoMs"], n.portamentoMs, 0.0, 500.0);

    const json::Value& pitch = v["pitch"];
    n.pbsTimeMs = finite(pitch["startMs"], n.pbsTimeMs);
    n.pbsPitchSemis = finite(pitch["startSemitones"], n.pbsPitchSemis);
    for (const json::Value& p : pitch["points"].array) {
        n.pitchPoints.push_back({std::max(0.0, finite(p["widthMs"], 0.0)), finite(p["semitones"], 0.0),
                                 shapeOf(p["shape"].stringOr("s"))});
    }
    const json::Value& bend = v["pitchBend"];
    n.pbStartMs = finite(bend["startMs"], n.pbStartMs);
    for (const json::Value& cents : bend["cents"].array) n.pitchBend.push_back(finite(cents, 0.0));

    const json::Value& vibrato = v["vibrato"];
    n.vibratoLengthPct = finite(vibrato["lengthPercent"], n.vibratoLengthPct);
    n.vibratoPeriodMs = finite(vibrato["periodMs"], n.vibratoPeriodMs);
    n.vibratoDepthCents = finite(vibrato["depthCents"], n.vibratoDepthCents);
    n.vbrFadeInPct = finite(vibrato["fadeInPercent"], n.vbrFadeInPct);
    n.vbrFadeOutPct = finite(vibrato["fadeOutPercent"], n.vbrFadeOutPct);
    n.vbrPhasePct = finite(vibrato["phasePercent"], n.vbrPhasePct);
    n.vbrPitchOffsetPct = finite(vibrato["offsetPercent"], n.vbrPitchOffsetPct);
    n.vibratoVolLinkPct = within(vibrato["volumePercent"], n.vibratoVolLinkPct, -100.0, 100.0);

    const json::Value& envelope = v["envelope"];
    Envelope& e = n.envelope;
    e.p1 = finite(envelope["p1Ms"], e.p1);
    e.p2 = finite(envelope["p2Ms"], e.p2);
    e.p3 = finite(envelope["p3Ms"], e.p3);
    e.p4 = finite(envelope["p4Ms"], e.p4);
    e.p5 = finite(envelope["p5Ms"], e.p5);
    e.v1 = finite(envelope["v1Percent"], e.v1);
    e.v2 = finite(envelope["v2Percent"], e.v2);
    e.v3 = finite(envelope["v3Percent"], e.v3);
    e.v4 = finite(envelope["v4Percent"], e.v4);
    e.v5 = finite(envelope["v5Percent"], e.v5);

    const json::Value& curves = v["curves"];
    readCurve(curves["intensity"], n.intensityCurve, 0.0, 200.0);
    readCurve(curves["modulation"], n.modulationCurve, 0.0, 200.0);
    readCurve(curves["vibratoCents"], n.vibratoCurve, 0.0, 100.0);
    readCurve(curves["tension"], n.tensionCurve, -100.0, 100.0);
    readCurve(curves["nasality"], n.nasalityCurve, 0.0, 100.0);
    readCurve(curves["growl"], n.growlCurve, 0.0, 100.0);
    return n;
}

} // namespace

std::string pathForFile(const std::string& path, const std::string& folder) {
    if (folder.empty() || !isAbsolute(path)) return path;
    const std::string whole = withSlashes(path);
    std::string base = withSlashes(folder);
    if (base.back() != '/') base += '/';
    if (whole.size() <= base.size() || whole.compare(0, base.size(), base) != 0) return path;
    return whole.substr(base.size());
}

std::string pathFromFile(const std::string& path, const std::string& folder) {
    if (path.empty() || folder.empty() || isAbsolute(path)) return path;
    const std::string base = withSlashes(folder);
    return base.back() == '/' ? base + path : base + "/" + path;
}

std::string serializeUfloss(const UflossDocument& doc, const std::string& folder) {
    static const std::vector<Track> kFallback{Track{}};
    const Project& project = doc.project;
    const std::vector<Track>& tracks = project.tracks.empty() ? kFallback : project.tracks;
    if (tracks.size() > kMaxUstTracks) return {};

    using Lines = std::vector<std::pair<std::string, std::string>>;
    const auto addText = [](Lines& to, const char* key, const std::string& value) {
        if (!value.empty()) to.emplace_back(key, quoted(value));
    };
    const auto addSinger = [&](Lines& to, const std::string& dir) {
        if (dir.empty()) return;
        Members singer;
        if (const auto it = doc.singerNames.find(dir); it != doc.singerNames.end()) singer.text("name", it->second);
        singer.text("path", pathForFile(dir, folder));
        to.emplace_back("singer", singer.braced());
    };

    size_t noteCount = 0;
    std::string trackList = "[";
    for (const Track& t : tracks) {
        const Track d{};
        std::vector<const Note*> notes;
        for (const Note& n : t.notes) {
            if (isRest(n.lyric)) continue; // silence is where there is no note
            if (n.startTick < 0 || n.lengthTicks < 1 || n.lengthTicks > kMaxUstTick - n.startTick) return {};
            notes.push_back(&n);
        }
        noteCount += notes.size();
        if (noteCount > static_cast<size_t>(kMaxUstSections)) return {};
        std::stable_sort(notes.begin(), notes.end(), [](const Note* a, const Note* b) { return a->startTick < b->startTick; });

        Lines m;
        m.emplace_back("name", quoted(t.name));
        m.emplace_back("color", quoted(t.color));
        addSinger(m, t.voiceDir);
        addText(m, "flags", t.globalFlags);
        addText(m, "phonemizer", t.phonemizer);
        if (t.volume != d.volume) m.emplace_back("volume", numberText(t.volume));
        if (t.pan != d.pan) m.emplace_back("pan", numberText(t.pan));
        if (t.opacity != d.opacity) m.emplace_back("opacity", numberText(t.opacity));
        if (t.muted) m.emplace_back("muted", "true");
        if (t.solo) m.emplace_back("solo", "true");
        if (!t.visible) m.emplace_back("visible", "false");
        if (!t.effects.empty()) m.emplace_back("effects", lines(t.effects, 8, effectText));
        m.emplace_back("notes", lines(notes, 8, [](const Note* n) { return noteText(*n); }));
        trackList += (trackList.size() > 1 ? ",\n      " : "\n      ") + block(m, 6);
    }
    trackList += "\n    ]";

    std::vector<TempoChange> tempos{{0, project.tempo}};
    tempos.insert(tempos.end(), project.tempoChanges.begin(), project.tempoChanges.end());
    std::vector<BackingTrack> backings;
    for (const BackingTrack& b : project.backings) {
        if (!b.path.empty() && backings.size() < kMaxBackings) backings.push_back(b);
    }

    Lines m;
    m.emplace_back("name", quoted(project.name));
    m.emplace_back("ticksPerBeat", std::to_string(kTicksPerBeat));
    m.emplace_back("tempos", lines(tempos, 4, [](const TempoChange& t) {
        Members tempo;
        tempo.number("tick", t.tick);
        tempo.number("bpm", t.bpm);
        return tempo.braced();
    }));
    addSinger(m, project.voiceDir);
    addText(m, "flags", project.globalFlags);
    addText(m, "phonemizer", project.phonemizer);
    if (!project.mode2) m.emplace_back("pitchMode", "\"bend\"");
    if (project.activeTrackIndex > 0 && project.activeTrackIndex < static_cast<int>(tracks.size())) {
        m.emplace_back("activeTrack", std::to_string(project.activeTrackIndex));
    }
    m.emplace_back("tracks", trackList);
    if (!backings.empty()) {
        m.emplace_back("backings", lines(backings, 4, [&folder](const BackingTrack& b) {
            Members backing;
            backing.text("path", pathForFile(b.path, folder));
            backing.number("offsetMs", b.offsetMs, 0.0);
            backing.number("gainDb", b.gainDb, 0.0);
            backing.flag("muted", b.muted, false);
            if (!b.effects.empty()) backing.raw("effects", arrayText(b.effects, effectText));
            return backing.braced();
        }));
    }

    Lines root;
    root.emplace_back("format", "\"ufloss\"");
    root.emplace_back("formatVersion", std::to_string(kUflossVersion));
    addText(root, "generator", doc.generator);
    root.emplace_back("project", block(m, 2));
    if (doc.showcase.isObject()) root.emplace_back("showcase", json::dump(doc.showcase, 2));
    std::string text = block(root, 0) + "\n";
    return text.size() > kMaxUstBytes ? std::string() : text;
}

bool parseUfloss(const std::string& text, const std::string& folder, UflossDocument& out, std::string& error) {
    if (text.size() > kMaxUstBytes) {
        error = kTooLarge;
        return false;
    }
    json::Value root;
    std::string detail;
    // A byte order mark, which some editors add, is not JSON.
    const bool mark = text.compare(0, 3, "\xEF\xBB\xBF") == 0;
    if (!json::parse(mark ? text.substr(3) : text, root, detail) || root["format"].stringOr({}) != "ufloss") {
        error = kDamaged;
        return false;
    }
    if (root["formatVersion"].numberOr(0) > kUflossVersion) {
        error = kNewer;
        return false;
    }
    const json::Value& p = root["project"];
    if (root["formatVersion"].numberOr(0) < 1 || !p.isObject()) {
        error = kDamaged;
        return false;
    }

    UflossDocument doc;
    doc.generator = line(root["generator"]);
    if (root["showcase"].isObject()) doc.showcase = root["showcase"];
    Project& project = doc.project;
    project.name = line(p["name"], project.name);
    project.globalFlags = line(p["flags"]);
    project.phonemizer = line(p["phonemizer"]);
    project.mode2 = p["pitchMode"].stringOr("points") != "bend";
    const auto readSinger = [&](const json::Value& v, std::string& dir) {
        dir = pathFromFile(line(v["path"]), folder);
        if (const std::string name = line(v["name"]); !dir.empty() && !name.empty()) doc.singerNames[dir] = name;
    };
    readSinger(p["singer"], project.voiceDir);

    // Another program can count a quarter note in other steps: its ticks are brought to this program's.
    const double steps = p["ticksPerBeat"].numberOr(kTicksPerBeat);
    if (!(steps >= 1.0 && steps <= 1e6)) {
        error = kDamaged;
        return false;
    }
    const double scale = kTicksPerBeat / steps;
    // -1: not a time a project can have.
    const auto tickOf = [scale](double ticks) {
        const double t = std::round(ticks * scale);
        return t >= 0.0 && t <= kMaxUstTick ? static_cast<int>(t) : -1;
    };

    // The showcase finds its edited lyrics by the tick of the note.
    if (auto edits = doc.showcase.object.find("lyricEdits"); scale != 1.0 && edits != doc.showcase.object.end()) {
        for (json::Value& edit : edits->second.array) {
            if (edit["tick"].kind == json::Value::Kind::Number) edit.object["tick"] = json::of(tickOf(edit["tick"].number));
        }
    }

    std::vector<TempoChange> changes;
    for (const json::Value& t : p["tempos"].array) {
        const int tick = tickOf(t["tick"].numberOr(0.0));
        const double bpm = t["bpm"].numberOr(0.0);
        if (tick < 0 || !(bpm > 0.0 && bpm <= 1000.0)) continue;
        if (tick == 0) project.tempo = bpm;
        else changes.push_back({tick, bpm});
    }
    project.tempoChanges = normalizedTempoChanges(project.tempo, std::move(changes));

    if (p["tracks"].array.size() > kMaxUstTracks) {
        error = kTooLarge;
        return false;
    }
    project.tracks.clear();
    int nextId = 1;
    size_t badNotes = 0;
    bool anyColor = false;
    for (const json::Value& v : p["tracks"].array) {
        Track t;
        t.id = static_cast<int>(project.tracks.size()) + 1;
        t.name = line(v["name"], "Layer " + std::to_string(t.id));
        anyColor = anyColor || !v["color"].isNull();
        t.color = line(v["color"], t.color);
        readSinger(v["singer"], t.voiceDir);
        t.globalFlags = line(v["flags"]);
        t.phonemizer = line(v["phonemizer"]);
        t.volume = within(v["volume"], t.volume, 0.0, 2.0);
        t.pan = within(v["pan"], t.pan, -1.0, 1.0);
        t.opacity = within(v["opacity"], t.opacity, 0.1, 1.0);
        t.muted = v["muted"].boolOr(false);
        t.solo = v["solo"].boolOr(false);
        t.visible = v["visible"].boolOr(true);
        t.effects = readEffects(v["effects"]);
        for (const json::Value& note : v["notes"].array) {
            Note n = readNote(note);
            if (isRest(n.lyric)) continue;
            // The end is rounded, not the length: notes that touch still touch.
            const double start = note["tick"].numberOr(-1.0), length = note["length"].numberOr(0.0);
            const int from = tickOf(start), to = tickOf(start + length);
            if (from < 0 || to <= from) {
                ++badNotes;
                continue;
            }
            n.startTick = from;
            n.lengthTicks = to - from;
            t.notes.push_back(std::move(n));
        }
        std::stable_sort(t.notes.begin(), t.notes.end(), [](const Note& a, const Note& b) { return a.startTick < b.startTick; });
        for (Note& n : t.notes) n.id = nextId++;
        if (nextId - 1 > kMaxUstSections) {
            error = kTooLarge;
            return false;
        }
        project.tracks.push_back(std::move(t));
    }
    if (!anyColor) giveLayersOwnColors(project.tracks);
    project.activeTrackIndex = whole(p["activeTrack"], 0, 0, static_cast<int>(kMaxUstTracks));
    project.normalizeTracks();

    for (const json::Value& v : p["backings"].array) {
        BackingTrack b;
        b.path = pathFromFile(line(v["path"]), folder);
        if (b.path.empty() || project.backings.size() >= kMaxBackings) continue;
        const double offset = v["offsetMs"].numberOr(0.0);
        b.offsetMs = std::isfinite(offset) ? std::clamp(offset, -3600000.0, 3600000.0) : 0.0;
        b.gainDb = within(v["gainDb"], 0.0, -60.0, 12.0);
        b.muted = v["muted"].boolOr(false);
        b.effects = readEffects(v["effects"]);
        project.backings.push_back(std::move(b));
    }
    if (badNotes > 0) doc.warnings.push_back("Notes with a time or length that is not valid were left out.");
    out = std::move(doc);
    return true;
}

bool saveUflossFile(const std::string& filePath, const UflossDocument& doc) {
    const std::string text = serializeUfloss(doc, folderOf(filePath));
    return !text.empty() && writeFileAtomically(filePath, text);
}

bool loadUflossFile(const std::string& filePath, UflossDocument& out, std::string& error) {
    std::ifstream file(filePath, std::ios::binary | std::ios::ate);
    const std::streamoff length = file ? static_cast<std::streamoff>(file.tellg()) : -1;
    if (length < 0) {
        error = "Could not read the file.";
        return false;
    }
    if (length > static_cast<std::streamoff>(kMaxUstBytes)) {
        error = kTooLarge;
        return false;
    }
    std::string text(static_cast<size_t>(length), '\0');
    file.seekg(0);
    if (length > 0 && !file.read(text.data(), length)) {
        error = "Could not read the file.";
        return false;
    }
    try {
        return parseUfloss(text, folderOf(filePath), out, error);
    } catch (const std::exception&) {
        error = kDamaged;
        return false;
    }
}

} // namespace utau::core

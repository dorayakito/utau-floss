// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// DiffSinger scripts (.ds) and DiffScope projects (.dspx).
#include "core/formats/ProjectImport.hpp"
#include "core/formats/import/ImportCommon.hpp"

#include "core/formats/JsonLite.hpp"
#include "core/model/LayerColors.hpp"
#include "core/model/TempoMap.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace utau::core {

using namespace importdetail;

namespace {

/// "C4", "D#4", "Eb3", "C#4+12" (cents after the octave) as a MIDI key with its cents; -1 when it is not a note.
double dsNoteKey(const std::string& name) {
    static const int kSteps[] = {9, 11, 0, 2, 4, 5, 7}; // A B C D E F G
    if (name.empty()) return -1;
    const char letter = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
    if (letter < 'A' || letter > 'G') return -1;
    int key = kSteps[letter - 'A'];
    size_t i = 1;
    for (; i < name.size() && (name[i] == '#' || name[i] == 'b'); ++i) key += name[i] == '#' ? 1 : -1;
    char* end = nullptr;
    const long octave = std::strtol(name.c_str() + i, &end, 10);
    if (end == name.c_str() + i) return -1;
    double cents = 0.0;
    if (*end == '+' || *end == '-') cents = std::strtod(end, nullptr);
    return key + (octave + 1) * 12 + cents / 100.0;
}

std::vector<std::string> words(const std::string& s) {
    std::vector<std::string> out;
    std::istringstream in(s);
    for (std::string w; in >> w;) out.push_back(w);
    return out;
}

} // namespace

bool importDs(const std::string& filePath, ProjectImport& out, std::string& error) {
    std::string text;
    if (!readFile(filePath, text, error)) return false;
    json::Value doc;
    if (!json::parse(text, doc, error) || !(doc.isArray() || doc.isObject())) {
        error = std::string("Not a DiffSinger script") + (error.empty() ? "" : ": " + error);
        return false;
    }
    // A script is a list of segments (one object: a single segment), each placed by its offset in seconds.
    // Without a tempo, the project is at 120 BPM: 960 ticks a second.
    constexpr double kTicksPerSec = 960.0;
    std::vector<const json::Value*> segments;
    if (doc.isObject()) segments.push_back(&doc);
    for (const json::Value& s : doc.array) segments.push_back(&s);
    JsonLayer layer;
    layer.name = std::filesystem::path(filePath).stem().string();
    bool missingText = false;
    for (const json::Value* seg : segments) {
        const json::Value& s = *seg;
        const double offset = s["offset"].numberOr(0.0);
        const auto keys = words(s["note_seq"].stringOr(""));
        const auto durs = words(s["note_dur"].stringOr(""));
        const auto slurs = words(s["note_slur"].stringOr(""));
        const auto lyrics = words(s["text"].stringOr(""));
        if (lyrics.empty() && !keys.empty()) missingText = true;
        double sec = offset;
        size_t word = 0;
        for (size_t i = 0; i < keys.size() && i < durs.size(); ++i) {
            const double dur = std::strtod(durs[i].c_str(), nullptr);
            const bool slur = i < slurs.size() && slurs[i] == "1";
            // The text has one word per note that is not a slur, rests (SP, AP) included.
            const std::string lyric = slur ? std::string("+") : word < lyrics.size() ? lyrics[word] : std::string("a");
            if (!slur) ++word;
            const double key = dsNoteKey(keys[i]);
            if (key >= 0 && dur > 0 && lyric != "SP" && lyric != "AP") {
                layer.notes.push_back(jsonNote(sec * kTicksPerSec, dur * kTicksPerSec, std::round(key), lyric));
            }
            sec += dur;
        }
        // The f0 in Hz every f0_timestep seconds from the offset; 0 or less: no pitch there.
        const auto f0 = words(s["f0_seq"].stringOr(""));
        const double step = std::strtod(s["f0_timestep"].stringOr("0.005").c_str(), nullptr);
        PitchRun run;
        for (size_t i = 0; i < f0.size() && step > 0; ++i) {
            const double hz = std::strtod(f0[i].c_str(), nullptr);
            const double tick = (offset + static_cast<double>(i) * step) * kTicksPerSec;
            if (hz > 0 && std::isfinite(hz)) {
                run.emplace_back(tick, 69.0 + 12.0 * std::log2(hz / 440.0));
            } else if (!run.empty()) {
                layer.runs.push_back(std::move(run));
                run.clear();
            }
        }
        if (!run.empty()) layer.runs.push_back(std::move(run));
    }
    std::vector<JsonLayer> layers;
    layers.push_back(std::move(layer));
    if (!finishJsonImport(filePath, {{0.0, 120.0}}, layers, out, error)) return false;
    out.warnings.push_back("Phonemes are not imported; the lyrics are used.");
    if (missingText) out.warnings.push_back("Segments without text are sung on \"a\".");
    return true;
}

bool importDspx(const std::string& filePath, ProjectImport& out, std::string& error) {
    std::string text;
    if (!readFile(filePath, text, error)) return false;
    if (text.size() >= 4 && static_cast<unsigned char>(text[0]) == 0x28 && static_cast<unsigned char>(text[1]) == 0xB5 &&
        static_cast<unsigned char>(text[2]) == 0x2F && static_cast<unsigned char>(text[3]) == 0xFD) {
        error = "This DiffScope project is compressed (zstd), which UTAU FLOSS does not read yet. Save it uncompressed to import it.";
        return false;
    }
    json::Value doc;
    if (!json::parse(text, doc, error) || !doc.isObject() || !doc["content"].isObject()) {
        error = std::string("Not a DiffScope project") + (error.empty() ? "" : ": " + error);
        return false;
    }
    if (doc["version"].stringOr("1.0.0") != "1.0.0") out.warnings.push_back("This file is from a newer DiffScope version; parts may be missing.");
    const json::Value& content = doc["content"];
    // 480 ticks per quarter, as here. A note's position counts from the start of its clip's content.
    std::vector<std::pair<double, double>> tempos;
    for (const json::Value& t : content["timeline"]["tempos"].array) tempos.emplace_back(t["pos"].numberOr(0), t["value"].numberOr(120));
    for (const json::Value& ts : content["timeline"]["timeSignatures"].array) {
        if (ts["numerator"].numberOr(4) != 4 || ts["denominator"].numberOr(4) != 4) {
            out.warnings.push_back("Time signatures are not kept: the project is in 4/4.");
            break;
        }
    }
    std::vector<JsonLayer> layers;
    int audioClips = 0;
    bool pitch = false;
    for (const json::Value& t : content["tracks"].array) {
        JsonLayer layer;
        layer.name = t["name"].stringOr("");
        const json::Value& c = t["control"];
        layer.muted = c["mute"].kind == json::Value::Kind::Bool && c["mute"].boolean;
        layer.solo = c["solo"].kind == json::Value::Kind::Bool && c["solo"].boolean;
        layer.volume = std::clamp(std::pow(10.0, c["gain"].numberOr(0.0) / 20.0), 0.0, 2.0); // gain in dB
        layer.pan = std::clamp(c["pan"].numberOr(0.0), -1.0, 1.0);
        for (const json::Value& clip : t["clips"].array) {
            if (clip["type"].stringOr("") != "singing") { ++audioClips; continue; }
            const json::Value& time = clip["time"];
            const double clipStart = time["clipStart"].numberOr(0), clipLen = time["clipLen"].numberOr(0);
            const double origin = time["pos"].numberOr(0) - clipStart;
            for (const json::Value& n : clip["notes"].array) {
                const double pos = n["pos"].numberOr(0);
                if (pos < clipStart || (clipLen > 0 && pos >= clipStart + clipLen)) continue; // trimmed away
                layer.notes.push_back(jsonNote(origin + pos, n["length"].numberOr(480), n["keyNum"].numberOr(60), n["lyric"].stringOr("")));
            }
            for (const auto& [name, param] : clip["params"].object) {
                if (name == "pitch" && (!param["edited"].array.empty() || !param["original"].array.empty())) pitch = true;
            }
        }
        layers.push_back(std::move(layer));
    }
    if (!finishJsonImport(filePath, tempos, layers, out, error)) return false;
    if (pitch) out.warnings.push_back("The pitch line is not imported: the notes keep their own.");
    if (audioClips > 0) out.warnings.push_back("Audio parts are not imported.");
    return true;
}

} // namespace utau::core

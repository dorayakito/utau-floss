// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// UtaFormatix Data (.ufdata) and TuneLab projects (.tlp).
#include "core/formats/ProjectImport.hpp"
#include "core/formats/import/ImportCommon.hpp"

#include "core/formats/JsonLite.hpp"
#include "core/model/TempoMap.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace utau::core {

using namespace importdetail;

bool importUfData(const std::string& filePath, ProjectImport& out, std::string& error) {
    json::Value doc;
    if (!readJsonProject(filePath, "UtaFormatix Data", doc, error)) return false;
    const json::Value& p = doc["project"];
    if (!p.isObject() || !p["tracks"].isArray()) {
        error = "Not a UtaFormatix Data file (no project tracks)";
        return false;
    }
    if (doc["formatVersion"].numberOr(1) > 1) out.warnings.push_back("This file is from a newer UtaFormatix Data version; parts may be missing.");
    std::vector<std::pair<double, double>> tempos;
    for (const json::Value& t : p["tempos"].array) tempos.emplace_back(t["tickPosition"].numberOr(0), t["bpm"].numberOr(120));
    for (const json::Value& ts : p["timeSignatures"].array) {
        if (ts["numerator"].numberOr(4) != 4 || ts["denominator"].numberOr(4) != 4) {
            out.warnings.push_back("Time signatures are not kept: the project is in 4/4.");
            break;
        }
    }
    std::vector<JsonLayer> layers;
    int phonemes = 0;
    for (const json::Value& t : p["tracks"].array) {
        JsonLayer layer;
        layer.name = t["name"].stringOr("");
        layer.steps = true;
        for (const json::Value& n : t["notes"].array) {
            const double on = n["tickOn"].numberOr(0), off = n["tickOff"].numberOr(on + 480);
            layer.notes.push_back(jsonNote(on, off - on, n["key"].numberOr(60), n["lyric"].stringOr("")));
            if (!n["phoneme"].stringOr("").empty()) ++phonemes;
        }
        const json::Value& pitch = t["pitch"];
        if (pitch.isObject()) {
            layer.relative = !(pitch["isAbsolute"].kind == json::Value::Kind::Bool ? pitch["isAbsolute"].boolean : true);
            const auto& ticks = pitch["ticks"].array;
            const auto& values = pitch["values"].array;
            PitchRun run;
            for (size_t i = 0; i < ticks.size() && i < values.size(); ++i) {
                const double tick = ticks[i].numberOr(0);
                if (values[i].isNull()) {
                    // Back to the notes: the run holds its last value up to here.
                    if (!run.empty()) {
                        run.emplace_back(tick, run.back().second);
                        layer.runs.push_back(std::move(run));
                        run.clear();
                    }
                    continue;
                }
                run.emplace_back(tick, values[i].numberOr(0));
            }
            if (!run.empty()) { // the last value holds to the end of the notes
                double end = run.back().first;
                for (const Note& n : layer.notes) end = std::max(end, static_cast<double>(n.startTick + n.lengthTicks));
                run.emplace_back(end, run.back().second);
                layer.runs.push_back(std::move(run));
            }
        }
        layers.push_back(std::move(layer));
    }
    if (!finishJsonImport(filePath, tempos, layers, out, error)) return false;
    if (phonemes > 0) out.warnings.push_back("Phonemes are not imported; the lyrics are used.");
    return true;
}

bool importTlp(const std::string& filePath, ProjectImport& out, std::string& error) {
    json::Value doc;
    if (!readJsonProject(filePath, "TuneLab", doc, error)) return false;
    if (!doc["tracks"].isArray()) {
        error = "Not a TuneLab project (no tracks)";
        return false;
    }
    std::vector<std::pair<double, double>> tempos;
    for (const json::Value& t : doc["tempos"].array) tempos.emplace_back(t["pos"].numberOr(0), t["bpm"].numberOr(120));
    for (const json::Value& ts : doc["timeSignatures"].array) {
        if (ts["numerator"].numberOr(4) != 4 || ts["denominator"].numberOr(4) != 4) {
            out.warnings.push_back("Time signatures are not kept: the project is in 4/4.");
            break;
        }
    }
    std::vector<JsonLayer> layers;
    int audioParts = 0;
    for (const json::Value& t : doc["tracks"].array) {
        JsonLayer layer;
        layer.name = t["name"].stringOr("");
        layer.muted = t["mute"].kind == json::Value::Kind::Bool && t["mute"].boolean;
        layer.solo = t["solo"].kind == json::Value::Kind::Bool && t["solo"].boolean;
        for (const json::Value& part : t["parts"].array) {
            if (part["type"].stringOr("midi") != "midi") { ++audioParts; continue; }
            const double pos = part["pos"].numberOr(0);
            for (const json::Value& n : part["notes"].array) {
                layer.notes.push_back(jsonNote(pos + n["pos"].numberOr(0), n["dur"].numberOr(480), n["pitch"].numberOr(60), n["lyric"].stringOr("")));
            }
            for (const json::Value& segment : part["pitch"].array) {
                PitchRun run;
                for (size_t i = 0; i + 1 < segment.array.size(); i += 2) {
                    run.emplace_back(pos + segment.array[i].numberOr(0), segment.array[i + 1].numberOr(60));
                }
                if (!run.empty()) layer.runs.push_back(std::move(run));
            }
        }
        layers.push_back(std::move(layer));
    }
    if (!finishJsonImport(filePath, tempos, layers, out, error)) return false;
    if (audioParts > 0) out.warnings.push_back("Audio parts are not imported.");
    return true;
}

} // namespace utau::core

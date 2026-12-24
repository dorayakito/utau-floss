// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// What the import readers share: numbers from a file kept in range, reading the file, and the JSON
// formats' layers (UFData, TuneLab, DiffSinger, DiffScope) turned into a project.
#include "core/formats/import/ImportCommon.hpp"

#include "core/formats/JsonLite.hpp"
#include "core/formats/UstParser.hpp"
#include "core/model/LayerColors.hpp"
#include "core/model/TempoMap.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <utility>
#include <vector>

namespace utau::core::importdetail {

/// A tick from a file's number: rounded, NaN as 0, kept within kMaxUstTick either way, so that adding a
/// length to it cannot overflow.
int tickOf(double tick) {
    if (!std::isfinite(tick)) return 0;
    return static_cast<int>(std::clamp(std::round(tick), -double(kMaxUstTick), double(kMaxUstTick)));
}

/// A MIDI key from a file's number, in 0..127 (60 when it is no number).
int keyOf(double key) {
    if (!std::isfinite(key)) return 60;
    return static_cast<int>(std::clamp(std::round(key), 0.0, 127.0));
}

bool readFile(const std::string& path, std::string& out, std::string& error) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        error = "Could not read the file.";
        return false;
    }
    std::ostringstream buf;
    buf << in.rdbuf();
    out = buf.str();
    return true;
}

std::string lowerExtension(const std::string& path) {
    std::string ext = std::filesystem::path(path).extension().string();
    if (!ext.empty() && ext.front() == '.') ext.erase(0, 1);
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext;
}

void sortAndNumber(Track& track) {
    std::stable_sort(track.notes.begin(), track.notes.end(),
                     [](const Note& a, const Note& b) { return a.startTick < b.startTick; });
    int id = 1;
    for (Note& n : track.notes) n.id = id++;
}

/// A note's PitchBend (cents every 5 ms, as SVP's import makes it) from runs of pitch. `steps`: a value
/// holds until the next point (UFData); else it goes in a line to it. Empty when the line stays on the note.
std::vector<double> bendFromRuns(const std::vector<PitchRun>& runs, bool steps, bool relative, const TempoMap& timeline,
                                 const Note& n) {
    std::vector<double> bend;
    if (runs.empty()) return bend;
    const double startSec = timeline.secondsAt(n.startTick), endSec = timeline.secondsAt(n.startTick + n.lengthTicks);
    const size_t count = static_cast<size_t>(std::max(1.0, std::ceil((endSec - startSec) * 200.0)));
    bend.assign(count + 1, 0.0);
    bool any = false;
    for (size_t i = 0; i <= count; ++i) {
        const double tick = timeline.ticksAt(startSec + static_cast<double>(i) * 0.005);
        // The last run that starts at or before this tick.
        auto run = std::upper_bound(runs.begin(), runs.end(), tick, [](double t, const PitchRun& r) { return t < r.front().first; });
        if (run == runs.begin()) continue;
        const PitchRun& r = *std::prev(run);
        if (tick > r.back().first) continue; // between runs: the note's own pitch
        auto next = std::upper_bound(r.begin(), r.end(), tick, [](double t, const auto& p) { return t < p.first; });
        const auto& a = *std::prev(next);
        double value = a.second;
        if (!steps && next != r.end() && next->first > a.first) {
            value += (next->second - a.second) * (tick - a.first) / (next->first - a.first);
        }
        bend[i] = relative ? value * 100.0 : (value - n.noteNum) * 100.0;
        any = any || std::abs(bend[i]) >= 0.5;
    }
    if (!any) bend.clear();
    return bend;
}

bool finishJsonImport(const std::string& filePath, const std::vector<std::pair<double, double>>& tempos,
                      std::vector<JsonLayer>& layers, ProjectImport& out, std::string& error) {
    std::vector<std::pair<double, double>> sorted = tempos;
    std::stable_sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    const double tempo = sorted.empty() ? 120.0 : sorted.front().second;
    std::vector<TempoChange> changes;
    for (size_t i = 1; i < sorted.size(); ++i) changes.push_back({tickOf(sorted[i].first), sorted[i].second});
    const TempoMap timeline(tempo, changes);
    Project& project = out.project;
    project.tracks.clear();
    project.tempo = tempo;
    project.tempoChanges = normalizedTempoChanges(tempo, changes);
    project.name = std::filesystem::path(filePath).stem().string();
    project.mode2 = true;
    for (JsonLayer& layer : layers) {
        if (layer.notes.empty()) continue;
        std::stable_sort(layer.runs.begin(), layer.runs.end(), [](const PitchRun& a, const PitchRun& b) { return a.front().first < b.front().first; });
        Track track;
        track.name = layer.name.empty() ? "Layer" : layer.name;
        track.muted = layer.muted;
        track.solo = layer.solo;
        track.volume = layer.volume;
        track.pan = layer.pan;
        for (Note& n : layer.notes) {
            // The pitch is the curve alone: no automatic portamento between the notes.
            n.portamentoMs = 0.0;
            n.pbStartMs = 0.0;
            n.pitchBend = bendFromRuns(layer.runs, layer.steps, layer.relative, timeline, n);
            track.notes.push_back(std::move(n));
        }
        sortAndNumber(track);
        project.tracks.push_back(std::move(track));
    }
    if (project.tracks.empty()) {
        error = "The project has no notes";
        return false;
    }
    giveLayersOwnColors(project.tracks);
    project.normalizeTracks();
    return true;
}

Note jsonNote(double startTick, double lengthTicks, double key, const std::string& lyric) {
    Note n;
    n.startTick = tickOf(startTick);
    n.lengthTicks = std::max(1, tickOf(startTick + lengthTicks) - n.startTick);
    n.noteNum = keyOf(key);
    n.lyric = lyric.empty() ? "a" : lyric;
    return n;
}

bool readJsonProject(const std::string& filePath, const char* what, json::Value& doc, std::string& error) {
    std::string text;
    if (!readFile(filePath, text, error)) return false;
    if (!json::parse(text, doc, error) || !doc.isObject()) {
        error = std::string("Not a ") + what + " file" + (error.empty() ? "" : ": " + error);
        return false;
    }
    return true;
}

} // namespace utau::core::importdetail

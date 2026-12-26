// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// CeVIO projects (.ccs): the opposite of export/CevioExport.cpp.
#include "core/formats/ProjectImport.hpp"
#include "core/formats/import/ImportCommon.hpp"

#include "core/formats/XmlLite.hpp"
#include "core/model/TempoMap.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <vector>

namespace utau::core {

using namespace importdetail;

namespace {

double numberAt(const xml::Element& e, const char* attribute, double fallback) {
    return numberOf(e.attribute(attribute), fallback);
}

/// LogF0 as runs of absolute pitch. Its frames are 5 ms of real time from the start of the file, so they
/// need the tempos of the file, the measure before the song included.
std::vector<PitchRun> logF0Runs(const xml::Element& logF0, const std::vector<std::pair<double, double>>& tempos,
                                const std::vector<Note>& notes) {
    std::vector<TempoChange> changes;
    for (size_t i = 1; i < tempos.size(); ++i) changes.push_back({tickOf(tempos[i].first), tempos[i].second});
    const TempoMap timeline(tempos.empty() ? 120.0 : tempos.front().second, changes);
    std::vector<double> starts;
    for (const Note& n : notes) starts.push_back(n.startTick);
    std::sort(starts.begin(), starts.end());
    // Each frame holds until the next. A note that starts between two takes the second from its start, not
    // the last frame of the note before.
    const auto tickOfFrame = [&](double frame) {
        const double tick = timeline.ticksAt(frame * 0.005);
        const auto after = std::upper_bound(starts.begin(), starts.end(), tick);
        if (after == starts.begin() || *std::prev(after) < timeline.ticksAt((frame - 1.001) * 0.005)) return tick;
        return *std::prev(after);
    };
    std::vector<PitchRun> runs;
    PitchRun run;
    double next = 0.0;
    const auto close = [&] {
        if (run.empty()) return;
        run.emplace_back(timeline.ticksAt(next * 0.005), run.back().second);
        runs.push_back(std::move(run));
        run.clear();
    };
    for (const auto* d : logF0.childrenNamed("Data")) {
        const double index = numberAt(*d, "Index", next);
        const double value = numberOf(d->text, 0.0);
        if (index != next) close();
        next = index + std::max(1.0, numberAt(*d, "Repeat", 1.0));
        if (value <= 0.0) { // no pitch there
            const double after = next;
            next = index;
            close();
            next = after;
            continue;
        }
        run.emplace_back(tickOfFrame(index), 69.0 + 12.0 * std::log2(std::exp(value) / 440.0));
    }
    close();
    return runs;
}

} // namespace

bool importCcs(const std::string& filePath, ProjectImport& out, std::string& error) {
    std::string text;
    if (!readFile(filePath, text, error)) return false;
    const auto root = xml::parse(text, error);
    const xml::Element* scene = root && root->name == "Scenario" ? root->child("Sequence") : nullptr;
    scene = scene ? scene->child("Scene") : nullptr;
    const xml::Element* unitList = scene ? scene->child("Units") : nullptr;
    if (!unitList) {
        error = "Not a CeVIO project" + (error.empty() ? std::string() : ": " + error);
        return false;
    }
    std::map<std::string, const xml::Element*> groups;
    if (const auto* list = scene->child("Groups")) {
        for (const auto* g : list->childrenNamed("Group")) groups[g->attribute("Id")] = g;
    }
    constexpr double kClock = 2.0; // 960 per quarter
    std::vector<JsonLayer> layers;
    std::vector<std::pair<double, double>> tempos;
    double prefix = kTicksPerBeat * 4.0; // the measure before the song
    bool first = true, otherMeter = false, otherParts = false;
    for (const auto* unit : unitList->childrenNamed("Unit")) {
        const auto* song = unit->attribute("Category") == "SingerSong" ? unit->child("Song") : nullptr;
        const auto* score = song ? song->child("Score") : nullptr;
        if (!score) { otherParts = true; continue; }
        std::vector<std::pair<double, double>> own;
        if (const auto* list = song->child("Tempo")) {
            for (const auto* s : list->childrenNamed("Sound")) own.emplace_back(numberAt(*s, "Clock", 0) / kClock, numberAt(*s, "Tempo", 120));
        }
        std::stable_sort(own.begin(), own.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        if (const auto* list = song->child("Beat")) {
            for (const auto* t : list->childrenNamed("Time")) {
                const double beats = numberAt(*t, "Beats", 4), type = numberAt(*t, "BeatType", 4);
                otherMeter = otherMeter || beats != 4 || type != 4;
                if (first && numberAt(*t, "Clock", 0) == 0 && beats > 0 && type > 0) prefix = kTicksPerBeat * 4.0 * beats / type;
            }
        }
        if (first) tempos = own;
        first = false;

        JsonLayer layer;
        layer.steps = layer.ownGlide = true;
        if (const auto g = groups.find(unit->attribute("Group")); g != groups.end()) {
            layer.name = g->second->attribute("Name");
            layer.muted = g->second->attribute("IsMuted") == "true";
            layer.solo = g->second->attribute("IsSolo") == "true";
            layer.pan = std::clamp(numberAt(*g->second, "Pan", 0) / 100.0, -1.0, 1.0);
        }
        for (const auto* n : score->childrenNamed("Note")) {
            const std::string lyric = n->attribute("Lyric");
            layer.notes.push_back(jsonNote(numberAt(*n, "Clock", 0) / kClock, numberAt(*n, "Duration", 960) / kClock,
                                           numberAt(*n, "PitchStep", 0) + 12.0 * (numberAt(*n, "PitchOctave", 4) + 1.0),
                                           lyric == "ー" ? "-" : lyric));
        }
        const auto* parameters = song->child("Parameter");
        const auto* logF0 = parameters ? parameters->child("LogF0") : nullptr;
        if (logF0) layer.runs = logF0Runs(*logF0, own, layer.notes);
        layers.push_back(std::move(layer));
    }
    dropLeadIn(layers, tempos, prefix);
    if (!finishJsonImport(filePath, tempos, layers, out, error)) return false;
    if (otherMeter) out.warnings.push_back("Time signatures are not kept: the project is in 4/4.");
    if (otherParts) out.warnings.push_back("Only the songs are imported: speech and audio were left out.");
    return true;
}

} // namespace utau::core

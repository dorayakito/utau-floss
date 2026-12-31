// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// Synthesizer V Studio projects (.svp).
#include "core/formats/ProjectImport.hpp"
#include "core/formats/import/ImportCommon.hpp"

#include "core/formats/JsonLite.hpp"
#include "core/model/LayerColors.hpp"
#include "core/model/TempoMap.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace utau::core {

using namespace importdetail;

namespace {

constexpr double kSynthVBlicksPerTick = 705600000.0 / kTicksPerBeat; ///< Synthesizer V: 705600000 blicks per quarter note

} // namespace

namespace {

/// An SVP curve (flat [time, cents, ...], time in blicks on the group's timeline), moved to the project
/// timeline in seconds. `offset` is where the group reference puts it, as for its notes.
std::vector<std::pair<double, double>> svpCurve(const json::Value& points, double offset, const TempoMap& timeline) {
    std::vector<std::pair<double, double>> curve;
    for (size_t k = 0; k + 1 < points.array.size(); k += 2) {
        const double blick = points.array[k].numberOr(0.0) + offset;
        curve.emplace_back(timeline.secondsAt(blick / kSynthVBlicksPerTick), points.array[k + 1].numberOr(0.0));
    }
    std::stable_sort(curve.begin(), curve.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    return curve;
}

/// The curve's value at `t`, held flat past its ends. `at` remembers the segment between calls with rising `t`.
double curveAt(const std::vector<std::pair<double, double>>& curve, double t, size_t& at) {
    if (curve.empty()) return 0.0;
    while (at + 1 < curve.size() && curve[at + 1].first <= t) ++at;
    if (t <= curve.front().first) return curve.front().second;
    if (t >= curve.back().first) return curve.back().second;
    const auto& a = curve[at];
    const auto& b = curve[at + 1];
    const double span = b.first - a.first;
    return span > 1e-12 ? a.second + (b.second - a.second) * (t - a.first) / span : b.second;
}

/// The drawn curve plus Synthesizer V's own (the transitions and vibrato it generated), sampled every
/// 5 ms from `startSec` to `endSec` as the note's pitch bend (cents). Empty when flat there.
std::vector<double> sampleSvpBend(const std::vector<std::pair<double, double>>& drawn,
                                  const std::vector<std::pair<double, double>>& system, double startSec, double endSec) {
    std::vector<double> bend;
    if ((drawn.empty() && system.empty()) || endSec <= startSec) return bend;
    const size_t steps = static_cast<size_t>(std::max(1.0, std::ceil((endSec - startSec) * 1000.0 / 5.0)));
    bend.resize(steps + 1, 0.0);
    bool any = false;
    size_t atDrawn = 0, atSystem = 0;
    for (size_t i = 0; i <= steps; ++i) {
        const double t = startSec + static_cast<double>(i) * 0.005;
        bend[i] = curveAt(drawn, t, atDrawn) + curveAt(system, t, atSystem);
        any = any || std::abs(bend[i]) > 1e-9;
    }
    if (!any) bend.clear();
    return bend;
}

} // namespace

bool importSvp(const std::string& filePath, ProjectImport& out, std::string& error) {
    std::string text;
    if (!readFile(filePath, text, error)) return false;
    json::Value doc;
    if (!json::parse(text, doc, error)) {
        error = "Not a Synthesizer V project: " + error;
        return false;
    }
    if (!doc.isObject() || doc["tracks"].isNull()) {
        error = "Not a Synthesizer V Studio project (no tracks)";
        return false;
    }

    // The library groups hold the notes; a track reaches them through its group references.
    std::unordered_map<std::string, const json::Value*> groupByUuid;
    for (const json::Value& g : doc["library"].array) {
        if (g["uuid"].isNull()) continue;
        groupByUuid[g["uuid"].stringOr("")] = &g;
    }

    // Positions are blicks, a fraction of a quarter note: the tempo changes are at ticks directly.
    std::vector<std::pair<double, double>> svpTempos; // (tick, bpm)
    for (const json::Value& t : doc["time"]["tempo"].array) {
        svpTempos.emplace_back(t["position"].numberOr(0.0) / kSynthVBlicksPerTick, t["bpm"].numberOr(120.0));
    }
    std::stable_sort(svpTempos.begin(), svpTempos.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    const double tempo = svpTempos.empty() ? 120.0 : svpTempos.front().second;
    std::vector<TempoChange> tempoChanges;
    for (size_t i = 1; i < svpTempos.size(); ++i) {
        tempoChanges.push_back({tickOf(svpTempos[i].first), svpTempos[i].second});
    }
    const TempoMap timeline(tempo, tempoChanges);

    Project& project = out.project;
    project.tracks.clear();
    project.tempo = tempo;
    project.tempoChanges = normalizedTempoChanges(tempo, tempoChanges);
    project.name = std::filesystem::path(filePath).stem().string();
    project.mode2 = true;
    int phonemesGiven = 0;
    for (const json::Value& trackNode : doc["tracks"].array) {
        Track track;
        track.name = trackNode["name"].stringOr("Layer");
        // Where the notes are: the track's own main group, and the library groups it refers to (older
        // files keep the group inline). A reference puts its group at blickOffset and shows only what
        // falls between blickAbsoluteBegin and blickAbsoluteEnd (-1: to the end).
        struct Source { const json::Value* group; const json::Value* ref; };
        std::vector<Source> sources;
        if (!trackNode["mainGroup"]["notes"].array.empty()) sources.push_back({&trackNode["mainGroup"], &trackNode["mainRef"]});
        for (const json::Value& ref : trackNode["groups"].array) {
            auto it = groupByUuid.find(ref["groupID"].stringOr(""));
            const json::Value* group = it != groupByUuid.end() ? it->second : &ref;
            sources.push_back({group, &ref});
        }
        for (const Source& src : sources) {
            const json::Value& group = *src.group;
            const json::Value& ref = *src.ref;
            const double offset = ref["blickOffset"].numberOr(0.0);
            const double from = std::max(0.0, ref["blickAbsoluteBegin"].numberOr(0.0));
            const double until = ref["blickAbsoluteEnd"].numberOr(-1.0);
            const double transpose = ref["pitchOffset"].numberOr(0.0);
            const auto drawn = svpCurve(group["parameters"]["pitchDelta"]["points"], offset, timeline);
            const auto system = svpCurve(ref["systemPitchDelta"]["points"], offset, timeline);
            for (const json::Value& sn : group["notes"].array) {
                // Sung notes, singing and rap; other kinds are not voice.
                const std::string type = sn["musicalType"].stringOr("singing");
                if (type != "singing" && type != "rap") continue;
                // The onset is inside the group: shift it to the project.
                const double start = sn["onset"].numberOr(0.0) + offset;
                if (start < from || (until >= 0.0 && start >= until)) continue;
                const double onsetTick = start / kSynthVBlicksPerTick;
                const double endTickExact = onsetTick + sn["duration"].numberOr(0.0) / kSynthVBlicksPerTick;
                const double onsetSec = timeline.secondsAt(onsetTick);
                const double endSec = timeline.secondsAt(endTickExact);
                Note n;
                // Start and end are placed separately, so the notes meet exactly where they touch.
                n.startTick = tickOf(onsetTick);
                const int endTick = tickOf(endTickExact);
                n.lengthTicks = std::max(1, endTick - n.startTick);
                // SVP's pitch is the curve alone: no automatic portamento between the notes.
                n.portamentoMs = 0.0;
                n.pbStartMs = 0.0;
                n.pitchBend = sampleSvpBend(drawn, system, onsetSec, endSec);
                n.noteNum = keyOf(sn["pitch"].numberOr(60.0) + transpose);
                n.lyric = sn["lyrics"].stringOr("");
                if (n.lyric.empty()) n.lyric = "a";
                if (!sn["phonemes"].stringOr("").empty()) ++phonemesGiven;
                track.notes.push_back(n);
            }
        }
        if (track.notes.empty()) continue;
        sortAndNumber(track);
        project.tracks.push_back(std::move(track));
    }
    if (project.tracks.empty()) {
        error = "The project has no notes";
        return false;
    }
    giveLayersOwnColors(project.tracks);
    project.normalizeTracks();
    if (phonemesGiven > 0) out.warnings.push_back("Phonemes are not imported; the lyrics are used.");
    return true;
}

} // namespace utau::core

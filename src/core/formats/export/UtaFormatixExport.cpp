// SPDX-License-Identifier: GPL-3.0-or-later
// UtaFormatix Data and TuneLab.
#include "core/formats/export/ExportCommon.hpp"

#include "core/model/PitchCurve.hpp"
#include "core/model/TempoMap.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <sstream>
#include <utility>
#include <vector>

namespace utau::core::exportdetail {

namespace {

/// The sung line (curves, bends, vibrato) in absolute semitones every `step` ticks inside the notes,
/// one run per stretch of notes that touch.
std::vector<std::vector<std::pair<int, double>>> absoluteRuns(const OutTrack& t, const Project& project, int step) {
    const TempoMap tempo = tempoMapOf(project);
    std::vector<std::vector<std::pair<int, double>>> runs;
    int lastEnd = -1;
    for (const OutNote& n : t.notes) {
        if (runs.empty() || n.start > lastEnd) runs.emplace_back();
        PitchCursor cursor(t.sorted, n.index, tempo, project.mode2);
        for (int tick = n.start; tick < n.start + n.length; tick += step) {
            const double line = cursor.at(tempo.secondsAt(tick));
            runs.back().emplace_back(tick, std::isfinite(line) ? line : static_cast<double>(n.key));
        }
        lastEnd = n.start + n.length;
    }
    std::erase_if(runs, [](const auto& r) { return r.empty(); });
    return runs;
}

} // namespace

/// UtaFormatix Data (github.com/sdercolin/utaformatix-data): 480 ticks per quarter, MIDI keys, the pitch
/// as the points where it changes (a value holds until the next one; null: back to the notes).
std::string writeUfData(const Project& project, ExportReport& report) {
    int breaths = 0;
    const auto tracks = outTracks(project, breaths);
    std::ostringstream o;
    o << "{\n  \"formatVersion\": 1,\n  \"project\": {\n    \"name\": " << js(project.name) << ",\n    \"tracks\": [";
    bool firstTrack = true;
    for (const OutTrack& t : tracks) {
        if (t.notes.empty()) continue;
        o << (firstTrack ? "" : ",") << "\n      {\n        \"name\": " << js(t.track->name) << ",\n        \"notes\": [";
        firstTrack = false;
        for (size_t i = 0; i < t.notes.size(); ++i) {
            const OutNote& n = t.notes[i];
            o << (i ? "," : "") << "\n          {\"key\": " << n.key << ", \"tickOn\": " << n.start << ", \"tickOff\": " << n.start + n.length
              << ", \"lyric\": " << js(n.lyric) << ", \"phoneme\": null}";
        }
        o << "\n        ],\n        \"pitch\": ";
        if (relativePitch(t, project, 10).empty()) {
            o << "null";
        } else {
            std::vector<std::string> ticks, values;
            for (const auto& run : absoluteRuns(t, project, 5)) {
                std::string last;
                for (const auto& [tick, semis] : run) {
                    const std::string v = num(std::round(semis * 1000.0) / 1000.0, 3);
                    if (v == last) continue;
                    ticks.push_back(std::to_string(tick));
                    values.push_back(v);
                    last = v;
                }
                ticks.push_back(std::to_string(run.back().first + 5)); // after the run: the notes' own pitch
                values.push_back("null");
            }
            o << "{\"ticks\": [";
            for (size_t i = 0; i < ticks.size(); ++i) o << (i ? ", " : "") << ticks[i];
            o << "], \"values\": [";
            for (size_t i = 0; i < values.size(); ++i) o << (i ? ", " : "") << values[i];
            o << "], \"isAbsolute\": true}";
        }
        o << "\n      }";
    }
    o << "\n    ],\n    \"timeSignatures\": [{\"measurePosition\": 0, \"numerator\": 4, \"denominator\": 4}],\n    \"tempos\": [";
    const auto tempos = allTempos(project);
    for (size_t i = 0; i < tempos.size(); ++i) {
        o << (i ? ", " : "") << "{\"tickPosition\": " << tempos[i].tick << ", \"bpm\": " << num(tempos[i].bpm, 3) << "}";
    }
    o << "],\n    \"measurePrefix\": 0\n  }\n}\n";
    noteCommonLosses(tracks, report, true);
    if (breaths > 0) report.notes.push_back("Breath notes were left out.");
    return o.str();
}

/// TuneLab (.tlp, JSON) as UtaFormatix writes it: 480 ticks per quarter, one MIDI part per layer, the pitch
/// as runs of [tick, semitones, tick, semitones...].
std::string writeTlp(const Project& project, ExportReport& report) {
    int breaths = 0;
    const auto tracks = outTracks(project, breaths);
    std::ostringstream o;
    o << "{\n  \"version\": 0,\n  \"tempos\": [";
    const auto tempos = allTempos(project);
    for (size_t i = 0; i < tempos.size(); ++i) {
        o << (i ? ", " : "") << "{\"pos\": " << tempos[i].tick << ", \"bpm\": " << num(tempos[i].bpm, 3) << "}";
    }
    o << "],\n  \"timeSignatures\": [{\"barIndex\": 0, \"numerator\": 4, \"denominator\": 4}],\n  \"tracks\": [";
    bool firstTrack = true;
    for (const OutTrack& t : tracks) {
        if (t.notes.empty()) continue;
        const int end = t.notes.back().start + t.notes.back().length;
        o << (firstTrack ? "" : ",") << "\n    {\n      \"name\": " << js(t.track->name) << ",\n      \"gain\": 0,\n      \"pan\": 0,\n"
          << "      \"mute\": " << (t.track->muted ? "true" : "false") << ",\n      \"solo\": " << (t.track->solo ? "true" : "false")
          << ",\n      \"color\": \"#73B5E5\",\n      \"asRefer\": false,\n      \"parts\": [\n        {\n          \"name\": \"Part_1\",\n"
          << "          \"pos\": 0,\n          \"dur\": " << end + kTicksPerBeat * 4 << ",\n          \"type\": \"midi\",\n          \"gain\": 0,\n"
          << "          \"notes\": [";
        firstTrack = false;
        for (size_t i = 0; i < t.notes.size(); ++i) {
            const OutNote& n = t.notes[i];
            o << (i ? "," : "") << "\n            {\"pos\": " << n.start << ", \"dur\": " << n.length << ", \"pitch\": " << n.key
              << ", \"lyric\": " << js(n.lyric) << ", \"pronunciation\": \"\", \"phonemes\": []}";
        }
        o << "\n          ],\n          \"pitch\": [";
        if (!relativePitch(t, project, 10).empty()) {
            bool firstRun = true;
            for (const auto& run : absoluteRuns(t, project, 5)) {
                o << (firstRun ? "" : ",") << "\n            [";
                firstRun = false;
                for (size_t i = 0; i < run.size(); ++i) o << (i ? ", " : "") << run[i].first << ", " << num(run[i].second, 3);
                o << "]";
            }
            o << "\n          ";
        }
        o << "],\n          \"vibratos\": []\n        }\n      ]\n    }";
    }
    o << "\n  ]\n}\n";
    noteCommonLosses(tracks, report, true);
    report.notes.push_back("Volume and pan stay at TuneLab's defaults.");
    if (breaths > 0) report.notes.push_back("Breath notes were left out.");
    return o.str();
}

} // namespace utau::core::exportdetail

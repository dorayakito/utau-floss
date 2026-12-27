// SPDX-License-Identifier: GPL-3.0-or-later
// SVP (Synthesizer V Studio).
#include "core/formats/export/ExportCommon.hpp"

#include "core/model/TempoMap.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <sstream>

namespace utau::core::exportdetail {

namespace {

constexpr double kBlicksPerTick = 705600000.0 / kTicksPerBeat;

} // namespace

std::string writeSvp(const Project& project, ExportReport& report) {
    int breaths = 0;
    const auto tracks = outTracks(project, breaths);
    std::ostringstream o;
    o << "{\"version\":113,\"time\":{\"meter\":[{\"index\":0,\"numerator\":4,\"denominator\":4}],\"tempo\":[";
    bool first = true;
    for (const auto& t : allTempos(project)) {
        o << (first ? "" : ",") << "{\"position\":" << num(t.tick * kBlicksPerTick, 0) << ",\"bpm\":" << num(t.bpm) << "}";
        first = false;
    }
    o << "]},\"library\":[],\"tracks\":[";
    bool bent = false;
    for (size_t ti = 0; ti < tracks.size(); ++ti) {
        const OutTrack& t = tracks[ti];
        const auto pitch = thinned(relativePitch(t, project, 5));
        bent = bent || !pitch.empty();
        const std::string id = uuid();
        const double db = t.track->volume <= 0.0 ? -60.0 : std::clamp(20.0 * std::log10(t.track->volume), -60.0, 12.0);
        o << (ti ? "," : "") << "{\"name\":" << js(t.track->name) << ",\"dispColor\":\"ff7db235\",\"dispOrder\":" << ti
          << ",\"renderEnabled\":true,\"mixer\":{\"gainDecibel\":" << num(db, 2) << ",\"pan\":" << num(t.track->pan, 3)
          << ",\"mute\":" << (t.track->muted ? "true" : "false") << ",\"solo\":" << (t.track->solo ? "true" : "false")
          << ",\"display\":true},\"mainGroup\":{\"name\":\"main\",\"uuid\":\"" << id << "\",\"parameters\":{\"pitchDelta\":{\"mode\":\"cubic\",\"points\":[";
        for (size_t k = 0; k < pitch.size(); ++k) {
            o << (k ? "," : "") << num(pitch[k].tick * kBlicksPerTick, 0) << "," << num(pitch[k].cents, 2);
        }
        o << "]},\"vibratoEnv\":{\"mode\":\"cubic\",\"points\":[]},\"loudness\":{\"mode\":\"cubic\",\"points\":[]},"
             "\"tension\":{\"mode\":\"cubic\",\"points\":[]},\"breathiness\":{\"mode\":\"cubic\",\"points\":[]},"
             "\"voicing\":{\"mode\":\"cubic\",\"points\":[]},\"gender\":{\"mode\":\"cubic\",\"points\":[]}},\"notes\":[";
        for (size_t k = 0; k < t.notes.size(); ++k) {
            const OutNote& n = t.notes[k];
            // The pitch is the curve above: SynthV's own vibrato is switched off (dF0Vbr 0).
            o << (k ? "," : "") << "{\"onset\":" << num(n.start * kBlicksPerTick, 0) << ",\"duration\":" << num(n.length * kBlicksPerTick, 0)
              << ",\"lyrics\":" << js(n.lyric) << ",\"phonemes\":\"\",\"pitch\":" << n.key
              << ",\"detune\":0,\"attributes\":{" << (pitch.empty() ? "" : "\"dF0Vbr\":0") << "}}";
        }
        o << "]},\"mainRef\":{\"groupID\":\"" << id << "\",\"blickOffset\":0,\"pitchOffset\":0,\"isInstrumental\":false,"
             "\"database\":{\"name\":\"\",\"language\":\"\",\"phoneset\":\"\"},\"audio\":{\"filename\":\"\",\"duration\":0},"
             "\"dictionary\":\"\",\"voice\":{}},\"groups\":[]}";
    }
    o << "],\"renderConfig\":{\"destination\":\"./\",\"filename\":" << js(project.name)
      << ",\"numChannels\":1,\"aspirationFormat\":\"noAspiration\",\"bitDepth\":16,\"sampleRate\":44100,\"exportMixDown\":true}}";
    noteCommonLosses(tracks, report, false);
    if (bent) report.notes.push_back("The pitch line is written as Synthesizer V's pitch deviation; its automatic vibrato is turned off on those notes.");
    if (breaths > 0) report.notes.push_back("Breath notes were left out.");
    return o.str();
}

} // namespace utau::core::exportdetail

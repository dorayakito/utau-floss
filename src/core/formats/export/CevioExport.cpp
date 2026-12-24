// SPDX-License-Identifier: GPL-3.0-or-later
// CCS (CeVIO).
#include "core/formats/export/ExportCommon.hpp"

#include "core/model/PitchCurve.hpp"
#include "core/model/TempoMap.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <sstream>

namespace utau::core::exportdetail {

namespace {

/// CeVIO's LogF0: the natural log of the frequency in Hz, in frames of 5 ms counted from the start of
/// its timeline (the measure before the song included). A Data element holds one value for Repeat
/// frames (1 when left out) from Index (the end of the one before when left out); Length is the end of
/// the last one plus 500. As UtaFormatix reads and writes it. Empty when the line never leaves the notes.
std::string ccsLogF0(const OutTrack& t, const Project& project, double prefixSec) {
    if (relativePitch(t, project, 10).empty()) return {};
    const TempoMap tempo = tempoMapOf(project);
    constexpr double kFrame = 0.005;
    struct Run { long long index = 0, repeat = 1; double value = 0.0; };
    std::vector<Run> runs;
    for (const OutNote& n : t.notes) {
        PitchCursor cursor(t.sorted, n.index, tempo, project.mode2);
        const double from = tempo.secondsAt(n.start), to = tempo.secondsAt(n.start + n.length);
        for (long long frame = static_cast<long long>(std::ceil((from + prefixSec) / kFrame));
             frame * kFrame - prefixSec < to; ++frame) {
            const double line = cursor.at(frame * kFrame - prefixSec);
            if (!std::isfinite(line)) continue;
            const double hz = 440.0 * std::pow(2.0, (line - 69.0) / 12.0);
            const double value = std::round(std::log(hz) * 1e6) / 1e6;
            if (!runs.empty() && runs.back().index + runs.back().repeat == frame && runs.back().value == value) {
                ++runs.back().repeat;
            } else if (!runs.empty() && runs.back().index + runs.back().repeat > frame) {
                continue; // two notes on one frame: the first keeps it
            } else {
                runs.push_back({frame, 1, value});
            }
        }
    }
    if (runs.empty()) return {};
    std::ostringstream o;
    o << "            <Parameter>\n              <LogF0 Length=\"" << runs.back().index + runs.back().repeat + 500 << "\">\n";
    long long next = -1;
    for (const Run& r : runs) {
        o << "                <Data";
        if (r.index != next) o << " Index=\"" << r.index << "\"";
        if (r.repeat != 1) o << " Repeat=\"" << r.repeat << "\"";
        o << ">" << num(r.value, 6) << "</Data>\n";
        next = r.index + r.repeat;
    }
    o << "              </LogF0>\n            </Parameter>\n";
    return o.str();
}

} // namespace

std::string writeCcs(const Project& project, ExportReport& report) {
    int breaths = 0;
    const auto tracks = outTracks(project, breaths);
    constexpr int kClock = 2;               // 960 per quarter
    const int prefix = kTicksPerBeat * 4 * kClock; // one measure before the song
    std::ostringstream o;
    o << "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<Scenario Code=\"7251BC4B6168E7B2992FA620BD3E1E77\">\n"
         "  <Generation>\n    <Author Version=\"3.2.21.2\" />\n    <TTS Version=\"3.1.0\">\n      <Dictionary Version=\"1.4.0\" />\n"
         "      <SoundSources />\n    </TTS>\n    <SVSS Version=\"3.0.5\">\n      <Dictionary Version=\"1.0.0\" />\n"
         "      <SoundSources />\n    </SVSS>\n  </Generation>\n  <Sequence Id=\"\">\n    <Scene Id=\"\">\n      <Units>\n";
    std::vector<std::string> groups;
    // The measure before the song, at the first tempo.
    const double prefixSec = 4.0 * 60.0 / TempoMap::clampBpm(allTempos(project).front().bpm);
    bool pitchWritten = false;
    for (const OutTrack& t : tracks) {
        if (t.notes.empty()) continue;
        const std::string group = uuid();
        groups.push_back(group);
        o << "        <Unit Version=\"1.0\" Id=\"\" Category=\"SingerSong\" Group=\"" << group
          << "\" StartTime=\"00:00:00\" Duration=\"00:10:00\" CastId=\"\" Language=\"Japanese\">\n"
             "          <Song Version=\"1.02\">\n            <Tempo>\n";
        for (const auto& tc : allTempos(project)) {
            o << "              <Sound Clock=\"" << (tc.tick == 0 ? 0 : tc.tick * kClock + prefix) << "\" Tempo=\"" << num(tc.bpm, 2) << "\" />\n";
        }
        o << "            </Tempo>\n            <Beat>\n              <Time Clock=\"0\" Beats=\"4\" BeatType=\"4\" />\n            </Beat>\n"
             "            <Score>\n              <Key Clock=\"0\" Fifths=\"0\" Mode=\"0\" />\n";
        for (const OutNote& n : t.notes) {
            o << "              <Note Clock=\"" << n.start * kClock + prefix << "\" PitchStep=\"" << n.key % 12 << "\" PitchOctave=\""
              << n.key / 12 - 1 << "\" Duration=\"" << n.length * kClock << "\" Lyric=\"" << xmlEscape(n.lyric == "-" ? "ー" : n.lyric)
              << "\" />\n";
        }
        o << "            </Score>\n";
        const std::string logF0 = ccsLogF0(t, project, prefixSec);
        pitchWritten = pitchWritten || !logF0.empty();
        o << logF0 << "          </Song>\n        </Unit>\n";
    }
    o << "      </Units>\n      <Groups>\n";
    size_t g = 0;
    for (const OutTrack& t : tracks) {
        if (t.notes.empty()) continue;
        o << "        <Group Version=\"1.0\" Id=\"" << groups[g++] << "\" Category=\"SingerSong\" Name=\"" << xmlEscape(t.track->name)
          << "\" Color=\"#FFAF1F14\" Volume=\"0\" Pan=\"" << num(t.track->pan * 100.0, 0) << "\" IsSolo=\"" << (t.track->solo ? "true" : "false")
          << "\" IsMuted=\"" << (t.track->muted ? "true" : "false") << "\" CastId=\"\" Language=\"Japanese\" />\n";
    }
    o << "      </Groups>\n      <SoundSetting Rhythm=\"4/4\" Tempo=\"" << num(project.tempo, 2) << "\" MasterVolume=\"0\" />\n"
         "    </Scene>\n  </Sequence>\n</Scenario>\n";
    noteCommonLosses(tracks, report, true);
    report.notes.push_back(pitchWritten ? "The pitch line is written as CeVIO's own (LogF0), every 5 ms; where a layer's line "
                                          "never leaves the notes, CeVIO makes its own."
                                        : "The pitch line never leaves the notes: CeVIO makes its own from them.");
    report.notes.push_back("Choose the cast in CeVIO after opening the file.");
    if (breaths > 0) report.notes.push_back("Breath notes were left out.");
    return o.str();
}

} // namespace utau::core::exportdetail

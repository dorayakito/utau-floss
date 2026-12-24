// SPDX-License-Identifier: GPL-3.0-or-later
// DiffSinger script and DiffScope project.
#include "core/formats/export/ExportCommon.hpp"

#include "core/model/PitchCurve.hpp"
#include "core/model/TempoMap.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <utility>

namespace utau::core::exportdetail {

namespace {

/// A key as DiffSinger names it: "C4", "C#4".
std::string dsNoteName(int key) {
    static const char* kNames[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    return std::string(kNames[((key % 12) + 12) % 12]) + std::to_string(key / 12 - 1);
}

} // namespace

/// DiffSinger script (.ds, JSON), as the samples of github.com/openvpi/DiffSinger: one segment per phrase,
/// placed by its offset in seconds, with the notes (rests between them, slurs for held notes), one word of
/// text per note that is not a slur, and the f0 in Hz every 5 ms. There is no dictionary here, so each
/// word is its own single phoneme.
std::string writeDs(const Project& project, ExportReport& report) {
    int breaths = 0;
    const auto tracks = outTracks(project, breaths);
    const TempoMap tempo = tempoMapOf(project);
    const OutTrack* voice = nullptr;
    int voices = 0;
    for (const OutTrack& t : tracks) {
        if (t.notes.empty()) continue;
        ++voices;
        if (!voice) voice = &t;
    }
    std::ostringstream o;
    o << "[";
    if (voice) {
        const auto sec = [&](int tick) { return tempo.secondsAt(tick); };
        const auto hz = [](double key) { return 440.0 * std::pow(2.0, (key - 69.0) / 12.0); };
        // Phrases: a silence of 0.3 s or more ends one.
        std::vector<std::pair<size_t, size_t>> phrases;
        for (size_t i = 0; i < voice->notes.size(); ++i) {
            const OutNote& n = voice->notes[i];
            const bool starts = i == 0 || (n.lyric != "-" &&
                                           sec(n.start) - sec(voice->notes[i - 1].start + voice->notes[i - 1].length) >= 0.3);
            if (starts) phrases.emplace_back(i, i + 1);
            else phrases.back().second = i + 1;
        }
        double prevEnd = 0.0;
        for (size_t p = 0; p < phrases.size(); ++p) {
            const auto [first, last] = phrases[p];
            const double begin = sec(voice->notes[first].start);
            const double lead = std::min(0.5, std::max(0.0, begin - prevEnd)); // a rest before the first note, for its consonant
            const double offset = begin - lead;
            std::vector<std::string> text, seq, dur, slur, phSeq, phDur, phNum;
            const auto rest = [&](double d) {
                text.push_back("SP"); seq.push_back("rest"); dur.push_back(num(d, 3)); slur.push_back("0");
                phSeq.push_back("SP"); phDur.push_back(num(d, 3)); phNum.push_back("1");
            };
            if (lead > 0.0005) rest(lead);
            double cursor = begin;
            for (size_t i = first; i < last; ++i) {
                const OutNote& n = voice->notes[i];
                const double s = sec(n.start), e = sec(n.start + n.length);
                if (s - cursor > 0.0005) rest(s - cursor);
                const bool held = n.lyric == "-" && i > first;
                seq.push_back(dsNoteName(n.key));
                dur.push_back(num(e - s, 3));
                slur.push_back(held ? "1" : "0");
                if (held) {
                    // The word goes on: its phoneme lasts through this note too.
                    phDur.back() = num(std::strtod(phDur.back().c_str(), nullptr) + (e - s), 3);
                } else {
                    const std::string word = n.lyric == "-" ? std::string("a") : n.lyric;
                    text.push_back(word); phSeq.push_back(word); phDur.push_back(num(e - s, 3)); phNum.push_back("1");
                }
                cursor = e;
            }
            // The f0 every 5 ms from the offset: the sung line inside the notes, the nearest note's key between them.
            std::vector<std::string> f0;
            size_t at = first;
            for (double t = offset; t < cursor; t += 0.005) {
                while (at + 1 < last && sec(voice->notes[at].start + voice->notes[at].length) <= t) ++at;
                const OutNote& n = voice->notes[at];
                double key = n.key;
                if (t >= sec(n.start) && t < sec(n.start + n.length)) {
                    PitchCursor pc(voice->sorted, n.index, tempo, project.mode2);
                    const double line = pc.at(t);
                    if (std::isfinite(line)) key = line;
                }
                f0.push_back(num(std::round(hz(key) * 10.0) / 10.0, 1));
            }
            const auto join = [](const std::vector<std::string>& v) {
                std::string s;
                for (size_t i = 0; i < v.size(); ++i) s += (i ? " " : "") + v[i];
                return s;
            };
            o << (p ? "," : "") << "\n  {\n    \"offset\": " << num(offset, 3) << ",\n    \"text\": " << js(join(text))
              << ",\n    \"ph_seq\": " << js(join(phSeq)) << ",\n    \"ph_dur\": " << js(join(phDur)) << ",\n    \"ph_num\": " << js(join(phNum))
              << ",\n    \"note_seq\": " << js(join(seq)) << ",\n    \"note_dur\": " << js(join(dur)) << ",\n    \"note_slur\": " << js(join(slur))
              << ",\n    \"f0_seq\": " << js(join(f0)) << ",\n    \"f0_timestep\": \"0.005\"\n  }";
            prevEnd = cursor;
        }
    }
    o << "\n]\n";
    noteCommonLosses(tracks, report, true);
    report.notes.push_back("Each word is its own phoneme: run the script through the voicebank's dictionary (in OpenUtau or DiffScope) before rendering.");
    if (voices > 1) report.notes.push_back("A DiffSinger script holds one voice: only the first layer with notes was written.");
    report.notes.push_back("Volume, pan and the tempo are not kept: the script is in seconds.");
    if (breaths > 0) report.notes.push_back("Breath notes were left out.");
    return o.str();
}

/// DiffScope project (.dspx 1.0.0, dspx.diffscope.org), uncompressed: 480 ticks per quarter, one track
/// with one singing clip per layer, the gain in dB as the reference library (opendspx) writes it.
std::string writeDspx(const Project& project, ExportReport& report) {
    int breaths = 0;
    const auto tracks = outTracks(project, breaths);
    std::ostringstream o;
    o << "{\n  \"$schema\": \"https://dspx.diffscope.org/schema/1.0.0/dspx.schema.json\",\n  \"version\": \"1.0.0\",\n  \"content\": {\n"
      << "    \"global\": {\"author\": \"\", \"centShift\": 0, \"editorId\": \"utau-floss\", \"editorName\": \"UTAU FLOSS\", \"name\": "
      << js(project.name) << "},\n    \"master\": {\"control\": {\"gain\": 0, \"mute\": false, \"pan\": 0}},\n"
      << "    \"timeline\": {\n      \"labels\": [],\n      \"tempos\": [";
    const auto tempos = allTempos(project);
    for (size_t i = 0; i < tempos.size(); ++i) {
        o << (i ? ", " : "") << "{\"pos\": " << tempos[i].tick << ", \"value\": " << num(std::clamp(tempos[i].bpm, 10.0, 1000.0), 3) << "}";
    }
    o << "],\n      \"timeSignatures\": [{\"index\": 0, \"numerator\": 4, \"denominator\": 4}]\n    },\n    \"tracks\": [";
    bool firstTrack = true;
    bool bent = false;
    for (const OutTrack& t : tracks) {
        if (t.notes.empty()) continue;
        bent = bent || !relativePitch(t, project, 10).empty();
        const double gain = t.track->volume > 0.0 ? std::max(-96.0, 20.0 * std::log10(t.track->volume)) : -96.0;
        const int end = t.notes.back().start + t.notes.back().length;
        o << (firstTrack ? "" : ",") << "\n      {\n        \"name\": " << js(t.track->name) << ",\n        \"control\": {\"gain\": "
          << num(gain, 2) << ", \"pan\": " << num(std::clamp(t.track->pan, -1.0, 1.0), 3) << ", \"mute\": " << (t.track->muted ? "true" : "false")
          << ", \"solo\": " << (t.track->solo ? "true" : "false") << "},\n        \"clips\": [\n          {\n            \"type\": \"singing\",\n"
          << "            \"name\": " << js(t.track->name) << ",\n            \"control\": {\"gain\": 0, \"mute\": false, \"pan\": 0},\n"
          << "            \"time\": {\"pos\": 0, \"length\": 0, \"clipStart\": 0, \"clipLen\": " << end + kTicksPerBeat * 4 << "},\n"
          << "            \"notes\": [";
        firstTrack = false;
        for (size_t i = 0; i < t.notes.size(); ++i) {
            const OutNote& n = t.notes[i];
            o << (i ? "," : "") << "\n              {\"pos\": " << n.start << ", \"length\": " << n.length << ", \"keyNum\": " << n.key
              << ", \"centShift\": 0, \"language\": \"\", \"lyric\": " << js(n.lyric)
              << ", \"pronunciation\": {\"original\": \"\", \"edited\": \"\"}, \"phonemes\": {\"original\": [], \"edited\": []}, "
              << "\"vibrato\": {\"start\": 0, \"end\": 1, \"amp\": 0, \"freq\": 0, \"phase\": 0, \"offset\": 0, \"points\": {\"amp\": [], \"freq\": []}}, "
              << "\"workspace\": {}}";
        }
        o << "\n            ],\n            \"params\": {},\n            \"sources\": null,\n            \"workspace\": {}\n          }\n        ],\n"
          << "        \"workspace\": {}\n      }";
    }
    o << "\n    ],\n    \"workspace\": {}\n  }\n}\n";
    noteCommonLosses(tracks, report, true);
    if (bent) report.notes.push_back("The pitch line is not written: DiffScope makes its own from the notes.");
    report.notes.push_back("No singer is chosen: pick one in DiffScope.");
    if (breaths > 0) report.notes.push_back("Breath notes were left out.");
    return o.str();
}

} // namespace utau::core::exportdetail

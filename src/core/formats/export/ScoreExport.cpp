// SPDX-License-Identifier: GPL-3.0-or-later
// Standard MIDI file and MusicXML.
#include "core/formats/export/ExportCommon.hpp"

#include "core/model/TempoMap.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <sstream>
#include <utility>

namespace utau::core::exportdetail {

void midiVarLen(std::string& out, uint32_t v) {
    char buf[5];
    int n = 0;
    buf[n++] = static_cast<char>(v & 0x7f);
    while ((v >>= 7) > 0) buf[n++] = static_cast<char>(0x80 | (v & 0x7f));
    while (n > 0) out += buf[--n];
}

std::string midiChunk(const char* id, const std::string& body) {
    std::string out(id, 4);
    const uint32_t n = static_cast<uint32_t>(body.size());
    out += static_cast<char>(n >> 24); out += static_cast<char>(n >> 16); out += static_cast<char>(n >> 8); out += static_cast<char>(n);
    return out + body;
}

std::string writeMidi(const Project& project, ExportReport& report) {
    int breaths = 0;
    const auto tracks = outTracks(project, breaths);
    constexpr int kSensitivity = 12; // semitones of the full pitch-bend range
    std::string file = "MThd";
    const uint16_t ntracks = static_cast<uint16_t>(1 + tracks.size());
    file += std::string("\0\0\0\6\0\1", 6);
    file += static_cast<char>(ntracks >> 8); file += static_cast<char>(ntracks & 0xff);
    file += static_cast<char>(kTicksPerBeat >> 8); file += static_cast<char>(kTicksPerBeat & 0xff);
    // Tempo track.
    {
        std::string body;
        int at = 0;
        const auto meta = [&](int tick, uint8_t type, const std::string& data) {
            midiVarLen(body, static_cast<uint32_t>(tick - at));
            at = tick;
            body += '\xff'; body += static_cast<char>(type);
            midiVarLen(body, static_cast<uint32_t>(data.size()));
            body += data;
        };
        meta(0, 0x03, project.name);
        meta(0, 0x58, std::string("\x04\x02\x18\x08", 4));
        for (const auto& t : allTempos(project)) {
            const uint32_t us = static_cast<uint32_t>(std::lround(60000000.0 / std::max(1.0, t.bpm)));
            meta(t.tick, 0x51, std::string{static_cast<char>(us >> 16), static_cast<char>(us >> 8), static_cast<char>(us)});
        }
        meta(at, 0x2f, "");
        file += midiChunk("MTrk", body);
    }
    bool bent = false;
    for (size_t ti = 0; ti < tracks.size(); ++ti) {
        const OutTrack& t = tracks[ti];
        const uint8_t ch = static_cast<uint8_t>(ti % 16 == 9 ? 15 : ti % 16);
        struct Ev { int tick; int order; std::string bytes; };
        std::vector<Ev> evs;
        const auto meta = [](uint8_t type, const std::string& data) {
            std::string b = "\xff";
            b += static_cast<char>(type);
            midiVarLen(b, static_cast<uint32_t>(data.size()));
            return b + data;
        };
        evs.push_back({0, 0, meta(0x03, t.track->name)});
        // Pitch-bend range by RPN 0.
        const auto cc = [ch](uint8_t c, uint8_t v) { return std::string{static_cast<char>(0xb0 | ch), static_cast<char>(c), static_cast<char>(v)}; };
        evs.push_back({0, 1, cc(101, 0) + std::string("\0", 1) + cc(100, 0).substr(1) + std::string("\0", 1) +
                                  cc(6, kSensitivity).substr(1) + std::string("\0", 1) + cc(38, 0).substr(1)});
        evs.push_back({0, 1, cc(7, static_cast<uint8_t>(std::clamp(std::lround(t.track->volume * 100), 0L, 127L)))});
        evs.push_back({0, 1, cc(10, static_cast<uint8_t>(std::clamp(std::lround(64 + t.track->pan * 63), 0L, 127L)))});
        for (const OutNote& n : t.notes) {
            evs.push_back({n.start, 3, meta(0x05, n.lyric)});
            evs.push_back({n.start, 4, std::string{static_cast<char>(0x90 | ch), static_cast<char>(n.key), static_cast<char>(vocaloidVelocity(n.source->velocity) * 100 / 64 > 127 ? 127 : std::max(1, vocaloidVelocity(n.source->velocity) * 100 / 64))}});
            evs.push_back({n.start + n.length, 2, std::string{static_cast<char>(0x80 | ch), static_cast<char>(n.key), 0}});
        }
        // Not thinned: a bend holds until the next event, it does not go in a line to it.
        const auto pitch = relativePitch(t, project, 10);
        int last = 8192;
        for (const auto& p : pitch) {
            const int v = std::clamp(static_cast<int>(std::lround(8192 + p.cents / 100.0 / kSensitivity * 8192)), 0, 16383);
            if (v == last) continue;
            last = v;
            bent = true;
            evs.push_back({p.tick, 1, std::string{static_cast<char>(0xe0 | ch), static_cast<char>(v & 0x7f), static_cast<char>(v >> 7)}});
        }
        if (last != 8192) evs.push_back({lastTick(tracks), 1, std::string{static_cast<char>(0xe0 | ch), 0, 0x40}});
        std::stable_sort(evs.begin(), evs.end(), [](const Ev& a, const Ev& b) { return a.tick != b.tick ? a.tick < b.tick : a.order < b.order; });
        std::string body;
        int at = 0;
        for (const Ev& e : evs) {
            // The RPN entry is several events glued together: each needs its own zero delta.
            midiVarLen(body, static_cast<uint32_t>(e.tick - at));
            at = e.tick;
            body += e.bytes;
        }
        midiVarLen(body, 0);
        body += std::string("\xff\x2f\x00", 3);
        file += midiChunk("MTrk", body);
    }
    noteCommonLosses(tracks, report, false);
    if (bent) report.notes.push_back("The pitch line is written as pitch-bend events (range ±12 semitones).");
    report.notes.push_back("Lyrics are written as lyric events at the notes.");
    return file;
}

std::string writeMusicXml(const Project& project, ExportReport& report) {
    int breaths = 0;
    const auto tracks = outTracks(project, breaths);
    constexpr int kMeasure = kTicksPerBeat * 4;
    const int songEnd = lastTick(tracks);
    const int measures = std::max(1, (songEnd + kMeasure - 1) / kMeasure);
    static const char* const kSteps[] = {"C", "C", "D", "D", "E", "F", "F", "G", "G", "A", "A", "B"};
    static const int kAlter[] = {0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0};
    const auto typeOf = [](int ticks) -> std::string {
        static const std::pair<int, const char*> kTypes[] = {{1920, "whole"}, {960, "half"}, {480, "quarter"}, {240, "eighth"},
                                                              {120, "16th"}, {60, "32nd"}, {30, "64th"}};
        for (const auto& [t, name] : kTypes) {
            if (ticks == t) return name;
        }
        return {};
    };
    std::ostringstream o;
    o << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!DOCTYPE score-partwise PUBLIC \"-//Recordare//DTD MusicXML 3.1 Partwise//EN\" "
         "\"http://www.musicxml.org/dtds/partwise.dtd\">\n<score-partwise version=\"3.1\">\n  <work><work-title>"
      << xmlEscape(project.name) << "</work-title></work>\n  <part-list>\n";
    for (size_t ti = 0; ti < tracks.size(); ++ti) {
        o << "    <score-part id=\"P" << ti + 1 << "\"><part-name>" << xmlEscape(tracks[ti].track->name) << "</part-name></score-part>\n";
    }
    o << "  </part-list>\n";
    const auto tempos = allTempos(project);
    for (size_t ti = 0; ti < tracks.size(); ++ti) {
        const OutTrack& t = tracks[ti];
        o << "  <part id=\"P" << ti + 1 << "\">\n";
        size_t next = 0;
        for (int m = 0; m < measures; ++m) {
            const int mStart = m * kMeasure, mEnd = mStart + kMeasure;
            o << "    <measure number=\"" << m + 1 << "\">\n";
            if (m == 0) {
                o << "      <attributes><divisions>" << kTicksPerBeat << "</divisions><key><fifths>0</fifths></key>"
                     "<time><beats>4</beats><beat-type>4</beat-type></time><clef><sign>G</sign><line>2</line></clef></attributes>\n";
            }
            for (const auto& tc : tempos) {
                if (tc.tick >= mStart && tc.tick < mEnd && ti == 0) {
                    o << "      <direction placement=\"above\"><direction-type><metronome><beat-unit>quarter</beat-unit><per-minute>"
                      << num(tc.bpm, 2) << "</per-minute></metronome></direction-type><offset>" << tc.tick - mStart
                      << "</offset><sound tempo=\"" << num(tc.bpm, 2) << "\"/></direction>\n";
                }
            }
            int at = mStart;
            const auto rest = [&](int len) {
                if (len <= 0) return;
                o << "      <note><rest/><duration>" << len << "</duration>";
                if (const auto ty = typeOf(len); !ty.empty()) o << "<type>" << ty << "</type>";
                o << "</note>\n";
            };
            // Notes that sound in this measure, a piece of each, tied across the bar lines.
            while (next < t.notes.size() && t.notes[next].start < mEnd) {
                const OutNote& n = t.notes[next];
                const int from = std::max(n.start, mStart);
                const int to = std::min(n.start + n.length, mEnd);
                if (from > at) rest(from - at);
                const bool begins = from == n.start;
                const bool ends = to == n.start + n.length;
                // A held note ("-") continues the one before it: drawn tied to it.
                const bool tiedIn = !begins || n.lyric == "-";
                const bool tiedOut = !ends || (next + 1 < t.notes.size() && t.notes[next + 1].lyric == "-" &&
                                                t.notes[next + 1].start == n.start + n.length && t.notes[next + 1].key == n.key);
                o << "      <note><pitch><step>" << kSteps[n.key % 12] << "</step>";
                if (kAlter[n.key % 12]) o << "<alter>1</alter>";
                o << "<octave>" << n.key / 12 - 1 << "</octave></pitch><duration>" << to - from << "</duration>";
                if (tiedIn) o << "<tie type=\"stop\"/>";
                if (tiedOut) o << "<tie type=\"start\"/>";
                o << "<voice>1</voice>";
                if (const auto ty = typeOf(to - from); !ty.empty()) o << "<type>" << ty << "</type>";
                if (kAlter[n.key % 12]) o << "<accidental>sharp</accidental>";
                if (tiedIn || tiedOut) {
                    o << "<notations>";
                    if (tiedIn) o << "<tied type=\"stop\"/>";
                    if (tiedOut) o << "<tied type=\"start\"/>";
                    o << "</notations>";
                }
                if (begins && n.lyric != "-") o << "<lyric number=\"1\"><syllabic>single</syllabic><text>" << xmlEscape(n.lyric) << "</text></lyric>";
                o << "</note>\n";
                at = to;
                if (ends) ++next;
                else break;
            }
            rest(mEnd - at);
            o << "    </measure>\n";
        }
        o << "  </part>\n";
    }
    o << "</score-partwise>\n";
    report.notes.push_back("A score keeps notes, lyrics and tempo: pitch curves, vibratos and the other parameters are left out.");
    report.notes.push_back("Written in 4/4.");
    if (breaths > 0) report.notes.push_back("Breath notes were left out.");
    return o.str();
}

} // namespace utau::core::exportdetail

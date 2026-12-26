// SPDX-License-Identifier: GPL-3.0-or-later
// VSQ (VOCALOID2): a standard MIDI file whose text events carry each track as INI-like text in Shift-JIS.
// The sections and their fields are the ones UtaFormatix writes.
#include "core/formats/export/ExportCommon.hpp"

#include "core/formats/Encoding.hpp"
#include "core/lyrics/LyricText.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace utau::core::exportdetail {

namespace {

/// Text for the file: Shift-JIS, on one line. Accented Latin letters, which it does not have, lose the accent;
/// anything else without a place becomes "?".
std::string shiftJis(const std::string& utf8, bool& changed) {
    // U+00C0 to U+00FF. The two signs among them (0xD7, 0xF7) do have a place.
    static const char kPlain[] = "AAAAAAACEEEEIIIIDNOOOOO*OUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
    std::string out;
    for (const std::string& c : utf8Characters(utf8)) {
        const auto lead = static_cast<unsigned char>(c[0]);
        if (c.size() == 1) {
            out += lead < 0x20 ? ' ' : c[0];
            continue;
        }
        const int latin = lead == 0xC3 && c.size() == 2 ? (static_cast<unsigned char>(c[1]) & 0x3F) : -1;
        std::string encoded;
        if (latin >= 0 && latin != 0x17 && latin != 0x37) {
            out += kPlain[latin];
            changed = true;
        } else if (utf8ToShiftJis(c, encoded) && !encoded.empty()) {
            out += encoded;
        } else {
            out += '?';
            changed = true;
        }
    }
    return out;
}

std::string quotedLyric(const std::string& lyric) {
    std::string out;
    for (char c : lyric) out += c == '"' ? std::string("\"\"") : std::string(1, c);
    return out;
}

std::string padded(int n) {
    char buf[16];
    std::snprintf(buf, sizeof buf, "%04d", n);
    return buf;
}

std::string metaEvent(uint8_t type, const std::string& data) {
    std::string out = "\xff";
    out += static_cast<char>(type);
    midiVarLen(out, static_cast<uint32_t>(data.size()));
    return out + data;
}

} // namespace

std::string writeVsq(const Project& project, ExportReport& report) {
    int breaths = 0;
    std::vector<OutTrack> tracks = outTracks(project, breaths);
    std::erase_if(tracks, [](const OutTrack& t) { return t.notes.empty(); });
    constexpr int kPreMeasure = 1;
    const int prefix = kTicksPerBeat * 4 * kPreMeasure;
    bool changed = false, bent = false, velocity = false, volume = false;

    std::string file = "MThd" + std::string("\0\0\0\6\0\1", 6);
    const auto u16 = [&file](size_t v) { file += static_cast<char>(v >> 8 & 0xff); file += static_cast<char>(v & 0xff); };
    u16(1 + tracks.size());
    u16(kTicksPerBeat);

    std::string master;
    int at = 0;
    const auto put = [&](int tick, uint8_t type, const std::string& data) {
        midiVarLen(master, static_cast<uint32_t>(tick - at));
        at = tick;
        master += metaEvent(type, data);
    };
    put(0, 0x03, "Master Track");
    put(0, 0x58, std::string("\x04\x02\x18\x08", 4));
    for (const auto& t : allTempos(project)) {
        // Three bytes: below 4 bpm it would not fit.
        const uint32_t us = static_cast<uint32_t>(std::lround(60000000.0 / std::max(4.0, t.bpm)));
        put(t.tick == 0 ? 0 : t.tick + prefix, 0x51, std::string{static_cast<char>(us >> 16), static_cast<char>(us >> 8), static_cast<char>(us)});
    }
    put(at, 0x2f, "");
    file += midiChunk("MTrk", master);

    for (size_t ti = 0; ti < tracks.size(); ++ti) {
        const OutTrack& t = tracks[ti];
        const std::string name = shiftJis(t.track->name, changed);
        volume = volume || t.track->volume != 1.0;
        std::string text = "[Common]\nVersion=DSB301\nName=" + name + "\nColor=181,162,123\nDynamicsMode=1\nPlayMode=1\n";
        if (ti == 0) {
            text += "[Master]\nPreMeasure=" + std::to_string(kPreMeasure) +
                    "\n[Mixer]\nMasterFeder=0\nMasterPanpot=0\nMasterMute=0\nOutputMode=0\nTracks=" + std::to_string(tracks.size()) + "\n";
            for (size_t k = 0; k < tracks.size(); ++k) {
                const Track& m = *tracks[k].track;
                const std::string n = std::to_string(k);
                text += "Feder" + n + "=0\nPanpot" + n + "=" + std::to_string(std::clamp(std::lround(m.pan * 64), -64L, 64L)) + "\nMute" + n +
                        "=" + (m.muted ? "1" : "0") + "\nSolo" + n + "=" + (m.solo ? "1" : "0") + "\n";
            }
        }
        text += "[EventList]\n0=ID#0000\n";
        for (size_t k = 0; k < t.notes.size(); ++k) {
            // Notes at the same tick share its line.
            const bool together = k > 0 && t.notes[k - 1].start == t.notes[k].start;
            if (together) text.back() = ',';
            else text += std::to_string(t.notes[k].start + prefix) + "=";
            text += "ID#" + padded(static_cast<int>(k) + 1) + "\n";
        }
        text += std::to_string(t.notes.back().start + t.notes.back().length + prefix) + "=EOS\n[ID#0000]\nType=Singer\nIconHandle=h#0000\n";
        std::string lyrics;
        for (size_t k = 0; k < t.notes.size(); ++k) {
            const OutNote& n = t.notes[k];
            const std::string id = padded(static_cast<int>(k) + 1);
            velocity = velocity || n.source->velocity != 100;
            text += "[ID#" + id + "]\nType=Anote\nLength=" + std::to_string(n.length) + "\nNote#=" + std::to_string(n.key) +
                    "\nDynamics=64\nPMBendDepth=0\nPMBendLength=0\nPMbPortamentoUse=0\nDEMdecGainRate=0\nDEMaccent=0\nLyricHandle=h#" + id + "\n";
            lyrics += "[h#" + id + "]\nL0=\"" + quotedLyric(shiftJis(n.lyric, changed)) + "\",\"" + (n.lyric == "-" ? "-" : "a") +
                      "\",0.000000,64,0\n";
        }
        text += "[h#0000]\nIconID=$07010000\nIDS=Miku\nOriginal=0\nCaption=\nLength=1\nLanguage=0\nProgram=0\n" + lyrics;
        const VocaloidPitch pitch = vocaloidPitch(thinned(relativePitch(t, project, 5)));
        const auto list = [&text](const char* section, const std::vector<std::pair<int, int>>& points) {
            if (points.empty()) return;
            text += std::string("[") + section + "]\n";
            for (const auto& [tick, v] : points) text += std::to_string(tick + prefix) + "=" + std::to_string(v) + "\n";
        };
        list("PitchBendBPList", pitch.pit);
        list("PitchBendSensBPList", pitch.pbs);
        bent = bent || !pitch.pit.empty();
        text.pop_back();

        // The text goes in events of at most 127 bytes, each with its number.
        std::string body(1, '\0');
        body += metaEvent(0x03, name);
        int part = 0;
        for (size_t from = 0; from < text.size();) {
            const std::string header = "DM:" + padded(part++) + ":";
            const size_t size = std::min(text.size() - from, 127 - header.size());
            body += '\0';
            body += metaEvent(0x01, header + text.substr(from, size));
            from += size;
        }
        body += '\0';
        body += metaEvent(0x2f, "");
        file += midiChunk("MTrk", body);
    }
    noteCommonLosses(tracks, report, false);
    if (bent) report.notes.push_back("The pitch line is written as PIT and PBS, with VOCALOID's own bends and vibratos turned off.");
    if (velocity) report.notes.push_back("Consonant velocity was left out.");
    if (volume) report.notes.push_back("Layer volumes were left out.");
    if (changed) report.notes.push_back("VSQ text is Shift-JIS: accents were removed, and characters it does not have became \"?\".");
    report.notes.push_back("VOCALOID finds the phonemes from the lyrics when the file is opened; choose the singer there.");
    if (breaths > 0) report.notes.push_back("Breath notes were left out.");
    return file;
}

} // namespace utau::core::exportdetail

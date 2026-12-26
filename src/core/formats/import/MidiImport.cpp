// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// Standard MIDI files and VOCALOID2 projects (.vsq).
#include "core/formats/ProjectImport.hpp"
#include "core/formats/import/ImportCommon.hpp"

#include "core/formats/Encoding.hpp"
#include "core/model/LayerColors.hpp"
#include "core/model/TempoMap.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace utau::core {

using namespace importdetail;

namespace {

struct MidiNote {
    int startTick = 0;
    int endTick = -1;
    int pitch = 60;
    std::string lyric;
};

struct MidiText {
    int tick = 0;
    int type = 0; ///< Meta type: 0x01 text, 0x05 lyric
    std::string data;
};

struct MidiTrack {
    std::string name;
    std::vector<MidiNote> notes;
    std::vector<MidiText> texts; ///< Text and lyric events, in file order
    std::vector<std::pair<int, int>> tempos; ///< (MIDI tick, microseconds per quarter note) in file order
    std::vector<MeterChange> meters; ///< With the tick in `measure`; importVsq turns it into measures
};

class Reader {
public:
    explicit Reader(const std::string& bytes) : m_data(reinterpret_cast<const unsigned char*>(bytes.data())), m_size(bytes.size()) {}
    bool has(size_t n) const { return m_pos + n <= m_size; }
    size_t pos() const { return m_pos; }
    void seek(size_t p) { m_pos = p; }
    unsigned char u8() { return m_data[m_pos++]; }
    uint32_t u32() {
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) v = (v << 8) | u8();
        return v;
    }
    uint16_t u16() {
        const uint16_t hi = u8();
        return static_cast<uint16_t>((hi << 8) | u8());
    }
    /// Variable-length quantity; false if it runs past the end.
    bool vlq(uint32_t& out) {
        out = 0;
        for (int i = 0; i < 4; ++i) {
            if (!has(1)) return false;
            const unsigned char b = u8();
            out = (out << 7) | (b & 0x7F);
            if (!(b & 0x80)) return true;
        }
        return false;
    }
    std::string bytes(size_t n) {
        std::string s(reinterpret_cast<const char*>(m_data + m_pos), n);
        m_pos += n;
        return s;
    }

private:
    const unsigned char* m_data;
    size_t m_size;
    size_t m_pos = 0;
};

bool parseMidiTrack(Reader& r, size_t end, MidiTrack& track, std::string& error) {
    int tick = 0;
    unsigned char running = 0;
    // Open notes by channel and pitch, first in first out, so repeated pitches pair up in order.
    std::map<std::pair<int, int>, std::vector<size_t>> open;
    while (r.pos() < end) {
        uint32_t delta = 0;
        if (!r.vlq(delta)) { error = "MIDI: a delta time is cut short"; return false; }
        tick += static_cast<int>(delta);
        if (!r.has(1)) { error = "MIDI: the track ends inside an event"; return false; }
        unsigned char status = r.u8();
        if (status < 0x80) {
            // Running status: the data byte belongs to the last status.
            if (!running) { error = "MIDI: running status without a status byte"; return false; }
            r.seek(r.pos() - 1);
            status = running;
        } else if (status < 0xF0) {
            running = status;
        }
        if (status == 0xFF) {
            if (!r.has(1)) return false;
            const unsigned char type = r.u8();
            uint32_t len = 0;
            if (!r.vlq(len) || !r.has(len)) { error = "MIDI: a meta event is cut short"; return false; }
            const std::string data = r.bytes(len);
            if (type == 0x03 && track.name.empty()) track.name = data;
            else if (type == 0x51 && len == 3) {
                const int micros = (static_cast<unsigned char>(data[0]) << 16) | (static_cast<unsigned char>(data[1]) << 8) |
                                   static_cast<unsigned char>(data[2]);
                track.tempos.push_back({tick, micros});
            } else if (type == 0x58 && len >= 2) {
                const int power = std::min<int>(static_cast<unsigned char>(data[1]), 6);
                track.meters.push_back({tick, static_cast<unsigned char>(data[0]), 1 << power});
            } else if (type == 0x01 || type == 0x05) {
                track.texts.push_back({tick, type, data});
            }
            if (type == 0x2F) break;
        } else if (status == 0xF0 || status == 0xF7) {
            uint32_t len = 0;
            if (!r.vlq(len) || !r.has(len)) { error = "MIDI: a system event is cut short"; return false; }
            r.seek(r.pos() + len);
        } else {
            const int kind = status & 0xF0;
            const int channel = status & 0x0F;
            const int needed = (kind == 0xC0 || kind == 0xD0) ? 1 : 2;
            if (!r.has(static_cast<size_t>(needed))) { error = "MIDI: a channel event is cut short"; return false; }
            const int d1 = r.u8();
            const int d2 = needed == 2 ? r.u8() : 0;
            if (kind == 0x90 && d2 > 0) {
                MidiNote n;
                n.startTick = tick;
                n.pitch = d1;
                track.notes.push_back(n);
                open[{channel, d1}].push_back(track.notes.size() - 1);
            } else if (kind == 0x80 || (kind == 0x90 && d2 == 0)) {
                auto it = open.find({channel, d1});
                if (it != open.end() && !it->second.empty()) {
                    track.notes[it->second.front()].endTick = tick;
                    it->second.erase(it->second.begin());
                }
            }
        }
    }
    return true;
}

/// The phrase of a VOCALOID lyric line "phrase,phonetic,...": the text before the first comma
/// outside quotes, with "" standing for a quote and a quoted phrase unquoted. Empty gives "a".
std::string vsqLyricPhrase(const std::string& line) {
    int quotes = 0;
    size_t end = line.size();
    for (size_t i = 0; i < line.size(); ++i) {
        if (line[i] == '"') ++quotes;
        else if (line[i] == ',' && quotes % 2 == 0) { end = i; break; }
    }
    const std::string work = line.substr(0, end);
    std::string phrase;
    for (size_t i = 0; i < work.size(); ++i) {
        if (work[i] == '"' && i + 1 < work.size() && work[i + 1] == '"') {
            phrase += '"';
            ++i;
        } else {
            phrase += work[i];
        }
    }
    if (!phrase.empty() && phrase.front() == '"' && phrase.back() == '"') {
        phrase = phrase.size() > 2 ? phrase.substr(1, phrase.size() - 2) : "a";
    }
    return phrase.empty() ? "a" : phrase;
}

/// What the text of a VOCALOID (.vsq) track says, in file ticks.
struct VsqTrack {
    std::vector<Note> notes;
    std::vector<std::pair<double, double>> pit, pbs;
    int preMeasure = 0;                       ///< Only in the first track, like the mixer
    std::map<std::string, std::string> mixer; ///< "Mute0", "Solo0", "Panpot0"...
    bool vibrato = false;
};

/// The text of a VOCALOID (.vsq) track. A .vsq file is a standard MIDI file whose
/// text events carry the track as INI-like text: an [EventList] that places IDs on clocks, and
/// [ID#n] (Type=Anote, Length, Note#) and [h#n] (L0 = lyric) sections. The text is Shift-JIS.
VsqTrack vsqTrack(const MidiTrack& mt) {
    VsqTrack out;
    // Each text event starts with a header "DM:0000:" whose two colons are not part of the text.
    std::string text;
    for (const MidiText& t : mt.texts) {
        if (t.type != 0x01) continue;
        int colons = 0;
        for (char c : t.data) {
            if (c == ':') {
                ++colons;
                if (colons <= 2) continue;
            }
            if (colons < 2) continue;
            text += c;
        }
    }
    using Fields = std::map<std::string, std::string>;
    std::vector<std::pair<int, int>> events; ///< clock, ID number
    std::map<int, Fields> ids;
    std::map<int, Fields> handles;
    std::string section;
    size_t start = 0;
    while (start <= text.size()) {
        size_t nl = text.find('\n', start);
        std::string line = text.substr(start, nl == std::string::npos ? std::string::npos : nl - start);
        start = nl == std::string::npos ? text.size() + 1 : nl + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        if (line.front() == '[' && line.back() == ']') {
            section = line.substr(1, line.size() - 2);
            continue;
        }
        if (section == "EventList") {
            const size_t eq = line.find('=');
            if (eq == std::string::npos || line.substr(eq + 1) == "EOS") continue;
            const int clock = std::atoi(line.substr(0, eq).c_str());
            std::string rest = line.substr(eq + 1);
            size_t from = 0;
            while (from <= rest.size()) {
                size_t comma = rest.find(',', from);
                std::string item = rest.substr(from, comma == std::string::npos ? std::string::npos : comma - from);
                const size_t hash = item.find('#');
                if (hash != std::string::npos) events.emplace_back(clock, std::atoi(item.c_str() + hash + 1));
                if (comma == std::string::npos) break;
                from = comma + 1;
            }
            continue;
        }
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = line.substr(0, eq);
        const std::string value = toUtf8(line.substr(eq + 1));
        if (section == "PitchBendBPList" || section == "PitchBendSensBPList") {
            (section == "PitchBendBPList" ? out.pit : out.pbs).emplace_back(numberOf(key, 0), numberOf(value, 0));
            continue;
        }
        if (section == "Master" && key == "PreMeasure") out.preMeasure = std::clamp(tickOf(numberOf(value, 0)), 0, 64);
        if (section == "Mixer") out.mixer[key] = value;
        if (section.rfind("ID#", 0) == 0) {
            ids[std::atoi(section.c_str() + 3)][key] = value;
        } else if (section.rfind("h#", 0) == 0) {
            handles[std::atoi(section.c_str() + 2)][key] = value;
        }
    }

    for (const auto& [clock, id] : events) {
        auto idIt = ids.find(id);
        if (idIt == ids.end()) continue;
        const Fields& f = idIt->second;
        auto type = f.find("Type");
        if (type == f.end() || type->second != "Anote") continue;
        const auto noteNum = f.find("Note#");
        if (noteNum == f.end()) continue;
        const int pitch = std::atoi(noteNum->second.c_str());
        if (pitch < 0 || pitch > 127) continue;
        Note n;
        n.startTick = clock;
        const auto length = f.find("Length");
        n.lengthTicks = std::max(1, length != f.end() ? std::atoi(length->second.c_str()) : 1);
        n.noteNum = pitch;
        n.lyric = "a";
        const auto lyricRef = f.find("LyricHandle");
        if (lyricRef != f.end()) {
            const size_t hash = lyricRef->second.find('#');
            auto h = handles.find(hash == std::string::npos ? -1 : std::atoi(lyricRef->second.c_str() + hash + 1));
            if (h != handles.end()) {
                auto l0 = h->second.find("L0");
                if (l0 != h->second.end()) n.lyric = vsqLyricPhrase(l0->second);
            }
        }
        out.vibrato = out.vibrato || f.count("VibratoHandle") > 0;
        out.notes.push_back(n);
    }
    return out;
}

/// The notes of a standard MIDI track, in file ticks, with their lyrics.
std::vector<Note> midiNotes(const MidiTrack& mt, int& dropped) {
    std::unordered_map<int, std::string> lyricAt;
    for (const MidiText& t : mt.texts) lyricAt.emplace(t.tick, toUtf8(t.data));
    std::vector<Note> out;
    for (const MidiNote& mn : mt.notes) {
        if (mn.endTick < 0) { ++dropped; continue; }
        if (mn.pitch > 127) continue;
        Note n;
        n.startTick = mn.startTick;
        n.lengthTicks = std::max(1, mn.endTick - mn.startTick);
        n.noteNum = mn.pitch;
        auto it = lyricAt.find(mn.startTick);
        n.lyric = it != lyricAt.end() && !it->second.empty() ? it->second : "a";
        out.push_back(n);
    }
    return out;
}

/// The tracks of a standard MIDI file and its ticks per quarter; `label` names the format in the errors.
bool readSmf(const std::string& filePath, const char* label, std::vector<MidiTrack>& tracks, int& division, std::string& error) {
    std::string bytes;
    if (!readFile(filePath, bytes, error)) return false;
    Reader r(bytes);
    if (!r.has(14) || r.bytes(4) != "MThd") {
        error = std::string("Not a ") + label + " file (no MThd header)";
        return false;
    }
    const uint32_t headerLen = r.u32();
    const int format = r.u16();
    const int trackCount = r.u16();
    division = r.u16();
    if (headerLen < 6) { error = std::string(label) + ": the header is too short"; return false; }
    r.seek(8 + headerLen);
    if (division & 0x8000) { error = std::string(label) + ": SMPTE timing is not supported"; return false; }
    if (division <= 0) { error = std::string(label) + ": the timing division is zero"; return false; }
    if (format > 1) { error = std::string(label) + ": format 2 (independent sequences) is not supported"; return false; }

    for (int t = 0; t < trackCount; ++t) {
        if (!r.has(8)) break;
        const std::string id = r.bytes(4);
        const uint32_t len = r.u32();
        if (!r.has(len)) { error = std::string(label) + ": a track is cut short"; return false; }
        const size_t end = r.pos() + len;
        if (id != "MTrk") { r.seek(end); continue; }
        MidiTrack track;
        if (!parseMidiTrack(r, end, track, error)) return false;
        r.seek(end);
        tracks.push_back(std::move(track));
    }
    return true;
}

} // namespace

bool importMidi(const std::string& filePath, ProjectImport& out, std::string& error) {
    std::vector<MidiTrack> tracks;
    int division = 0;
    if (!readSmf(filePath, "MIDI", tracks, division, error)) return false;
    Project& project = out.project;
    project.tracks.clear();
    const double scale = static_cast<double>(kTicksPerBeat) / division;
    // Tempo changes, in the project's ticks: the first tempo is the project's, the others change it.
    std::vector<std::pair<int, int>> midiTempos;
    for (const MidiTrack& mt : tracks) midiTempos.insert(midiTempos.end(), mt.tempos.begin(), mt.tempos.end());
    std::stable_sort(midiTempos.begin(), midiTempos.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    project.tempo = midiTempos.empty() ? 120.0 : 60000000.0 / midiTempos.front().second;
    std::vector<TempoChange> tempoChanges;
    for (const auto& [midiTick, micros] : midiTempos) {
        if (micros <= 0) continue;
        tempoChanges.push_back({tickOf(midiTick * scale), 60000000.0 / micros});
    }
    project.tempoChanges = normalizedTempoChanges(project.tempo, tempoChanges);
    project.name = std::filesystem::path(filePath).stem().string();
    project.mode2 = true;
    int dropped = 0;
    for (const MidiTrack& mt : tracks) {
        std::vector<Note> notes = midiNotes(mt, dropped);
        if (notes.empty()) continue;
        Track track;
        track.name = mt.name.empty() ? "Layer " + std::to_string(project.tracks.size() + 1) : toUtf8(mt.name);
        for (Note& n : notes) {
            n.startTick = tickOf(n.startTick * scale);
            n.lengthTicks = std::max(1, tickOf(n.lengthTicks * scale));
        }
        track.notes = std::move(notes);
        sortAndNumber(track);
        project.tracks.push_back(std::move(track));
    }
    if (project.tracks.empty()) {
        error = "The MIDI file has no notes";
        return false;
    }
    giveLayersOwnColors(project.tracks);
    project.normalizeTracks();
    if (dropped > 0) out.warnings.push_back(std::to_string(dropped) + " notes without an end were left out.");
    return true;
}

bool importVsq(const std::string& filePath, ProjectImport& out, std::string& error) {
    std::vector<MidiTrack> tracks;
    int division = 0;
    if (!readSmf(filePath, "VSQ", tracks, division, error)) return false;
    const double scale = static_cast<double>(kTicksPerBeat) / division;
    std::vector<std::pair<double, double>> tempos;
    std::vector<MeterChange> meters; // with the tick, in the project's ticks
    std::vector<JsonLayer> layers;
    std::map<std::string, std::string> mixer;
    int preMeasure = 0, number = 0;
    bool vibrato = false, otherMeter = false;
    for (const MidiTrack& mt : tracks) {
        for (const auto& [tick, micros] : mt.tempos) {
            if (micros > 0) tempos.emplace_back(tick * scale, 60000000.0 / micros);
        }
        for (const MeterChange& m : mt.meters) meters.push_back({tickOf(m.measure * scale), m.beats, m.beatType});
        VsqTrack t = vsqTrack(mt);
        preMeasure = std::max(preMeasure, t.preMeasure);
        mixer.merge(t.mixer);
        vibrato = vibrato || t.vibrato;
        const bool sung = std::any_of(mt.texts.begin(), mt.texts.end(), [](const MidiText& x) { return x.type == 0x01; });
        if (!sung) continue; // the master track: the mixer does not count it
        const std::string n = std::to_string(number++);
        JsonLayer layer;
        layer.name = mt.name.empty() ? "Layer " + std::to_string(number) : toUtf8(mt.name);
        layer.steps = layer.relative = layer.ownGlide = true;
        layer.muted = numberOf(mixer["Mute" + n], 0) != 0.0;
        layer.solo = numberOf(mixer["Solo" + n], 0) != 0.0;
        layer.pan = std::clamp(numberOf(mixer["Panpot" + n], 0) / 64.0, -1.0, 1.0);
        double end = 0.0;
        for (Note& note : t.notes) {
            note.startTick = tickOf(note.startTick * scale);
            note.lengthTicks = std::max(1, tickOf(note.lengthTicks * scale));
            end = std::max(end, static_cast<double>(note.startTick) + note.lengthTicks);
        }
        for (auto* list : {&t.pit, &t.pbs}) {
            for (auto& point : *list) point.first *= scale;
        }
        layer.notes = std::move(t.notes);
        PitchRun run = vocaloidRun(std::move(t.pit), std::move(t.pbs), 0.0, end);
        if (!run.empty()) layer.runs.push_back(std::move(run));
        layers.push_back(std::move(layer));
    }
    // The time signatures are placed by tick here, and the pre-measure is counted in measures.
    std::stable_sort(meters.begin(), meters.end(), [](const auto& a, const auto& b) { return a.measure < b.measure; });
    int measure = 0, at = 0;
    double length = kTicksPerBeat * 4.0;
    for (MeterChange& m : meters) {
        otherMeter = otherMeter || m.beats != 4 || m.beatType != 4;
        measure += static_cast<int>(std::lround((m.measure - at) / length));
        at = m.measure;
        m.measure = measure;
        if (m.beats > 0) length = kTicksPerBeat * 4.0 * m.beats / m.beatType;
    }
    dropLeadIn(layers, tempos, ticksToMeasure(meters, preMeasure));
    if (!finishJsonImport(filePath, tempos, layers, out, error)) {
        error = "The VSQ file has no notes";
        return false;
    }
    if (otherMeter) out.warnings.push_back("Time signatures are not kept: the project is in 4/4.");
    if (vibrato) out.warnings.push_back("VOCALOID's own vibratos are not imported.");
    return true;
}

} // namespace utau::core

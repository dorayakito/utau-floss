// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/formats/ProjectImport.hpp"
#include "core/model/LayerColors.hpp"

#include "core/formats/JsonLite.hpp"
#include "core/formats/UstParser.hpp"
#include "core/formats/XmlLite.hpp"
#include "core/formats/UstxParser.hpp"
#include "core/formats/Encoding.hpp"
#include "core/model/TempoMap.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <cstdlib>
#include <exception>
#include <fstream>
#include <map>
#include <sstream>
#include <unordered_map>

namespace utau::core {

namespace {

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

constexpr double kSynthVBlicksPerTick = 705600000.0 / kTicksPerBeat; ///< Synthesizer V: 705600000 blicks per quarter note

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

// ---------------------------------------------------------------- MIDI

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

} // namespace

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

/// The notes of a VOCALOID (.vsq) track, in file ticks. A .vsq file is a standard MIDI file whose
/// text events carry the track as INI-like text: an [EventList] that places IDs on clocks, and
/// [ID#n] (Type=Anote, Length, Note#) and [h#n] (L0 = lyric) sections. The text is Shift-JIS.
std::vector<Note> vsqNotes(const MidiTrack& mt) {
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
        if (section.rfind("ID#", 0) == 0) {
            ids[std::atoi(section.c_str() + 3)][key] = value;
        } else if (section.rfind("h#", 0) == 0) {
            handles[std::atoi(section.c_str() + 2)][key] = value;
        }
    }

    std::vector<Note> out;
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
        out.push_back(n);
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

/// Reads a standard MIDI file, or a VOCALOID .vsq one when `vocaloid` is set.
bool importSmf(const std::string& filePath, bool vocaloid, ProjectImport& out, std::string& error) {
    std::string bytes;
    if (!readFile(filePath, bytes, error)) return false;
    const char* label = vocaloid ? "VSQ" : "MIDI";
    Reader r(bytes);
    if (!r.has(14) || r.bytes(4) != "MThd") {
        error = std::string("Not a ") + label + " file (no MThd header)";
        return false;
    }
    const uint32_t headerLen = r.u32();
    const int format = r.u16();
    const int trackCount = r.u16();
    const int division = r.u16();
    if (headerLen < 6) { error = std::string(label) + ": the header is too short"; return false; }
    r.seek(8 + headerLen);
    if (division & 0x8000) { error = std::string(label) + ": SMPTE timing is not supported"; return false; }
    if (division <= 0) { error = std::string(label) + ": the timing division is zero"; return false; }
    if (format > 1) { error = std::string(label) + ": format 2 (independent sequences) is not supported"; return false; }

    std::vector<MidiTrack> tracks;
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
        std::vector<Note> notes = vocaloid ? vsqNotes(mt) : midiNotes(mt, dropped);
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
        error = vocaloid ? "The VSQ file has no notes" : "The MIDI file has no notes";
        return false;
    }
    giveLayersOwnColors(project.tracks);
    project.normalizeTracks();
    if (dropped > 0) out.warnings.push_back(std::to_string(dropped) + " notes without an end were left out.");
    return true;
}

bool importMidi(const std::string& filePath, ProjectImport& out, std::string& error) {
    return importSmf(filePath, false, out, error);
}

bool importVsq(const std::string& filePath, ProjectImport& out, std::string& error) {
    return importSmf(filePath, true, out, error);
}

// ---------------------------------------------------------------- Synthesizer V

namespace {

/// The pitch curve of an SVP group (pitchDelta: flat [time, cents, time, cents, ...], time in blicks
/// on the group's timeline), moved to the project timeline in seconds. `begin`/`offset` are the
/// group's placement, as for its notes.
std::vector<std::pair<double, double>> svpPitchCurve(const json::Value& group, double begin, double offset, const TempoMap& timeline) {
    std::vector<std::pair<double, double>> curve;
    const auto& points = group["parameters"]["pitchDelta"]["points"].array;
    for (size_t k = 0; k + 1 < points.size(); k += 2) {
        const double blick = points[k].numberOr(0.0) + begin - offset;
        curve.emplace_back(timeline.secondsAt(blick / kSynthVBlicksPerTick), points[k + 1].numberOr(0.0));
    }
    std::stable_sort(curve.begin(), curve.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    return curve;
}

/// The curve sampled every 5 ms from `startSec` to `endSec`, as the note's own pitch bend (cents).
/// Empty when the curve is flat there, so the note keeps no bend at all.
std::vector<double> sampleSvpBend(const std::vector<std::pair<double, double>>& curve, double startSec, double endSec) {
    std::vector<double> bend;
    if (curve.empty() || endSec <= startSec) return bend;
    const size_t steps = static_cast<size_t>(std::max(1.0, std::ceil((endSec - startSec) * 1000.0 / 5.0)));
    bend.resize(steps + 1, 0.0);
    bool any = false;
    size_t at = 0;
    for (size_t i = 0; i <= steps; ++i) {
        const double t = startSec + static_cast<double>(i) * 0.005;
        while (at + 1 < curve.size() && curve[at + 1].first <= t) ++at;
        double cents = 0.0;
        if (t <= curve.front().first) cents = curve.front().second;
        else if (t >= curve.back().first) cents = curve.back().second;
        else {
            const auto& a = curve[at];
            const auto& b = curve[at + 1];
            const double span = b.first - a.first;
            cents = span > 1e-12 ? a.second + (b.second - a.second) * (t - a.first) / span : b.second;
        }
        bend[i] = cents;
        any = any || std::abs(cents) > 1e-9;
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
        // Where the notes are: the library groups the track refers to, and in older files the
        // track's own groups. The main group of an old file holds its notes directly.
        struct Source { const json::Value* group; double begin; double offset; };
        std::vector<Source> sources;
        if (!trackNode["mainGroup"]["notes"].array.empty()) sources.push_back({&trackNode["mainGroup"], 0.0, 0.0});
        for (const json::Value& ref : trackNode["groups"].array) {
            auto it = groupByUuid.find(ref["groupID"].stringOr(""));
            const json::Value* group = it != groupByUuid.end() ? it->second : &ref;
            sources.push_back({group, ref["blickAbsoluteBegin"].numberOr(0.0), ref["blickOffset"].numberOr(0.0)});
        }
        for (const Source& src : sources) {
            const json::Value& group = *src.group;
            const double begin = src.begin;
            const double offset = src.offset;
            const auto curve = svpPitchCurve(group, begin, offset, timeline);
            for (const json::Value& sn : group["notes"].array) {
                // Sung notes, singing and rap; other kinds are not voice.
                const std::string type = sn["musicalType"].stringOr("singing");
                if (type != "singing" && type != "rap") continue;
                // The onset is inside the group: shift it to the project and to the group's start.
                const double onsetTick = (sn["onset"].numberOr(0.0) + begin - offset) / kSynthVBlicksPerTick;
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
                n.pitchBend = sampleSvpBend(curve, onsetSec, endSec);
                n.noteNum = keyOf(sn["pitch"].numberOr(60.0));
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

// ---------------------------------------------------------------- UFData and TuneLab

namespace {

/// A stretch of pitch: (tick, semitones) points, absolute or relative to the note.
using PitchRun = std::vector<std::pair<double, double>>;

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

/// Shared by UFData and TuneLab: tempo at ticks (480 per quarter), then each layer's notes with their bends.
struct JsonLayer {
    std::string name;
    bool muted = false, solo = false;
    double volume = 1.0, pan = 0.0;
    std::vector<Note> notes;
    std::vector<PitchRun> runs;
    bool steps = false, relative = false;
};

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

} // namespace

bool importUfData(const std::string& filePath, ProjectImport& out, std::string& error) {
    json::Value doc;
    if (!readJsonProject(filePath, "UtaFormatix Data", doc, error)) return false;
    const json::Value& p = doc["project"];
    if (!p.isObject() || !p["tracks"].isArray()) {
        error = "Not a UtaFormatix Data file (no project tracks)";
        return false;
    }
    if (doc["formatVersion"].numberOr(1) > 1) out.warnings.push_back("This file is from a newer UtaFormatix Data version; parts may be missing.");
    std::vector<std::pair<double, double>> tempos;
    for (const json::Value& t : p["tempos"].array) tempos.emplace_back(t["tickPosition"].numberOr(0), t["bpm"].numberOr(120));
    for (const json::Value& ts : p["timeSignatures"].array) {
        if (ts["numerator"].numberOr(4) != 4 || ts["denominator"].numberOr(4) != 4) {
            out.warnings.push_back("Time signatures are not kept: the project is in 4/4.");
            break;
        }
    }
    std::vector<JsonLayer> layers;
    int phonemes = 0;
    for (const json::Value& t : p["tracks"].array) {
        JsonLayer layer;
        layer.name = t["name"].stringOr("");
        layer.steps = true;
        for (const json::Value& n : t["notes"].array) {
            const double on = n["tickOn"].numberOr(0), off = n["tickOff"].numberOr(on + 480);
            layer.notes.push_back(jsonNote(on, off - on, n["key"].numberOr(60), n["lyric"].stringOr("")));
            if (!n["phoneme"].stringOr("").empty()) ++phonemes;
        }
        const json::Value& pitch = t["pitch"];
        if (pitch.isObject()) {
            layer.relative = !(pitch["isAbsolute"].kind == json::Value::Kind::Bool ? pitch["isAbsolute"].boolean : true);
            const auto& ticks = pitch["ticks"].array;
            const auto& values = pitch["values"].array;
            PitchRun run;
            for (size_t i = 0; i < ticks.size() && i < values.size(); ++i) {
                const double tick = ticks[i].numberOr(0);
                if (values[i].isNull()) {
                    // Back to the notes: the run holds its last value up to here.
                    if (!run.empty()) {
                        run.emplace_back(tick, run.back().second);
                        layer.runs.push_back(std::move(run));
                        run.clear();
                    }
                    continue;
                }
                run.emplace_back(tick, values[i].numberOr(0));
            }
            if (!run.empty()) { // the last value holds to the end of the notes
                double end = run.back().first;
                for (const Note& n : layer.notes) end = std::max(end, static_cast<double>(n.startTick + n.lengthTicks));
                run.emplace_back(end, run.back().second);
                layer.runs.push_back(std::move(run));
            }
        }
        layers.push_back(std::move(layer));
    }
    if (!finishJsonImport(filePath, tempos, layers, out, error)) return false;
    if (phonemes > 0) out.warnings.push_back("Phonemes are not imported; the lyrics are used.");
    return true;
}

bool importTlp(const std::string& filePath, ProjectImport& out, std::string& error) {
    json::Value doc;
    if (!readJsonProject(filePath, "TuneLab", doc, error)) return false;
    if (!doc["tracks"].isArray()) {
        error = "Not a TuneLab project (no tracks)";
        return false;
    }
    std::vector<std::pair<double, double>> tempos;
    for (const json::Value& t : doc["tempos"].array) tempos.emplace_back(t["pos"].numberOr(0), t["bpm"].numberOr(120));
    for (const json::Value& ts : doc["timeSignatures"].array) {
        if (ts["numerator"].numberOr(4) != 4 || ts["denominator"].numberOr(4) != 4) {
            out.warnings.push_back("Time signatures are not kept: the project is in 4/4.");
            break;
        }
    }
    std::vector<JsonLayer> layers;
    int audioParts = 0;
    for (const json::Value& t : doc["tracks"].array) {
        JsonLayer layer;
        layer.name = t["name"].stringOr("");
        layer.muted = t["mute"].kind == json::Value::Kind::Bool && t["mute"].boolean;
        layer.solo = t["solo"].kind == json::Value::Kind::Bool && t["solo"].boolean;
        for (const json::Value& part : t["parts"].array) {
            if (part["type"].stringOr("midi") != "midi") { ++audioParts; continue; }
            const double pos = part["pos"].numberOr(0);
            for (const json::Value& n : part["notes"].array) {
                layer.notes.push_back(jsonNote(pos + n["pos"].numberOr(0), n["dur"].numberOr(480), n["pitch"].numberOr(60), n["lyric"].stringOr("")));
            }
            for (const json::Value& segment : part["pitch"].array) {
                PitchRun run;
                for (size_t i = 0; i + 1 < segment.array.size(); i += 2) {
                    run.emplace_back(pos + segment.array[i].numberOr(0), segment.array[i + 1].numberOr(60));
                }
                if (!run.empty()) layer.runs.push_back(std::move(run));
            }
        }
        layers.push_back(std::move(layer));
    }
    if (!finishJsonImport(filePath, tempos, layers, out, error)) return false;
    if (audioParts > 0) out.warnings.push_back("Audio parts are not imported.");
    return true;
}

// ---------------------------------------------------------------- DiffSinger and DiffScope

namespace {

/// "C4", "D#4", "Eb3", "C#4+12" (cents after the octave) as a MIDI key with its cents; -1 when it is not a note.
double dsNoteKey(const std::string& name) {
    static const int kSteps[] = {9, 11, 0, 2, 4, 5, 7}; // A B C D E F G
    if (name.empty()) return -1;
    const char letter = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
    if (letter < 'A' || letter > 'G') return -1;
    int key = kSteps[letter - 'A'];
    size_t i = 1;
    for (; i < name.size() && (name[i] == '#' || name[i] == 'b'); ++i) key += name[i] == '#' ? 1 : -1;
    char* end = nullptr;
    const long octave = std::strtol(name.c_str() + i, &end, 10);
    if (end == name.c_str() + i) return -1;
    double cents = 0.0;
    if (*end == '+' || *end == '-') cents = std::strtod(end, nullptr);
    return key + (octave + 1) * 12 + cents / 100.0;
}

std::vector<std::string> words(const std::string& s) {
    std::vector<std::string> out;
    std::istringstream in(s);
    for (std::string w; in >> w;) out.push_back(w);
    return out;
}

} // namespace

bool importDs(const std::string& filePath, ProjectImport& out, std::string& error) {
    std::string text;
    if (!readFile(filePath, text, error)) return false;
    json::Value doc;
    if (!json::parse(text, doc, error) || !(doc.isArray() || doc.isObject())) {
        error = std::string("Not a DiffSinger script") + (error.empty() ? "" : ": " + error);
        return false;
    }
    // A script is a list of segments (one object: a single segment), each placed by its offset in seconds.
    // Without a tempo, the project is at 120 BPM: 960 ticks a second.
    constexpr double kTicksPerSec = 960.0;
    std::vector<const json::Value*> segments;
    if (doc.isObject()) segments.push_back(&doc);
    for (const json::Value& s : doc.array) segments.push_back(&s);
    JsonLayer layer;
    layer.name = std::filesystem::path(filePath).stem().string();
    bool missingText = false;
    for (const json::Value* seg : segments) {
        const json::Value& s = *seg;
        const double offset = s["offset"].numberOr(0.0);
        const auto keys = words(s["note_seq"].stringOr(""));
        const auto durs = words(s["note_dur"].stringOr(""));
        const auto slurs = words(s["note_slur"].stringOr(""));
        const auto lyrics = words(s["text"].stringOr(""));
        if (lyrics.empty() && !keys.empty()) missingText = true;
        double sec = offset;
        size_t word = 0;
        for (size_t i = 0; i < keys.size() && i < durs.size(); ++i) {
            const double dur = std::strtod(durs[i].c_str(), nullptr);
            const bool slur = i < slurs.size() && slurs[i] == "1";
            // The text has one word per note that is not a slur, rests (SP, AP) included.
            const std::string lyric = slur ? std::string("+") : word < lyrics.size() ? lyrics[word] : std::string("a");
            if (!slur) ++word;
            const double key = dsNoteKey(keys[i]);
            if (key >= 0 && dur > 0 && lyric != "SP" && lyric != "AP") {
                layer.notes.push_back(jsonNote(sec * kTicksPerSec, dur * kTicksPerSec, std::round(key), lyric));
            }
            sec += dur;
        }
        // The f0 in Hz every f0_timestep seconds from the offset; 0 or less: no pitch there.
        const auto f0 = words(s["f0_seq"].stringOr(""));
        const double step = std::strtod(s["f0_timestep"].stringOr("0.005").c_str(), nullptr);
        PitchRun run;
        for (size_t i = 0; i < f0.size() && step > 0; ++i) {
            const double hz = std::strtod(f0[i].c_str(), nullptr);
            const double tick = (offset + static_cast<double>(i) * step) * kTicksPerSec;
            if (hz > 0 && std::isfinite(hz)) {
                run.emplace_back(tick, 69.0 + 12.0 * std::log2(hz / 440.0));
            } else if (!run.empty()) {
                layer.runs.push_back(std::move(run));
                run.clear();
            }
        }
        if (!run.empty()) layer.runs.push_back(std::move(run));
    }
    std::vector<JsonLayer> layers;
    layers.push_back(std::move(layer));
    if (!finishJsonImport(filePath, {{0.0, 120.0}}, layers, out, error)) return false;
    out.warnings.push_back("Phonemes are not imported; the lyrics are used.");
    if (missingText) out.warnings.push_back("Segments without text are sung on \"a\".");
    return true;
}

bool importDspx(const std::string& filePath, ProjectImport& out, std::string& error) {
    std::string text;
    if (!readFile(filePath, text, error)) return false;
    if (text.size() >= 4 && static_cast<unsigned char>(text[0]) == 0x28 && static_cast<unsigned char>(text[1]) == 0xB5 &&
        static_cast<unsigned char>(text[2]) == 0x2F && static_cast<unsigned char>(text[3]) == 0xFD) {
        error = "This DiffScope project is compressed (zstd), which UTAU FLOSS does not read yet. Save it uncompressed to import it.";
        return false;
    }
    json::Value doc;
    if (!json::parse(text, doc, error) || !doc.isObject() || !doc["content"].isObject()) {
        error = std::string("Not a DiffScope project") + (error.empty() ? "" : ": " + error);
        return false;
    }
    if (doc["version"].stringOr("1.0.0") != "1.0.0") out.warnings.push_back("This file is from a newer DiffScope version; parts may be missing.");
    const json::Value& content = doc["content"];
    // 480 ticks per quarter, as here. A note's position counts from the start of its clip's content.
    std::vector<std::pair<double, double>> tempos;
    for (const json::Value& t : content["timeline"]["tempos"].array) tempos.emplace_back(t["pos"].numberOr(0), t["value"].numberOr(120));
    for (const json::Value& ts : content["timeline"]["timeSignatures"].array) {
        if (ts["numerator"].numberOr(4) != 4 || ts["denominator"].numberOr(4) != 4) {
            out.warnings.push_back("Time signatures are not kept: the project is in 4/4.");
            break;
        }
    }
    std::vector<JsonLayer> layers;
    int audioClips = 0;
    bool pitch = false;
    for (const json::Value& t : content["tracks"].array) {
        JsonLayer layer;
        layer.name = t["name"].stringOr("");
        const json::Value& c = t["control"];
        layer.muted = c["mute"].kind == json::Value::Kind::Bool && c["mute"].boolean;
        layer.solo = c["solo"].kind == json::Value::Kind::Bool && c["solo"].boolean;
        layer.volume = std::clamp(std::pow(10.0, c["gain"].numberOr(0.0) / 20.0), 0.0, 2.0); // gain in dB
        layer.pan = std::clamp(c["pan"].numberOr(0.0), -1.0, 1.0);
        for (const json::Value& clip : t["clips"].array) {
            if (clip["type"].stringOr("") != "singing") { ++audioClips; continue; }
            const json::Value& time = clip["time"];
            const double clipStart = time["clipStart"].numberOr(0), clipLen = time["clipLen"].numberOr(0);
            const double origin = time["pos"].numberOr(0) - clipStart;
            for (const json::Value& n : clip["notes"].array) {
                const double pos = n["pos"].numberOr(0);
                if (pos < clipStart || (clipLen > 0 && pos >= clipStart + clipLen)) continue; // trimmed away
                layer.notes.push_back(jsonNote(origin + pos, n["length"].numberOr(480), n["keyNum"].numberOr(60), n["lyric"].stringOr("")));
            }
            for (const auto& [name, param] : clip["params"].object) {
                if (name == "pitch" && (!param["edited"].array.empty() || !param["original"].array.empty())) pitch = true;
            }
        }
        layers.push_back(std::move(layer));
    }
    if (!finishJsonImport(filePath, tempos, layers, out, error)) return false;
    if (pitch) out.warnings.push_back("The pitch line is not imported: the notes keep their own.");
    if (audioClips > 0) out.warnings.push_back("Audio parts are not imported.");
    return true;
}

// ---------------------------------------------------------------- MusicXML

namespace {

/// MIDI-style note number of a <pitch>, or -1 when it has no usable step.
int musicXmlPitch(const xml::Element& pitch) {
    const std::string step = pitch.childText("step");
    static const std::map<std::string, int> kSteps = {{"C", 0}, {"D", 2}, {"E", 4}, {"F", 5}, {"G", 7}, {"A", 9}, {"B", 11}};
    auto it = kSteps.find(step);
    if (it == kSteps.end()) return -1;
    // A number past the keyboard (or none at all) cannot overflow the sum: kept within the MIDI range.
    const double alter = std::atof(pitch.childText("alter", "0").c_str());
    const double octave = std::atof(pitch.childText("octave", "4").c_str());
    if (!std::isfinite(alter) || !std::isfinite(octave)) return -1;
    const double key = (std::clamp(std::trunc(octave), -2.0, 11.0) + 1) * 12 + it->second + std::clamp(std::round(alter), -12.0, 12.0);
    if (key < 0.0 || key > 127.0) return -1;
    return static_cast<int>(key);
}

} // namespace

bool importMusicXml(const std::string& filePath, ProjectImport& out, std::string& error) {
    std::string text;
    if (!readFile(filePath, text, error)) return false;
    auto root = xml::parse(text, error);
    if (!root) {
        error = "Not a MusicXML file: " + error;
        return false;
    }
    if (root->name != "score-partwise") {
        error = root->name == "score-timewise" ? "MusicXML: score-timewise files are not supported"
                                               : "Not a MusicXML score (no score-partwise root)";
        return false;
    }

    // Part names come from the part list, by id.
    std::map<std::string, std::string> partNames;
    if (const xml::Element* list = root->child("part-list")) {
        for (const xml::Element* sp : list->childrenNamed("score-part")) {
            partNames[sp->attribute("id")] = sp->childText("part-name", "Layer");
        }
    }

    Project& project = out.project;
    project.tracks.clear();
    project.tempo = 120.0;
    project.name = std::filesystem::path(filePath).stem().string();
    project.mode2 = true;
    std::vector<std::pair<int, double>> soundTempos; // (tick, bpm) from <sound tempo>, in score order
    int ignoredParts = 0;
    int chordNotes = 0;

    for (const xml::Element* part : root->childrenNamed("part")) {
        Track track;
        track.name = partNames.count(part->attribute("id")) ? partNames[part->attribute("id")] : "Layer";
        int divisions = 1;     // divisions per quarter note, from <attributes>
        long cursor = 0;       // in divisions, from the start of the part
        long lastStart = 0;    // start of the last non-chord note
        double partTempo = -1; // first <sound tempo> of this part
        for (const xml::Element* measure : part->childrenNamed("measure")) {
            for (const auto& childPtr : measure->children) {
                const xml::Element* el = childPtr.get();
                if (el->name == "attributes") {
                    const std::string d = el->childText("divisions");
                    if (!d.empty() && std::atoi(d.c_str()) > 0) divisions = std::atoi(d.c_str());
                } else if (el->name == "direction") {
                    if (const xml::Element* snd = el->child("sound")) {
                        const std::string t = snd->attribute("tempo");
                        if (!t.empty()) {
                            const double bpm = std::atof(t.c_str());
                            if (bpm > 0) {
                                soundTempos.emplace_back(tickOf(static_cast<double>(cursor) * kTicksPerBeat / divisions), bpm);
                                if (partTempo < 0) partTempo = bpm;
                            }
                        }
                    }
                } else if (el->name == "backup") {
                    cursor -= std::atol(el->childText("duration", "0").c_str());
                } else if (el->name == "forward") {
                    cursor += std::atol(el->childText("duration", "0").c_str());
                } else if (el->name == "note") {
                    if (el->child("grace")) continue; // grace notes have no duration
                    const bool isChord = el->child("chord") != nullptr;
                    const bool isRest = el->child("rest") != nullptr;
                    const long dur = std::atol(el->childText("duration", "0").c_str());
                    const long start = isChord ? lastStart : cursor;
                    if (isChord) ++chordNotes;
                    if (!isRest && el->child("pitch")) {
                        const int pitch = musicXmlPitch(*el->child("pitch"));
                        if (pitch >= 0 && pitch <= 127) {
                            const int startTick = tickOf(static_cast<double>(start) * kTicksPerBeat / divisions);
                            const int lengthTicks = std::max(1, tickOf(static_cast<double>(dur) * kTicksPerBeat / divisions));
                            // A tie that ends here continues the note of the same pitch that ends at this point.
                            bool tiedOn = false;
                            for (const xml::Element* tie : el->childrenNamed("tie")) {
                                if (tie->attribute("type") == "stop") tiedOn = true;
                            }
                            Note* previous = nullptr;
                            if (tiedOn) {
                                for (auto it = track.notes.rbegin(); it != track.notes.rend(); ++it) {
                                    if (it->noteNum == pitch && it->startTick + it->lengthTicks == startTick) { previous = &*it; break; }
                                }
                            }
                            if (previous) {
                                previous->lengthTicks += lengthTicks;
                            } else {
                                Note n;
                                n.startTick = startTick;
                                n.lengthTicks = lengthTicks;
                                n.noteNum = pitch;
                                // Lyric: the first <lyric> text of the note, else "a".
                                std::string lyric;
                                for (const xml::Element* ly : el->childrenNamed("lyric")) {
                                    const std::string t = ly->childText("text");
                                    if (!t.empty()) { lyric = t; break; }
                                }
                                n.lyric = lyric.empty() ? "a" : lyric;
                                track.notes.push_back(n);
                            }
                        }
                    }
                    if (!isChord) {
                        lastStart = cursor;
                        cursor += dur;
                    }
                }
            }
        }
        if (track.notes.empty()) { ++ignoredParts; continue; }
        sortAndNumber(track);
        project.tracks.push_back(std::move(track));
    }
    if (project.tracks.empty()) {
        error = "The MusicXML score has no notes";
        return false;
    }
    giveLayersOwnColors(project.tracks);
    project.normalizeTracks();
    std::stable_sort(soundTempos.begin(), soundTempos.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    if (!soundTempos.empty()) project.tempo = soundTempos.front().second;
    std::vector<TempoChange> changes;
    for (const auto& [tick, bpm] : soundTempos) changes.push_back({tick, bpm});
    project.tempoChanges = normalizedTempoChanges(project.tempo, changes);
    if (ignoredParts > 0) out.warnings.push_back(std::to_string(ignoredParts) + " parts without notes were left out.");
    if (chordNotes > 0) out.warnings.push_back("Chord notes are imported as notes that start together with the note above them.");
    return true;
}

// ---------------------------------------------------------------- dispatch

const std::vector<std::string>& importableExtensions() {
    static const std::vector<std::string> list = {"ust", "ustx", "mid", "midi", "vsq", "svp", "ufdata", "tlp", "ds", "dspx", "musicxml", "xml"};
    return list;
}

bool isImportableFile(const std::string& filePath) {
    const std::string ext = lowerExtension(filePath);
    const auto& list = importableExtensions();
    return std::find(list.begin(), list.end(), ext) != list.end();
}

namespace {

bool importByExtension(const std::string& filePath, ProjectImport& out, std::string& error) {
    const std::string ext = lowerExtension(filePath);
    if (ext == "ust") {
        bool embedded = false;
        if (!loadUstFile(filePath, out.project, embedded)) {
            error = "Could not read the file.";
            return false;
        }
        return true;
    }
    if (ext == "ustx") {
        UstxImportResult result;
        if (!loadUstxFile(filePath, result, error)) return false;
        out.project = std::move(result.project);
        out.warnings = std::move(result.warnings);
        return true;
    }
    if (ext == "mid" || ext == "midi") return importMidi(filePath, out, error);
    if (ext == "vsq") return importVsq(filePath, out, error);
    if (ext == "svp") return importSvp(filePath, out, error);
    if (ext == "ufdata") return importUfData(filePath, out, error);
    if (ext == "tlp") return importTlp(filePath, out, error);
    if (ext == "ds") return importDs(filePath, out, error);
    if (ext == "dspx") return importDspx(filePath, out, error);
    if (ext == "musicxml" || ext == "xml") return importMusicXml(filePath, out, error);

    std::string list;
    for (const auto& e : importableExtensions()) list += (list.empty() ? "." : ", .") + e;
    error = "This format is not supported yet. Supported: " + list;
    return false;
}

} // namespace

void dropUnusableValues(Project& project) {
    for (auto& track : project.tracks) {
        for (auto& n : track.notes) {
            for (double& cents : n.pitchBend) {
                if (!std::isfinite(cents)) cents = 0.0;
            }
            for (auto& p : n.pitchPoints) {
                if (!std::isfinite(p.widthMs)) p.widthMs = PitchControlPoint{}.widthMs;
                if (!std::isfinite(p.pitchOffsetSemis)) p.pitchOffsetSemis = 0.0;
            }
            if (!std::isfinite(n.pbsTimeMs)) n.pbsTimeMs = Note{}.pbsTimeMs;
            if (!std::isfinite(n.pbsPitchSemis)) n.pbsPitchSemis = 0.0;
            if (!std::isfinite(n.portamentoMs)) n.portamentoMs = Note{}.portamentoMs;
        }
    }
}

void dropNotesPastLimit(Project& project, std::vector<std::string>& warnings) {
    const TempoMap tempo = tempoMapOf(project);
    size_t dropped = 0;
    for (auto& track : project.tracks) {
        const auto past = [&tempo](const Note& n) {
            return tempo.secondsAt(static_cast<double>(n.startTick) + n.lengthTicks) > kMaxImportSeconds;
        };
        const auto before = track.notes.size();
        track.notes.erase(std::remove_if(track.notes.begin(), track.notes.end(), past), track.notes.end());
        dropped += before - track.notes.size();
    }
    if (dropped > 0) warnings.push_back("Notes more than an hour from the start were left out.");
}

bool importProjectFile(const std::string& filePath, ProjectImport& out, std::string& error) {
    // A damaged file must give an error, never take the app down with it.
    try {
        if (!importByExtension(filePath, out, error)) return false;
    } catch (const std::exception&) {
        out = ProjectImport{};
        error = "The file is damaged or not in the format its name says.";
        return false;
    }
    dropUnusableValues(out.project);
    dropNotesPastLimit(out.project, out.warnings);
    return true;
}

} // namespace utau::core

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
#include <fstream>
#include <map>
#include <sstream>
#include <unordered_map>

namespace utau::core {

namespace {

constexpr double kSynthVTicksPerSecond = 705600000.0; ///< Synthesizer V "blick" units

bool readFile(const std::string& path, std::string& out, std::string& error) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        error = "Cannot open " + path;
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

/// Ticks of this project from a count of quarter notes.
int quartersToTicks(double quarters) {
    return static_cast<int>(std::lround(quarters * kTicksPerBeat));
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
        tempoChanges.push_back({static_cast<int>(std::lround(midiTick * scale)), 60000000.0 / micros});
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
            n.startTick = static_cast<int>(std::lround(n.startTick * scale));
            n.lengthTicks = std::max(1, static_cast<int>(std::lround(n.lengthTicks * scale)));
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
std::vector<std::pair<double, double>> svpPitchCurve(const json::Value& group, double begin, double offset) {
    std::vector<std::pair<double, double>> curve;
    const auto& points = group["parameters"]["pitchDelta"]["points"].array;
    for (size_t k = 0; k + 1 < points.size(); k += 2) {
        const double blick = points[k].numberOr(0.0) + begin - offset;
        curve.emplace_back(blick / kSynthVTicksPerSecond, points[k + 1].numberOr(0.0));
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

    // The tempo entries sit on the notes' own timeline (blicks, seconds in disguise): each change
    // becomes the tick where the tempo before it has run for the same time.
    std::vector<std::pair<double, double>> svpTempos; // (seconds, bpm)
    for (const json::Value& t : doc["time"]["tempo"].array) {
        svpTempos.emplace_back(t["position"].numberOr(0.0) / kSynthVTicksPerSecond, t["bpm"].numberOr(120.0));
    }
    std::stable_sort(svpTempos.begin(), svpTempos.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    const double tempo = svpTempos.empty() ? 120.0 : svpTempos.front().second;
    std::vector<TempoChange> tempoChanges;
    if (!svpTempos.empty()) {
        double lastSec = svpTempos.front().first, lastTick = 0.0, lastBpm = svpTempos.front().second;
        for (size_t i = 1; i < svpTempos.size(); ++i) {
            const auto [sec, bpm] = svpTempos[i];
            lastTick += std::max(0.0, sec - lastSec) * TempoMap::clampBpm(lastBpm) / 60.0 * kTicksPerBeat;
            tempoChanges.push_back({static_cast<int>(std::lround(lastTick)), bpm});
            lastSec = std::max(lastSec, sec);
            lastBpm = bpm;
        }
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
            const auto curve = svpPitchCurve(group, begin, offset);
            for (const json::Value& sn : group["notes"].array) {
                // Sung notes, singing and rap; other kinds are not voice.
                const std::string type = sn["musicalType"].stringOr("singing");
                if (type != "singing" && type != "rap") continue;
                // The onset is inside the group: shift it to the project and to the group's start.
                const double onsetSec = (sn["onset"].numberOr(0.0) + begin - offset) / kSynthVTicksPerSecond;
                const double endSec = onsetSec + sn["duration"].numberOr(0.0) / kSynthVTicksPerSecond;
                Note n;
                // Start and end are placed separately, so the notes meet exactly where they touch.
                n.startTick = static_cast<int>(std::lround(timeline.ticksAt(onsetSec)));
                const int endTick = static_cast<int>(std::lround(timeline.ticksAt(endSec)));
                n.lengthTicks = std::max(1, endTick - n.startTick);
                // SVP's pitch is the curve alone: no automatic portamento between the notes.
                n.portamentoMs = 0.0;
                n.pbStartMs = 0.0;
                n.pitchBend = sampleSvpBend(curve, onsetSec, endSec);
                n.noteNum = std::clamp(static_cast<int>(sn["pitch"].numberOr(60.0)), 0, 127);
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

// ---------------------------------------------------------------- MusicXML

namespace {

/// MIDI-style note number of a <pitch>, or -1 when it has no usable step.
int musicXmlPitch(const xml::Element& pitch) {
    const std::string step = pitch.childText("step");
    static const std::map<std::string, int> kSteps = {{"C", 0}, {"D", 2}, {"E", 4}, {"F", 5}, {"G", 7}, {"A", 9}, {"B", 11}};
    auto it = kSteps.find(step);
    if (it == kSteps.end()) return -1;
    const int alter = static_cast<int>(std::lround(std::atof(pitch.childText("alter", "0").c_str())));
    const int octave = std::atoi(pitch.childText("octave", "4").c_str());
    return (octave + 1) * 12 + it->second + alter;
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
                                soundTempos.emplace_back(static_cast<int>(std::lround(static_cast<double>(cursor) * kTicksPerBeat / divisions)), bpm);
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
                            const int startTick = static_cast<int>(std::lround(static_cast<double>(start) * kTicksPerBeat / divisions));
                            const int lengthTicks = std::max(1, static_cast<int>(std::lround(static_cast<double>(dur) * kTicksPerBeat / divisions)));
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
    static const std::vector<std::string> list = {"ust", "ustx", "mid", "midi", "vsq", "svp", "musicxml", "xml"};
    return list;
}

bool isImportableFile(const std::string& filePath) {
    const std::string ext = lowerExtension(filePath);
    const auto& list = importableExtensions();
    return std::find(list.begin(), list.end(), ext) != list.end();
}

bool importProjectFile(const std::string& filePath, ProjectImport& out, std::string& error) {
    const std::string ext = lowerExtension(filePath);
    if (ext == "ust") {
        bool embedded = false;
        if (!loadUstFile(filePath, out.project, embedded)) {
            error = "Cannot open " + filePath;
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
    if (ext == "musicxml" || ext == "xml") return importMusicXml(filePath, out, error);

    std::string list;
    for (const auto& e : importableExtensions()) list += (list.empty() ? "." : ", .") + e;
    error = "This format is not supported yet. Supported: " + list;
    return false;
}

} // namespace utau::core

// SPDX-License-Identifier: GPL-3.0-or-later
// Writing projects in other formats: each file read back by this program keeps notes, lyrics,
// tempo and, where the format has a place for it, the pitch line.
#include "core/formats/JsonLite.hpp"
#include "core/formats/ProjectExport.hpp"
#include "core/formats/ProjectImport.hpp"
#include "core/formats/ReaperProject.hpp"
#include "core/formats/UstxParser.hpp"
#include "core/formats/XmlLite.hpp"
#include "core/model/PitchCurve.hpp"
#include "core/model/TempoMap.hpp"
#include "core/formats/WavFile.hpp"
#include "core/system/AtomicFile.hpp"
#include "core/system/TempFiles.hpp"
#include "ui/dialogs/ExportNames.hpp"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace {
using namespace utau::core;
namespace fs = std::filesystem;

void check(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}

fs::path dir() {
    static const fs::path d = [] {
        auto p = uniqueTempPath("export-test", "");
        fs::create_directories(p);
        return p;
    }();
    return d;
}

/// Three notes at 150 bpm, a tempo change, a rest, a held note and a bend on the second note.
Project sample() {
    Project p;
    p.name = "song";
    p.tempo = 150.0;
    p.tempoChanges = {{1920, 100.0}};
    Track& t = p.tracks.front();
    t.name = "Lead";
    const auto note = [](int start, int len, int key, const char* lyric) {
        Note n;
        n.startTick = start;
        n.lengthTicks = len;
        n.noteNum = key;
        n.lyric = lyric;
        n.portamentoMs = 0.0;
        return n;
    };
    t.notes = {note(480, 480, 60, "a"), note(960, 480, 64, "- ka"), note(1440, 480, 64, "+"), note(1920, 480, 67, "R"),
               note(2400, 960, 62, "sa")};
    // A bend of +100 cents over the whole second note (Mode1).
    t.notes[1].pitchBend.assign(200, 100.0);
    for (int i = 0; i < static_cast<int>(t.notes.size()); ++i) t.notes[static_cast<size_t>(i)].id = i + 1;
    return p;
}

std::string write(const std::string& id, ExportReport* reportOut = nullptr) {
    const auto* f = [&]() -> const ExportFormat* {
        for (const auto& x : exportFormats()) if (x.id == id) return &x;
        return nullptr;
    }();
    check(f != nullptr, id + ": listed");
    const std::string path = (dir() / ("song." + f->extension)).string();
    ExportReport report;
    std::string error;
    check(exportProject(sample(), id, path, report, error), id + ": written " + error);
    if (reportOut) *reportOut = report;
    return path;
}

std::string slurp(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

/// The sung notes came back where they were (the rest is a gap).
void sameNotes(const Project& back, const std::string& what, const std::string& second = "ka") {
    check(!back.tracks.empty(), what + ": a layer");
    const auto& n = back.tracks.front().notes;
    check(n.size() == 4, what + ": four sung notes, got " + std::to_string(n.size()));
    if (n.size() != 4) return;
    check(n[0].startTick == 480 && n[0].lengthTicks == 480 && n[0].noteNum == 60, what + ": first note");
    check(n[1].startTick == 960 && n[1].noteNum == 64, what + ": second note");
    check(n[1].lyric == second, what + ": lyric of the second note, got " + n[1].lyric);
    check(n[2].lyric == "-" || n[2].lyric == "+", what + ": held note, got " + n[2].lyric);
    check(n[3].startTick == 2400 && n[3].lengthTicks == 960 && n[3].lyric == "sa", what + ": last note");
    check(std::abs(back.tempo - 150.0) < 0.01, what + ": first tempo");
    check(back.tempoChanges.size() == 1 && back.tempoChanges[0].tick == 1920 && std::abs(back.tempoChanges[0].bpm - 100.0) < 0.01,
          what + ": tempo change");
}

/// The bend of the second note is heard in the project read back.
void keepsBend(const Project& back, const std::string& what) {
    auto notes = back.tracks.front().notes;
    const TempoMap tempo = tempoMapOf(back);
    const double sec = tempo.secondsAt(1200); // middle of the second note
    const double line = pitchLineAtTime(notes, 1, sec, tempo, back.mode2);
    check(std::abs(line - 65.0) < 0.1, what + ": the bend survives (" + std::to_string(line) + ")");
}

void ustx() {
    const auto path = write("ustx");
    UstxImportResult r;
    std::string error;
    check(loadUstxFile(path, r, error), "ustx: read " + error);
    sameNotes(r.project, "ustx", "- ka"); // OpenUtau keeps the alias as UTAU does
}

void svp() {
    const auto path = write("svp");
    ProjectImport r;
    std::string error;
    check(importSvp(path, r, error), "svp: read " + error);
    sameNotes(r.project, "svp");
    keepsBend(r.project, "svp");
}

void ufdata() {
    const auto path = write("ufdata");
    ProjectImport r;
    std::string error;
    check(importProjectFile(path, r, error), "ufdata: read " + error);
    sameNotes(r.project, "ufdata");
    keepsBend(r.project, "ufdata");
}

void tlp() {
    const auto path = write("tlp");
    ProjectImport r;
    std::string error;
    check(importProjectFile(path, r, error), "tlp: read " + error);
    sameNotes(r.project, "tlp");
    keepsBend(r.project, "tlp");
}

void ds() {
    ExportReport report;
    const auto path = write("ds", &report);
    ProjectImport r;
    std::string error;
    check(importProjectFile(path, r, error), "ds: read " + error);
    check(!r.project.tracks.empty(), "ds: a layer");
    const auto& n = r.project.tracks.front().notes;
    check(n.size() == 4, "ds: four sung notes, got " + std::to_string(n.size()));
    // The script is in seconds: the notes come back at the same times, at 120 BPM.
    const TempoMap was = tempoMapOf(sample()), now = tempoMapOf(r.project);
    const double starts[] = {was.secondsAt(480), was.secondsAt(960), was.secondsAt(1440), was.secondsAt(2400)};
    for (size_t i = 0; i < 4 && i < n.size(); ++i) {
        check(std::abs(now.secondsAt(n[i].startTick) - starts[i]) < 0.002, "ds: time of note " + std::to_string(i));
    }
    check(n.size() == 4 && n[0].lyric == "a" && n[1].lyric == "ka" && n[2].lyric == "+" && n[3].lyric == "sa", "ds: lyrics");
    check(n.size() == 4 && n[0].noteNum == 60 && n[1].noteNum == 64 && n[3].noteNum == 62, "ds: keys");
    const double line = pitchLineAtTime(r.project.tracks.front().notes, 1, was.secondsAt(1200), now, r.project.mode2);
    check(std::abs(line - 65.0) < 0.1, "ds: the bend survives (" + std::to_string(line) + ")");
    const std::string text = slurp(path);
    check(text.find("\"note_slur\": \"0 0 1 0") != std::string::npos || text.find("\"note_slur\": \"0 0 0 1") != std::string::npos,
          "ds: the held note is a slur");
}

void dspx() {
    Project p = sample();
    p.tracks.front().volume = 0.5;
    p.tracks.front().pan = -0.25;
    p.tracks.front().solo = true;
    ExportReport report;
    const std::string path = (dir() / "song.dspx").string();
    std::string error;
    check(exportProject(p, "dspx", path, report, error), "dspx: written " + error);
    const std::string text = slurp(path);
    check(text.find("\"version\": \"1.0.0\"") != std::string::npos && text.find("\"gain\": -6.02") != std::string::npos, "dspx: version and gain in dB");
    ProjectImport r;
    check(importProjectFile(path, r, error), "dspx: read " + error);
    sameNotes(r.project, "dspx");
    const Track& t = r.project.tracks.front();
    check(std::abs(t.volume - 0.5) < 0.001 && std::abs(t.pan + 0.25) < 1e-9 && t.solo && !t.muted, "dspx: volume, pan and solo");
}

void midi() {
    const auto path = write("mid");
    ProjectImport r;
    std::string error;
    check(importMidi(path, r, error), "midi: read " + error);
    sameNotes(r.project, "midi");
}

void musicXml() {
    const auto path = write("musicxml");
    ProjectImport r;
    std::string error;
    check(importMusicXml(path, r, error), "musicxml: read " + error);
    // A held note is tied to the note before it, so the score reads them as one.
    const auto& n = r.project.tracks.front().notes;
    check(n.size() == 3, "musicxml: three notes once the held one is tied, got " + std::to_string(n.size()));
    if (n.size() == 3) {
        check(n[1].startTick == 960 && n[1].lengthTicks == 960 && n[1].lyric == "ka", "musicxml: tie joins the held note");
        check(n[2].startTick == 2400 && n[2].lengthTicks == 960, "musicxml: note across a bar line");
    }
}

/// The project a file gives when it is opened, with the notes and the bend of sample().
Project readBack(const std::string& path, const std::string& what) {
    ProjectImport r;
    std::string error;
    check(importProjectFile(path, r, error), what + ": read " + error);
    sameNotes(r.project, what);
    keepsBend(r.project, what);
    check(r.project.tracks.front().name == "Lead", what + ": layer name");
    return r.project;
}

void vsq() {
    const auto path = write("vsq");
    const std::string bytes = slurp(path);
    check(bytes.rfind("MThd", 0) == 0 && bytes.find("DM:0000:[Common]") != std::string::npos, "vsq: a MIDI file with the text of the track");
    readBack(path, "vsq");

    // What Shift-JIS does not have, quotes, notes together, the mixer, and a bend past two semitones.
    Project p = sample();
    p.tracks.push_back(p.tracks.front());
    Track& t = p.tracks.back();
    t.name = "Coração";
    t.muted = true;
    t.pan = -0.5;
    t.notes[0].lyric = "maçã";
    t.notes[1].lyric = "か";
    t.notes[1].pitchBend.assign(200, 700.0);
    t.notes[4].lyric = "x\"y";
    Note chord = t.notes[4];
    chord.noteNum = 69;
    t.notes.push_back(chord);
    ExportReport report;
    std::string error;
    ProjectImport r;
    const std::string two = (dir() / "two.vsq").string();
    check(exportProject(p, "vsq", two, report, error) && importProjectFile(two, r, error), "vsq: two layers " + error);
    check(r.project.tracks.size() == 2 && !r.project.tracks[0].muted, "vsq: both layers");
    const Track& b = r.project.tracks[1];
    check(b.name == "Coracao" && b.muted && b.pan == -0.5, "vsq: name without accents, mute and pan: " + b.name);
    check(b.notes.size() == 5 && b.notes[0].lyric == "maca" && b.notes[1].lyric == "か" && b.notes[3].lyric == "x\"y", "vsq: lyrics");
    check(b.notes[3].startTick == 2400 && b.notes[4].startTick == 2400, "vsq: notes together");
    const TempoMap tempo = tempoMapOf(r.project);
    check(std::abs(pitchLineAtTime(b.notes, 1, tempo.secondsAt(1200), tempo, r.project.mode2) - 71.0) < 0.1, "vsq: a wide bend");
    bool said = false;
    for (const auto& n : report.notes) said = said || n.rfind("VSQ text is Shift-JIS", 0) == 0;
    check(said, "vsq: says the accents went");
}

/// A slow glide keeps its middle in the formats that hold a value until the next.
void slowGlide() {
    Project p = sample();
    auto& bend = p.tracks.front().notes[1].pitchBend;
    for (size_t i = 0; i < bend.size(); ++i) bend[i] = std::min(200.0, 2.5 * static_cast<double>(i));
    for (const char* id : {"vsq", "vsqx", "vpr", "ccs"}) {
        const std::string path = (dir() / (std::string("glide.") + id)).string();
        ExportReport report;
        std::string error;
        ProjectImport r;
        check(exportProject(p, id, path, report, error) && importProjectFile(path, r, error), std::string("glide: ") + id + " " + error);
        const TempoMap tempo = tempoMapOf(r.project);
        for (const int tick : {1000, 1200, 1400}) {
            const double want = 64.0 + (tempo.secondsAt(tick) - tempo.secondsAt(960)) * 5.0;
            const double got = pitchLineAtTime(r.project.tracks.front().notes, 1, tempo.secondsAt(tick), tempo, r.project.mode2);
            check(std::abs(got - want) < 0.06, std::string("glide: ") + id + " at " + std::to_string(tick) + ": " + std::to_string(got));
        }
    }
}

void vsqx() {
    ExportReport report;
    const auto path = write("vsqx", &report);
    std::string error;
    const auto root = xml::parse(slurp(path), error);
    check(root && root->name == "vsq4", "vsqx: a vsq4 document " + error);
    const auto* master = root->child("masterTrack");
    check(master && master->childText("resolution") == "480" && master->childText("preMeasure") == "1", "vsqx: master track");
    const auto tempos = master->childrenNamed("tempo");
    check(tempos.size() == 2 && tempos[0]->childText("v") == "15000" && tempos[1]->childText("t") == "3840", "vsqx: tempos after the pre-measure");
    const auto* part = root->child("vsTrack")->child("vsPart");
    check(part && part->childText("t") == "1920", "vsqx: the part starts after the pre-measure");
    const auto notes = part->childrenNamed("note");
    check(notes.size() == 4 && notes[1]->childText("y") == "ka" && notes[2]->childText("y") == "-", "vsqx: notes and lyrics");
    // The bend of 100 cents fits the default sensitivity of 2 semitones: half of 8191.
    bool half = false;
    for (const auto* cc : part->childrenNamed("cc")) {
        const auto* v = cc->child("v");
        if (v && v->attribute("id") == "P" && std::abs(std::stoi(v->text) - 4096) <= 2) half = true;
    }
    check(half, "vsqx: the bend as PIT");
    check(!report.notes.empty(), "vsqx: says what was adapted");
    readBack(path, "vsqx");
}

void vpr() {
    const auto path = write("vpr");
    const std::string zip = slurp(path);
    check(zip.rfind("PK\x03\x04", 0) == 0, "vpr: a zip");
    const std::string name = "Project\\sequence.json";
    check(zip.find(name) == 30, "vpr: the sequence at its place");
    const uint32_t size = static_cast<unsigned char>(zip[22]) | static_cast<unsigned char>(zip[23]) << 8 |
                          static_cast<unsigned char>(zip[24]) << 16 | static_cast<uint32_t>(static_cast<unsigned char>(zip[25])) << 24;
    json::Value doc;
    std::string error;
    check(json::parse(zip.substr(30 + name.size(), size), doc, error), "vpr: json " + error);
    const auto& notes = doc["tracks"].at(0)["parts"].at(0)["notes"];
    check(notes.array.size() == 4 && notes.at(1)["lyric"].stringOr("") == "ka" && notes.at(3)["pos"].numberOr(0) == 2400, "vpr: notes");
    check(doc["masterTrack"]["tempo"]["events"].array.size() == 2, "vpr: tempos");
    bool bend = false;
    for (const auto& c : doc["tracks"].at(0)["parts"].at(0)["controllers"].array) bend = bend || c["name"].stringOr("") == "pitchBend";
    check(bend, "vpr: the bend as pitchBend");
    readBack(path, "vpr");
}

void ccs() {
    const auto path = write("ccs");
    std::string error;
    const auto root = xml::parse(slurp(path), error);
    check(root && root->name == "Scenario", "ccs: a scenario " + error);
    const auto* score = root->child("Sequence")->child("Scene")->child("Units")->child("Unit")->child("Song")->child("Score");
    const auto notes = score->childrenNamed("Note");
    check(notes.size() == 4, "ccs: four notes");
    check(notes[0]->attribute("Clock") == std::to_string(480 * 2 + 3840) && notes[0]->attribute("PitchStep") == "0" &&
              notes[0]->attribute("PitchOctave") == "4",
          "ccs: 960 per quarter, after one measure");

    // The pitch line as ln(Hz) every 5 ms, from the start of the measure before the song (1.6 s at 150 bpm).
    const auto* logF0 = root->child("Sequence")->child("Scene")->child("Units")->child("Unit")->child("Song")->child("Parameter");
    logF0 = logF0 ? logF0->child("LogF0") : nullptr;
    check(logF0 != nullptr && std::stol(logF0->attribute("Length", "0")) > 0, "ccs: a LogF0 parameter");
    const auto valueAt = [&](long frame) {
        long next = 0;
        for (const auto* d : logF0->childrenNamed("Data")) {
            const long index = d->attribute("Index").empty() ? next : std::stol(d->attribute("Index"));
            const long repeat = d->attribute("Repeat").empty() ? 1 : std::stol(d->attribute("Repeat"));
            if (frame >= index && frame < index + repeat) return std::stod(d->text);
            next = index + repeat;
        }
        return -1.0;
    };
    const auto lnHz = [](double key) { return std::log(440.0 * std::pow(2.0, (key - 69.0) / 12.0)); };
    check(std::abs(valueAt(440) - lnHz(60)) < 0.01, "ccs: middle of the first note (0.6 s) at its key");
    check(std::abs(valueAt(520) - lnHz(65)) < 0.01, "ccs: the +100 cent bend of the second note (1.0 s)");
    check(valueAt(10) < 0.0, "ccs: nothing in the measure before the song");
    const Project back = readBack(path, "ccs");
    // The first note ends as it starts, on its own key.
    const TempoMap tempo = tempoMapOf(back);
    const auto& first = back.tracks.front().notes;
    check(std::abs(pitchLineAtTime(first, 0, tempo.secondsAt(481), tempo, back.mode2) - 60.0) < 0.1 &&
              std::abs(pitchLineAtTime(first, 0, tempo.secondsAt(940), tempo, back.mode2) - 60.0) < 0.1,
          "ccs: the first note stays on its key");
}

void lyrics() {
    const std::string lrc = slurp(write("lrc"));
    check(lrc.find("]a ka") != std::string::npos || lrc.find("]aka") != std::string::npos, "lrc: a line of lyrics");
    const std::string srt = slurp(write("srt"));
    for (const char* id : {"lrc", "srt"}) {
        ProjectImport r;
        std::string error;
        check(importProjectFile((dir() / (std::string("song.") + id)).string(), r, error), std::string(id) + ": read " + error);
        const auto& n = r.project.tracks.front().notes;
        const TempoMap tempo = tempoMapOf(r.project);
        // The first line starts with the first note: 480 ticks at 150 bpm.
        check(n.size() == 3 && n[0].lyric == "a" && n[1].lyric == "ka" && std::abs(tempo.secondsAt(n[0].startTick) - 0.4) < 0.011,
              std::string(id) + ": the words at their time");
    }
    check(srt.rfind("1\n00:00:00,", 0) == 0 && srt.find(" --> ") != std::string::npos, "srt: numbered cues");
}

void formatsByExtension() {
    check(exportFormatForExtension("SVP") && exportFormatForExtension("svp")->id == "svp", "extension: any case");
    check(exportFormatForExtension(".midi") && exportFormatForExtension(".midi")->id == "mid", "extension: .midi");
    check(exportFormatForExtension("doc") == nullptr, "extension: unknown");
}

void reaper() {
    // Tempo: 150 bpm, then 100 from tick 1920 (four beats at 150 = 1.6 s).
    const auto tempos = reaperTempos(sample(), 0.0);
    check(tempos.size() == 2 && tempos[0].bpm == 150.0 && std::abs(tempos[1].seconds - 1.6) < 1e-9 && tempos[1].bpm == 100.0,
          "rpp: tempo points in seconds");
    const auto later = reaperTempos(sample(), 2.0);
    check(later.size() == 1 && later[0].seconds == 0.0 && later[0].bpm == 100.0, "rpp: from a later start, the tempo then");

    check(reaperAtom("Lead") == "Lead" && reaperAtom("Lead 2") == "\"Lead 2\"" && reaperAtom("say \"hi\"") == "'say \"hi\"'" &&
              reaperAtom("it's \"x\"") == "`it's \"x\"`" && reaperAtom("") == "\"\"",
          "rpp: quoting");
    check(reaperSourceType("a.WAV") == "WAVE" && reaperSourceType("b.flac") == "FLAC" && reaperSourceType("c.ogg") == "VORBIS" &&
              reaperSourceType("d.m4a").empty(),
          "rpp: source types");

    ReaperProject project;
    project.sampleRate = 48000;
    project.tempos = tempos;
    ReaperTrack lead;
    lead.name = "Lead vocal";
    lead.color = 0x112233;
    lead.volume = 0.5;
    lead.pan = -0.25;
    lead.solo = true;
    lead.items.push_back({"song - Lead vocal.wav", "Lead vocal", 0.0, 12.5, 0.0, 1.0});
    ReaperTrack inst;
    inst.name = "Instrumental";
    inst.muted = true;
    inst.items.push_back({"../audio/inst.flac", "inst.flac", 0.0, 30.0, 1.25, 0.5});
    project.tracks = {lead, inst};
    const std::string rpp = writeReaperProject(project);
    const auto has = [&rpp](const std::string& line) { return rpp.find(line + "\n") != std::string::npos; };
    check(rpp.rfind("<REAPER_PROJECT 0.1 ", 0) == 0 && rpp.substr(rpp.size() - 2) == ">\n", "rpp: one project block");
    check(has("  SAMPLERATE 48000 0 0") && has("  TEMPO 150 4 4") && has("    PT 0 150 1") && has("    PT 1.6 100 1"), "rpp: rate and tempo");
    check(has("    NAME \"Lead vocal\"") && has("    VOLPAN 0.5 -0.25 -1 -1 1") && has("    MUTESOLO 0 1 0"), "rpp: layer volume, pan, solo");
    check(has("    PEAKCOL " + std::to_string(0x1000000 + 0x332211)), "rpp: color as flag + BGR");
    check(has("    MUTESOLO 1 0 0") && has("      SOFFS 1.25") && has("      VOLPAN 0.5 0 1 -1"), "rpp: muted backing, offset, gain");
    check(has("      <SOURCE FLAC") && has("        FILE \"../audio/inst.flac\"") && has("        FILE \"song - Lead vocal.wav\""),
          "rpp: relative files");
    int open = 0, close = 0;
    std::istringstream lines(rpp);
    for (std::string line; std::getline(lines, line);) {
        const auto first = line.find_first_not_of(' ');
        if (first == std::string::npos) continue;
        open += line[first] == '<';
        close += line[first] == '>';
    }
    check(open == close, "rpp: blocks closed");
}

} // namespace

/// A mono WAVE_FORMAT_EXTENSIBLE file of two samples, +0.5 and -0.5, as DAWs write 24 and 32 bits.
void extensibleWav() {
    for (const int bits : {24, 32}) {
        std::string b;
        const auto u16 = [&](unsigned v) { b += static_cast<char>(v & 0xFF); b += static_cast<char>((v >> 8) & 0xFF); };
        const auto u32 = [&](unsigned v) { u16(v & 0xFFFF); u16(v >> 16); };
        const unsigned bytes = static_cast<unsigned>(bits) / 8;
        b += "RIFF"; u32(4 + 48 + 8 + 2 * bytes); b += "WAVEfmt "; u32(40);
        u16(0xFFFE); u16(1); u32(44100); u32(44100 * bytes); u16(bytes); u16(static_cast<unsigned>(bits));
        u16(22); u16(static_cast<unsigned>(bits)); u32(4);
        u16(1); b += std::string("\x00\x00\x00\x00\x10\x00\x80\x00\x00\xaa\x00\x38\x9b\x71", 14); // PCM subformat
        b += "data"; u32(2 * bytes);
        for (const unsigned top : {0x40u, 0xC0u}) {
            b += std::string(bytes - 1, '\0');
            b += static_cast<char>(top);
        }
        const std::string path = (dir() / ("ext" + std::to_string(bits) + ".wav")).string();
        std::ofstream(path, std::ios::binary) << b;
        WavData wav;
        std::string error;
        check(loadWavFile(path, wav, &error), "extensible wav loads: " + error);
        check(wav.samples.size() == 2 && std::abs(wav.samples[0] - 0.5f) < 1e-6f && std::abs(wav.samples[1] + 0.5f) < 1e-6f,
              "extensible wav samples");
    }
}

void stemNames() {
    using utau::ui::stemFileNames;
    const QStringList names = stemFileNames("{projeto} - {camada}", "song", {"Lead", "lead", "a/b", "../x"}, ".wav");
    check(names == QStringList{"song - Lead.wav", "song - lead (2).wav", "song - a_b.wav", "song - .._x.wav"}, "stem names");
    check(stemFileNames("{camada}", "song", {"..", "../../etc", "CON"}, ".wav") ==
              QStringList{"_.wav", "_.._etc.wav", "_CON.wav"}, "stem names stay inside the folder");
    check(stemFileNames("{projeto}", "song", {"A", "B"}, ".wav") == QStringList{"song.wav", "song (2).wav"},
          "a pattern without the layer");
}

void atomicReplace() {
    const std::string path = (dir() / "kept.wav").string();
    std::ofstream(path) << "old";
    const auto read = [&] { std::ifstream in(path); std::string s; in >> s; return s; };
    check(!replaceFileAtomically(path, [](const std::string& tmp) { std::ofstream(tmp) << "half"; return false; }),
          "a failed write fails");
    check(read() == "old", "a failed write keeps the old file");
    check(replaceFileAtomically(path, [](const std::string& tmp) {
              std::ofstream(tmp) << "new";
              return fs::path(tmp).extension() == ".wav";
          }), "replace");
    check(read() == "new", "the new file took the place");
    check(!saveWavFile16((dir() / "no" / "such.wav").string(), 44100, {0.0f}), "a wav that cannot be written");
}

int main() {
    try {
        formatsByExtension();
        ustx();
        svp();
        ufdata();
        tlp();
        ds();
        dspx();
        midi();
        musicXml();
        vsq();
        vsqx();
        vpr();
        ccs();
        lyrics();
        slowGlide();
        reaper();
        extensibleWav();
        stemNames();
        atomicReplace();
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << "\n";
        fs::remove_all(dir());
        return 1;
    }
    fs::remove_all(dir());
    std::cout << "Export tests passed\n";
    return 0;
}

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
#include "core/system/TempFiles.hpp"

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
}

void lyrics() {
    const std::string lrc = slurp(write("lrc"));
    check(lrc.find("]a ka") != std::string::npos || lrc.find("]aka") != std::string::npos, "lrc: a line of lyrics");
    const std::string srt = slurp(write("srt"));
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

int main() {
    try {
        formatsByExtension();
        ustx();
        svp();
        midi();
        musicXml();
        vsqx();
        vpr();
        ccs();
        lyrics();
        reaper();
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << "\n";
        fs::remove_all(dir());
        return 1;
    }
    fs::remove_all(dir());
    std::cout << "Export tests passed\n";
    return 0;
}

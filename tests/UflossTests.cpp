// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// The program's own project file: everything goes and comes back, and a bad file is only an error.
#include "core/formats/ProjectImport.hpp"
#include "core/formats/UflossFile.hpp"
#include "core/formats/UstParser.hpp"
#include "core/formats/UstWriter.hpp"
#include "core/system/AtomicFile.hpp"
#include "core/system/TempFiles.hpp"

#include <clocale>
#include <filesystem>
#include <iostream>
#include <stdexcept>

namespace {
namespace fs = std::filesystem;
using namespace utau::core;

void check(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}

/// Every field away from its default.
Project fullProject() {
    Project p;
    p.name = "Canção \"nova\" \\ 歌";
    p.tempo = 123.456789;
    p.tempoChanges = {{481, 90.1}, {1920, 200}};
    p.globalFlags = "g3B0";
    p.voiceDir = "/voices/EDDIE";
    p.activeTrackIndex = 1;
    p.mode2 = false;
    p.phonemizer = "Meu método (VCV + CVVC)";
    p.backings = {{"/songs/mix.wav", -12.345, -3.3, true}, {"/other/guide.mp3", 3000000.5, 0, false}};
    p.backings[0].effects = {{"reverb", "Reverb", false, {{"z", 0.3}}, ""}};
    Track t;
    t.id = 2;
    t.name = "Coro";
    t.globalFlags = "P86";
    t.volume = 0.1;
    t.pan = -0.87654;
    t.voiceDir = "/songs/voice";
    t.phonemizer = kAutomaticPhonemizer;
    t.effects = {{"reverb", "Reverb", true, {{"z", 0.3}, {"a", 1.0 / 3.0}}, ""}, {"vst3:/x.vst3#1", "X", false, {}, "QUJD"}};
    t.color = "#123456";
    t.opacity = 0.4;
    t.muted = t.solo = true;
    t.visible = false;
    Note n;
    n.id = 1;
    n.startTick = 7;
    n.lengthTicks = 13;
    n.noteNum = 61;
    n.lyric = "a か";
    n.intensity = 90;
    n.modulation = -20;
    n.velocity = 130;
    n.consonantStretch = 175;
    n.vowelStretch = 60;
    n.partStretch = {{-1, {100, 80}}, {101, {130, 70}}};
    n.flags = "T20";
    n.voiceColor = "Power";
    n.transitionAlias = "a k";
    n.toneNote = 72;
    n.phonemizer = "CVVC";
    n.pbStartMs = -8.4577;
    n.pitchBend = {1.5, 0, -300.123456789};
    n.pbsTimeMs = -61.25;
    n.pbsPitchSemis = 1.1;
    n.pitchPoints = {{26.5, 0.25, PitchCurveType::Linear}, {12, 0, PitchCurveType::S}, {1, -1, PitchCurveType::R}, {2, 0, PitchCurveType::J}};
    n.portamentoMs = 112.5;
    n.vibratoLengthPct = 56.789;
    n.vibratoPeriodMs = 181.818182;
    n.vibratoDepthCents = 0.1;
    n.vbrFadeInPct = 1;
    n.vbrFadeOutPct = 2;
    n.vbrPhasePct = 3;
    n.vbrPitchOffsetPct = 4;
    n.vibratoVolLinkPct = -34.23;
    n.envelope = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    n.stpMs = 23.5678;
    n.preUtteranceOverrideMs = 0;
    n.voiceOverlapOverrideMs = -10.75;
    n.intensityCurve = {{-10.5, 0}, {14.375, 173.44567}};
    n.modulationCurve = {{12.125, 63.456}};
    n.vibratoCurve = {{0, 0}, {20, 47.5}};
    n.tensionCurve = {{0, -100}, {5, 33.3}};
    n.nasalityCurve = {{1, 2}};
    n.growlCurve = {{3, 4}};
    Note plain;
    plain.id = 2;
    plain.startTick = 15; // over the first
    t.notes = {n, plain};
    p.tracks.push_back(t);
    return p;
}

UflossDocument parsed(const std::string& text, const std::string& folder = "/songs") {
    UflossDocument doc;
    std::string error;
    check(parseUfloss(text, folder, doc, error), "reads: " + error + "\n" + text);
    return doc;
}

std::string errorOf(const std::string& text) {
    UflossDocument doc;
    doc.project.name = "Open one";
    const Project before = doc.project;
    std::string error;
    check(!parseUfloss(text, {}, doc, error), "must not open: " + text);
    check(doc.project == before && !error.empty(), "a bad file leaves the open project alone, with a message");
    return error;
}

void roundTrip() {
    UflossDocument doc{.project = fullProject()};
    doc.generator = "UTAU FLOSS 1.2.3";
    doc.singerNames["/voices/EDDIE"] = "EDDIE";
    doc.showcase.kind = json::Value::Kind::Object;
    doc.showcase.object["title"] = json::of("Linha 1\nLinha 2");
    doc.showcase.object["rollSeconds"] = json::of(6.1);
    const std::string text = serializeUfloss(doc, "/songs");
    const UflossDocument back = parsed(text);
    check(back.project == doc.project, "a project with every field comes back the same");
    check(back.showcase == doc.showcase && back.generator == doc.generator && back.singerNames == doc.singerNames,
          "the showcase, the program and the singer's name come back");
    check(serializeUfloss(back, "/songs") == text, "saving again writes the same file");
    check(back.warnings.empty(), "nothing left out");
    check(parsed(serializeUfloss({}, {}), {}).project == Project{}, "an empty project");

    // Same numbers where the decimal separator is a comma.
    const std::string before = std::setlocale(LC_ALL, nullptr);
    if (std::setlocale(LC_ALL, "pt_BR.UTF-8") || std::setlocale(LC_ALL, "de_DE.UTF-8")) {
        check(serializeUfloss(doc, "/songs") == text && parsed(text).project == doc.project, "the same in every language");
        std::setlocale(LC_ALL, before.c_str());
    } else {
        std::cout << "no locale with a decimal comma here: not checked\n";
    }

    // Only what is not the default takes space.
    Project one;
    one.tracks.front().notes.emplace_back();
    check(serializeUfloss({.project = one}, {}).find("{ \"tick\": 0, \"length\": 480, \"key\": 60, \"lyric\": \"a\" }") != std::string::npos,
          "a plain note has only its four fields");
    one.tracks.front().notes.front().lyric = "R";
    check(parsed(serializeUfloss({.project = one}, {})).project.tracks.front().notes.empty(), "a rest is a gap");

    // Text and numbers of any kind.
    for (const double v : {0.1, 1.0 / 3.0, 1e-7, 123456.789, 2.5e-300, 1.7976931348623157e308, 1e15, 9007199254740993.0}) {
        json::Value read;
        std::string error;
        check(json::parse(json::numberText(v), read, error) && read.number == v, "number " + json::numberText(v));
    }
}

void paths() {
    check(pathForFile("/songs/a/mix.wav", "/songs/a") == "mix.wav", "inside the folder");
    check(pathForFile("/songs/ab/mix.wav", "/songs/a") == "/songs/ab/mix.wav", "a folder with a longer name is another one");
    check(pathForFile("/songs/mix.wav", "") == "/songs/mix.wav", "no folder: whole");
    check(pathFromFile("audio/mix.wav", "/new/place") == "/new/place/audio/mix.wav", "moved with the project");
    check(pathFromFile("/x/mix.wav", "/new") == "/x/mix.wav" && pathFromFile("C:/x.wav", "/new") == "C:/x.wav" &&
              pathFromFile("", "/new").empty(), "whole paths and none stay");
    const std::string text = serializeUfloss({.project = fullProject()}, "/songs");
    check(text.find("\"mix.wav\"") != std::string::npos && text.find("\"/other/guide.mp3\"") != std::string::npos, "written so");
    const Project moved = parsed(text, "/new").project;
    check(moved.backings[0].path == "/new/mix.wav" && moved.tracks[1].voiceDir == "/new/voice", "the folder moved");
}

void badFiles() {
    const std::string good = serializeUfloss({.project = fullProject()}, {});
    for (size_t cut = 0; cut + 2 < good.size(); cut += 97) errorOf(good.substr(0, cut));
    errorOf("[]");
    errorOf("{}");
    errorOf(R"({"format":"other","formatVersion":1,"project":{}})");
    errorOf(R"({"format":"ufloss","formatVersion":1})");
    errorOf(R"({"format":"ufloss","project":{}})");
    check(errorOf(R"({"format":"ufloss","formatVersion":2,"project":{}})").find("newer version") != std::string::npos,
          "a newer file says so");
    errorOf(R"({"format":"ufloss","formatVersion":1,"project":{"ticksPerBeat":0}})");
    std::string many = R"({"format":"ufloss","formatVersion":1,"project":{"tracks":[{})";
    for (int i = 0; i < 256; ++i) many += ",{}";
    errorOf(many + "]}}");

    // Absurd values and wrong types: the defaults or the limits, and never a crash.
    const auto doc = parsed(R"({"format":"ufloss","formatVersion":1,"newThing":[1],"project":{"name":7,"tempos":[{"tick":0,"bpm":-1},
        {"tick":1e300,"bpm":100},{"tick":480,"bpm":1e999}],"activeTrack":99,"tracks":[{"volume":1e999,"pan":-9,"notes":[
        {"tick":-5,"length":10},{"tick":0,"length":0},{"tick":1e18,"length":1},{"tick":5,"length":1e300},{"length":4},7,
        {"tick":480,"length":240,"key":999,"lyric":"a\n[#0001]","velocity":"x","vibrato":[],"pitch":{"points":[{"widthMs":-4}]},
         "curves":{"growl":[[5,900],[1,2],"x",[6]]},"unknown":true}]}]}})");
    const Project& p = doc.project;
    check(p.name == "Untitled" && p.tempo == 120 && p.tempoChanges.empty() && p.activeTrackIndex == 0, "bad project values");
    check(p.tracks.size() == 1 && p.tracks[0].volume == 1 && p.tracks[0].pan == -1, "bad track values");
    check(p.tracks[0].notes.size() == 1 && doc.warnings.size() == 1, "notes at impossible times are left out, with a notice");
    const Note& n = p.tracks[0].notes[0];
    check(n.noteNum == 127 && n.velocity == 100 && n.lyric == "a [#0001]" && n.pitchPoints[0].widthMs == 0, "bad note values");
    check(n.growlCurve == std::vector<ValuePoint>{{5, 100}}, "bad curve points");
    check(!serializeUst(p).empty(), "what is read can always be saved as .ust");
}

void otherPrograms() {
    // 960 steps per quarter note, thirds that do not fall on a tick here: notes that touch still do.
    const UflossDocument doc = parsed(R"({"format":"ufloss","formatVersion":1,"project":{"ticksPerBeat":960,"tempos":[{"tick":0,"bpm":100},
        {"tick":1920,"bpm":80}],"tracks":[{"notes":[{"tick":641,"length":320},{"tick":321,"length":320}]},{}]},
        "showcase":{"lyricEdits":[{"tick":321},{"tick":"x"},4]}})");
    const Project& p = doc.project;
    check(doc.showcase["lyricEdits"].at(0)["tick"].number == p.tracks[0].notes[0].startTick, "the edited lyrics follow their notes");
    check(p.tempo == 100 && p.tempoChanges == std::vector<TempoChange>{{960, 80}}, "tempos in this program's ticks");
    const auto& notes = p.tracks[0].notes;
    check(notes[0].startTick + notes[0].lengthTicks == notes[1].startTick && notes[0].id == 1, "notes sorted and still touching");
    check(p.tracks[0].color != p.tracks[1].color, "layers without a color get their own");
}

void files() {
    const fs::path dir = uniqueTempPath("ufloss-tests-", "");
    check(fs::create_directory(dir), "temporary folder");
    struct Cleanup {
        fs::path dir;
        ~Cleanup() { std::error_code ec; fs::remove_all(dir, ec); }
    } cleanup{dir};
    const std::string file = (dir / "song.ufloss").string();
    Project p = fullProject();
    p.backings = {{(dir / "mix.wav").generic_string(), 0, 0, false}}; // read back with "/" on Windows too
    check(saveUflossFile(file, {.project = p}), "saved");
    ProjectImport imported;
    std::string error;
    check(isImportableFile(file) && importProjectFile(file, imported, error) && imported.project == p, "opened from disk");
    fs::create_directory(dir / "moved");
    fs::rename(file, dir / "moved" / "song.ufloss");
    UflossDocument doc;
    check(loadUflossFile((dir / "moved" / "song.ufloss").string(), doc, error) &&
              fs::path(doc.project.backings[0].path) == dir / "moved" / "mix.wav", "relative to where the project is now");
    check(!loadUflossFile((dir / "none.ufloss").string(), doc, error) && !loadUflossFile(dir.string(), doc, error), "no such file");

    // The example of the documentation.
    check(loadUflossFile(std::string(UTAU_SOURCE_DIR) + "/docs/example.ufloss", doc, error), "the documented example: " + error);
    check(doc.warnings.empty() && doc.project.tracks.size() == 2 && doc.project.tracks[0].notes.size() == 3 &&
              doc.project.tracks[0].notes[1].pitchPoints.size() == 1 && doc.project.tracks[1].effects.size() == 1 &&
              doc.project.backings.size() == 1 && doc.showcase["lyricEdits"].array.size() == 1, "the example is read whole");
}

} // namespace

int main(int argc, char** argv) {
    try {
        if (argc > 1) return saveUflossFile(argv[1], {.project = fullProject()}) ? 0 : 1; // a file to look at
        roundTrip();
        paths();
        badFiles();
        otherPrograms();
        files();
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
    std::cout << "ufloss tests passed\n";
    return 0;
}

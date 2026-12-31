// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/formats/JsonLite.hpp"
#include "core/formats/ProjectImport.hpp"
#include "core/formats/UstxParser.hpp"
#include "core/formats/XmlLite.hpp"

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>

using namespace utau::core;

namespace {

int failures = 0;

void check(bool ok, const std::string& what) {
    if (ok) return;
    std::cerr << "ProjectImport test failed: " << what << '\n';
    ++failures;
}

std::filesystem::path scratchDir() {
    auto dir = std::filesystem::temp_directory_path() / "utau-project-import-tests";
    std::filesystem::create_directories(dir);
    return dir;
}

std::string writeFile(const std::string& name, const std::string& bytes) {
    const auto path = scratchDir() / name;
    std::ofstream out(path, std::ios::binary);
    out << bytes;
    return path.string();
}

// ---- MIDI helpers: big-endian integers and variable-length quantities.
std::string be32(uint32_t v) {
    std::string s;
    for (int shift = 24; shift >= 0; shift -= 8) s += static_cast<char>((v >> shift) & 0xFF);
    return s;
}
std::string be16(uint16_t v) {
    return std::string{static_cast<char>(v >> 8), static_cast<char>(v & 0xFF)};
}
std::string vlq(uint32_t v) {
    std::string out;
    out += static_cast<char>(v & 0x7F);
    while ((v >>= 7) != 0) out.insert(out.begin(), static_cast<char>((v & 0x7F) | 0x80));
    return out;
}
std::string midiTrack(const std::string& events) {
    return "MTrk" + be32(static_cast<uint32_t>(events.size())) + events;
}
std::string smf(int division, const std::string& track) {
    return "MThd" + be32(6) + be16(0) + be16(1) + be16(static_cast<uint16_t>(division)) + track;
}

void testMidi() {
    // 120 bpm, C4 on beat 1 for one beat, then D4 on beat 2 with the lyric "la" for one beat.
    std::string events;
    events += vlq(0) + std::string("\xFF\x51\x03\x07\xA1\x20", 6);            // tempo 500000
    events += vlq(0) + std::string("\x90\x3C\x64", 3);                       // note on 60
    events += vlq(480) + std::string("\x80\x3C\x40", 3);                     // note off 60 at 480
    events += vlq(0) + std::string("\xFF\x01\x02" "la", 5);                   // text event at 480
    events += vlq(0) + std::string("\x90\x3E\x64", 3);                       // note on 62 at 480
    events += vlq(480) + std::string("\x80\x3E\x40", 3);                     // note off at 960
    events += vlq(0) + std::string("\xFF\x2F\x00", 3);
    const auto path = writeFile("two-notes.mid", smf(480, midiTrack(events)));
    ProjectImport out;
    std::string error;
    check(importMidi(path, out, error), "midi: reads " + error);
    check(out.project.tracks.size() == 1, "midi: one layer");
    check(std::abs(out.project.tempo - 120.0) < 1e-6, "midi: tempo 120");
    const auto& notes = out.project.tracks.empty() ? std::vector<Note>{} : out.project.tracks[0].notes;
    check(notes.size() == 2, "midi: two notes");
    if (notes.size() == 2) {
        check(notes[0].startTick == 0 && notes[0].lengthTicks == 480 && notes[0].noteNum == 60, "midi: first note");
        check(notes[0].lyric == "a", "midi: default lyric");
        check(notes[1].startTick == 480 && notes[1].lengthTicks == 480 && notes[1].noteNum == 62, "midi: second note");
        check(notes[1].lyric == "la", "midi: lyric from the text event");
    }
}

void testMidiDivision() {
    // Division 96: one quarter is 96 ticks, so a note of 96 ticks is one beat = 480.
    std::string events;
    events += vlq(0) + std::string("\x90\x40\x64", 3);
    events += vlq(96) + std::string("\x80\x40\x40", 3);
    events += vlq(0) + std::string("\xFF\x2F\x00", 3);
    const auto path = writeFile("div96.mid", smf(96, midiTrack(events)));
    ProjectImport out;
    std::string error;
    check(importMidi(path, out, error), "midi division: reads");
    if (!out.project.tracks.empty() && !out.project.tracks[0].notes.empty()) {
        const Note& n = out.project.tracks[0].notes[0];
        check(n.lengthTicks == 480, "midi division: 96 ticks = 480 project ticks");
    } else {
        check(false, "midi division: has a note");
    }
}

void testMidiRefusesSmpte() {
    const auto path = writeFile("smpte.mid", smf(0x8000 | 0xE7, midiTrack(vlq(0) + std::string("\xFF\x2F\x00", 3))));
    ProjectImport out;
    std::string error;
    check(!importMidi(path, out, error), "midi smpte: refused");
    check(error.find("SMPTE") != std::string::npos, "midi smpte: message names SMPTE");
}

std::string metaEvent(int type, const std::string& data) {
    return vlq(0) + std::string(1, '\xFF') + std::string(1, static_cast<char>(type)) + vlq(static_cast<uint32_t>(data.size())) + data;
}

void testVsq() {
    // The notes are text events: the header "DM:0000:" is skipped, a line can continue in the next
    // event, and the lyric "x,y" is quoted, so its comma does not end the phrase.
    std::string events;
    events += metaEvent(0x03, "Voice");
    events += metaEvent(0x01, "DM:0000:[EventList]\n0=ID#0000,ID#0001\n4");
    events += metaEvent(0x01, "DM:0001:80=ID#0002\n[ID#0001]\nType=Anote\nLength=480\nNote#=60\nLyricHandle=h#0000\n"
                              "[ID#0002]\nType=Anote\nLength=240\nNote#=64\n[h#0000]\nL0=\"x,y\",ka\n");
    events += vlq(0) + std::string("\xFF\x2F\x00", 3);
    const auto path = writeFile("two.vsq", smf(480, midiTrack(events)));
    ProjectImport out;
    std::string error;
    check(importVsq(path, out, error), "vsq: reads " + error);
    if (out.project.tracks.empty()) {
        check(false, "vsq: has a layer");
        return;
    }
    const Track& t = out.project.tracks[0];
    check(t.name == "Voice", "vsq: track name");
    check(t.notes.size() == 2, "vsq: two notes");
    if (t.notes.size() == 2) {
        check(t.notes[0].startTick == 0 && t.notes[0].lengthTicks == 480 && t.notes[0].noteNum == 60, "vsq: first note");
        check(t.notes[0].lyric == "x,y", "vsq: quoted lyric keeps its comma");
        check(t.notes[1].startTick == 480 && t.notes[1].lengthTicks == 240 && t.notes[1].noteNum == 64, "vsq: second note");
        check(t.notes[1].lyric == "a", "vsq: note without a lyric is a");
    }
}

void testVsqPreMeasure() {
    // Two measures of 3/4 before the song (2880 ticks); a bend of a semitone over the note.
    std::string master = metaEvent(0x58, std::string("\x03\x02\x18\x08", 4)) + metaEvent(0x51, std::string("\x07\xA1\x20", 3)) +
                         vlq(0) + std::string("\xFF\x2F\x00", 3);
    std::string events = metaEvent(0x03, "Voice") +
                         metaEvent(0x01, "DM:0000:[Master]\nPreMeasure=2\n[Mixer]\nMute0=1\nPanpot0=32\n[EventList]\n2880=ID#0001\n3360=EOS\n"
                                         "[ID#0001]\nType=Anote\nLength=480\nNote#=60\nLyricHandle=h#0001\n") +
                         metaEvent(0x01, "DM:0001:[h#0001]\nL0=\"la\",\"4 a\",0.0,64,0\n[PitchBendBPList]\n2880=2048\n"
                                         "[PitchBendSensBPList]\n0=4") +
                         vlq(0) + std::string("\xFF\x2F\x00", 3);
    std::string file = smf(480, midiTrack(master) + midiTrack(events));
    file[9] = 1;  // format 1
    file[11] = 2; // two tracks
    ProjectImport out;
    std::string error;
    check(importVsq(writeFile("pre.vsq", file), out, error), "vsq pre-measure: reads " + error);
    if (out.project.tracks.empty()) return;
    const Track& t = out.project.tracks[0];
    check(t.notes[0].startTick == 0 && t.notes[0].lyric == "la", "vsq pre-measure: left out");
    check(t.muted && t.pan == 0.5, "vsq: mixer");
    const auto& bend = t.notes[0].pitchBend;
    check(bend.size() > 50 && std::abs(bend[40] - 100.0) < 0.1, "vsq: PIT times PBS as the bend");
    check(out.warnings.size() == 1, "vsq: says 3/4 is not kept");
}

void testVsqx3() {
    const auto path = writeFile("three.vsqx", R"(<?xml version="1.0" encoding="UTF-8"?>
<vsq3 xmlns="http://www.yamaha.co.jp/vocaloid/schema/vsq3/">
  <mixer><vsUnit><vsTrackNo>0</vsTrackNo><mute>0</mute><solo>1</solo><pan>96</pan><vol>-60</vol></vsUnit></mixer>
  <masterTrack><resolution>480</resolution><preMeasure>4</preMeasure>
    <timeSig><posMes>0</posMes><nume>4</nume><denomi>4</denomi></timeSig>
    <tempo><posTick>0</posTick><bpm>9000</bpm></tempo><tempo><posTick>7680</posTick><bpm>14000</bpm></tempo></masterTrack>
  <vsTrack><vsTrackNo>0</vsTrackNo><trackName><![CDATA[Miku]]></trackName>
    <musicalPart><posTick>7680</posTick><playTime>1920</playTime>
      <mCtrl><posTick>0</posTick><attr id="PIT">4096</attr></mCtrl>
      <note><posTick>480</posTick><durTick>240</durTick><noteNum>62</noteNum><velocity>127</velocity><lyric><![CDATA[ら]]></lyric>
        <noteStyle><attr id="vibLen">50</attr></noteStyle></note>
    </musicalPart></vsTrack>
</vsq3>)");
    ProjectImport out;
    std::string error;
    check(importProjectFile(path, out, error), "vsqx 3: reads " + error);
    if (out.project.tracks.empty()) return;
    const Track& t = out.project.tracks[0];
    const Note& n = t.notes[0];
    check(t.name == "Miku" && t.solo && !t.muted && t.pan == 0.5 && std::abs(t.volume - 0.501) < 0.001, "vsqx 3: layer");
    check(n.startTick == 480 && n.lengthTicks == 240 && n.noteNum == 62 && n.lyric == "ら" && n.velocity > 190, "vsqx 3: note");
    check(!n.pitchBend.empty() && std::abs(n.pitchBend[10] - 100.0) < 0.1, "vsqx 3: PIT with the default sensitivity");
    check(out.project.tempo == 140.0 && out.project.tempoChanges.empty(), "vsqx 3: the tempo where the song starts");
    check(out.warnings.size() == 1, "vsqx 3: says the vibrato is not kept");
}

void testLyricFiles() {
    ProjectImport out;
    std::string error;
    const auto lrc = writeFile("a.lrc", "\xEF\xBB\xBF[ar:Someone]\r\n[offset:+500]\r\n[00:01.50]Olá, mundo!\r\n[00:03.50]\r\n[00:10.50][00:20.50]きゃー\r\n"
                                        "[00:10.50]translation\r\n");
    check(importProjectFile(lrc, out, error), "lrc: reads " + error);
    if (!out.project.tracks.empty()) {
        const auto& n = out.project.tracks[0].notes; // 960 ticks a second
        check(n.size() == 6, "lrc: six notes, got " + std::to_string(n.size()));
        if (n.size() == 6) {
            check(n[0].lyric == "Olá" && n[0].startTick == 960 && n[0].lengthTicks == 960 && n[1].lyric == "mundo", "lrc: words, offset");
            check(n[2].lyric == "きゃ" && n[3].lyric == "+" && n[2].startTick == 9600 && n[4].startTick == 19200, "lrc: kana, repeated line");
        }
        check(out.warnings.size() == 2, "lrc: warnings");
    }
    out = {};
    check(importProjectFile(writeFile("b.lrc", "[00:01.00]<00:01.00>one <00:01.50>two <00:02.50>\n"), out, error), "lrc words: reads");
    if (!out.project.tracks.empty()) {
        const auto& n = out.project.tracks[0].notes;
        check(n.size() == 2 && n[0].lengthTicks == 480 && n[1].startTick == 1440 && n[1].lengthTicks == 960, "lrc words: their own times");
    }
    out = {};
    check(importProjectFile(writeFile("a.srt", "1\n00:00:01,000 --> 00:00:02,000 X1:0\n<i>la</i>\n{\\an8}li\n\n2\n01:00:00,000 --> bad\nno\n"), out, error),
          "srt: reads " + error);
    if (!out.project.tracks.empty()) {
        const auto& n = out.project.tracks[0].notes;
        check(n.size() == 2 && n[0].lyric == "la" && n[1].lyric == "li" && n[1].startTick == 1440 && n[1].lengthTicks == 480, "srt: cue");
    }
    check(!importProjectFile(writeFile("c.lrc", "no times here"), out, error) && !error.empty(), "lrc: no times is an error");
}

void testDamagedNewFormats() {
    for (const char* name : {"bad.vsqx", "bad.vpr", "bad.ccs", "bad.vsq", "bad.srt"}) {
        for (const char* text : {"", "PK\x03\x04", "<vsq4><vsTrack/></vsq4>", "<Scenario><Sequence/></Scenario>"}) {
            ProjectImport out;
            std::string error;
            check(!importProjectFile(writeFile(name, text), out, error) && !error.empty(), std::string(name) + ": refused");
        }
    }
}

void testSvp() {
    // 120 bpm; the note starts one quarter in (705600000 blicks) and lasts an eighth.
    const std::string text = R"({"version":197,"time":{"tempo":[{"position":0,"bpm":120.0}]},
      "library":[{"uuid":"g1","notes":[
          {"musicalType":"singing","onset":705600000,"duration":352800000,"lyrics":"caf\u00e9","pitch":60},
          {"musicalType":"speech","onset":0,"duration":705600000,"lyrics":"skip","pitch":60}]}],
      "tracks":[{"name":"Lead","groups":[{"groupID":"g1","blickAbsoluteBegin":0,"blickOffset":0}]}]})";
    const auto path = writeFile("one.svp", text + std::string("\0\0", 2)); // NUL padding at the end
    ProjectImport out;
    std::string error;
    check(importSvp(path, out, error), "svp: reads " + error);
    check(out.project.tracks.size() == 1, "svp: one layer");
    if (!out.project.tracks.empty()) {
        const auto& notes = out.project.tracks[0].notes;
        check(notes.size() == 1, "svp: speech note left out");
        if (notes.size() == 1) {
            check(notes[0].startTick == 480, "svp: a quarter note = 480 ticks");
            check(notes[0].lengthTicks == 240, "svp: an eighth = 240 ticks");
            check(notes[0].noteNum == 60, "svp: pitch");
            check(notes[0].lyric == "caf\xC3\xA9", "svp: unicode lyric decoded");
        }
    }
}

// A group used twice, moved and trimmed by its references, with Synthesizer V's own pitch curve.
void testSvpRepeatedGroups() {
    const std::string text = R"({"time":{"tempo":[{"position":0,"bpm":120}]},
      "library":[{"uuid":"g1","notes":[{"onset":0,"duration":705600000,"lyrics":"la","pitch":60},
                                       {"onset":705600000,"duration":705600000,"lyrics":"lo","pitch":62}]}],
      "tracks":[{"name":"Lead","groups":[
        {"groupID":"g1","blickOffset":1411200000,"blickAbsoluteBegin":1411200000,"blickAbsoluteEnd":-1,
         "systemPitchDelta":{"mode":"cubic","points":[0,50,1411200000,50]}},
        {"groupID":"g1","blickOffset":5644800000,"blickAbsoluteBegin":6350400000,"blickAbsoluteEnd":-1,"pitchOffset":12}]}]})";
    ProjectImport out;
    std::string error;
    check(importSvp(writeFile("repeat.svp", text), out, error), "svp repeat: reads " + error);
    if (out.project.tracks.empty()) return;
    const auto& notes = out.project.tracks[0].notes;
    check(notes.size() == 3, "svp repeat: the trimmed note is left out");
    if (notes.size() != 3) return;
    check(notes[0].startTick == 960 && notes[1].startTick == 1440, "svp repeat: placed at blickOffset");
    check(!notes[0].pitchBend.empty() && std::abs(notes[0].pitchBend.front() - 50.0) < 0.01, "svp repeat: system pitch");
    check(notes[2].startTick == 4320 && notes[2].noteNum == 74, "svp repeat: second reference, transposed");
}

void testSvpOldFormatWithMainGroup() {
    // Older files keep the notes in the track's own main group, with no library.
    const std::string text = R"({"version":113,"time":{"tempo":[{"position":0,"bpm":100.0}]},
      "tracks":[{"name":"Main","mainGroup":{"notes":[{"musicalType":"singing","onset":0,"duration":705600000,"lyrics":"","pitch":50}]}}]})";
    const auto path = writeFile("old.svp", text);
    ProjectImport out;
    std::string error;
    check(importSvp(path, out, error), "svp old: reads " + error);
    if (!out.project.tracks.empty() && !out.project.tracks[0].notes.empty()) {
        const Note& n = out.project.tracks[0].notes[0];
        check(n.lyric == "a", "svp old: empty lyric becomes a");
        check(n.lengthTicks == 480, "svp old: a quarter note at any tempo = 480 ticks");
    } else {
        check(false, "svp old: has a note");
    }
}

void testMusicXml() {
    // divisions 1: each duration unit is a quarter. C4 quarter, a tied pair of D4 (merged into one
    // half), a rest, and a chord E4 with G4 starting on the same beat.
    const std::string text = R"(<?xml version="1.0"?>
<!DOCTYPE score-partwise>
<score-partwise version="3.1">
  <part-list><score-part id="P1"><part-name>Voice &amp; Lead</part-name></score-part></part-list>
  <part id="P1"><measure number="1">
    <attributes><divisions>1</divisions></attributes>
    <direction><sound tempo="96"/></direction>
    <note><pitch><step>C</step><octave>4</octave></pitch><duration>1</duration><lyric><text>Lá</text></lyric></note>
    <note><pitch><step>D</step><octave>4</octave></pitch><duration>2</duration><tie type="start"/></note>
    <note><pitch><step>D</step><octave>4</octave></pitch><duration>2</duration><tie type="stop"/></note>
    <note><rest/><duration>1</duration></note>
    <note><pitch><step>E</step><octave>4</octave></pitch><duration>1</duration></note>
    <note><chord/><pitch><step>G</step><octave>4</octave></pitch><duration>1</duration></note>
  </measure></part>
</score-partwise>)";
    const auto path = writeFile("score.musicxml", text);
    ProjectImport out;
    std::string error;
    check(importMusicXml(path, out, error), "musicxml: reads " + error);
    check(out.project.tracks.size() == 1, "musicxml: one layer");
    if (out.project.tracks.empty()) return;
    const Track& t = out.project.tracks[0];
    check(t.name == "Voice & Lead", "musicxml: part name, entity decoded");
    check(std::abs(out.project.tempo - 96.0) < 1e-6, "musicxml: tempo 96");
    // C4; D4 twice, tied: each has its own duration of 2 beats, so they join into 4 beats; then
    // E4 and G4 (chord) after the rest.
    check(t.notes.size() == 4, "musicxml: four notes, the tie joined");
    if (t.notes.size() == 4) {
        check(t.notes[0].noteNum == 60 && t.notes[0].startTick == 0 && t.notes[0].lengthTicks == 480, "musicxml: C4");
        check(t.notes[0].lyric == "L\xC3\xA1", "musicxml: lyric");
        check(t.notes[1].noteNum == 62 && t.notes[1].startTick == 480 && t.notes[1].lengthTicks == 1920, "musicxml: tied D4 = 4 beats");
        check(t.notes[2].noteNum == 64 && t.notes[2].startTick == 2880 && t.notes[2].lengthTicks == 480, "musicxml: E4 after the rest");
        check(t.notes[3].noteNum == 67 && t.notes[3].startTick == 2880, "musicxml: chord note starts with E4");
    }
}

void testUnknownFormat() {
    const auto path = writeFile("project.s5p", "whatever");
    ProjectImport out;
    std::string error;
    check(!importProjectFile(path, out, error), "unknown: refused");
    check(error.find(".svp") != std::string::npos && error.find("not supported") != std::string::npos,
          "unknown: message lists the supported formats");
    check(isImportableFile("A.SVP"), "importable: extension is case-insensitive");
    check(isImportableFile("a.vpr") && !isImportableFile("a.s5p"), "importable: only what is read");
}

void testJson() {
    json::Value v;
    std::string error;
    check(json::parse(R"({"a":[1,2.5,-3e2],"s":"x\/\u00e9\ud83c\udfb5","t":true,"n":null})", v, error), "json: parses");
    check(v["a"].at(2).numberOr(0) == -300.0, "json: number with exponent");
    check(v["s"].stringOr("") == "x/\xC3\xA9\xF0\x9F\x8E\xB5", "json: escapes and surrogate pair");
    check(v["t"].kind == json::Value::Kind::Bool && v["t"].boolean, "json: bool");
    check(v["missing"]["deeper"].isNull(), "json: missing keys read as null");
    check(!json::parse("{\"a\":1} x", v, error), "json: trailing text refused");
    check(!json::parse("[1,2", v, error), "json: unterminated refused");
}

void testXml() {
    std::string error;
    std::unique_ptr<xml::Element> root = xml::parse("<a x=\"1&amp;2\"><b>t&lt;&#233;</b><![CDATA[raw <]]><c/></a>", error);
    check(root != nullptr, "xml: parses");
    if (!root) return;
    check(root->attribute("x") == "1&2", "xml: attribute entity");
    check(root->childText("b") == "t<\xC3\xA9", "xml: text entities");
    check(root->child("c") != nullptr, "xml: empty element");
    check(root->text == "raw <", "xml: CDATA text");
    check(xml::parse("<a><b></a>", error) == nullptr, "xml: mismatched tags refused");
}

} // namespace

// A damaged .ustx (a note that is a bare text, not a block) gave an exception that took the app down.
void testDamagedUstx() {
    const std::string head = "name: x\nustx_version: \"0.6\"\nresolution: 480\nbpm: 120\ntracks:\n- {}\nvoice_parts:\n";
    const auto path = writeFile("damaged.ustx", head + "- track_no: 0\n  position: 0\n  notes:\n  - just text\n"
                                                       "  - {position: 480, duration: 480, tone: 60, lyric: a}\n- also text\n");
    ProjectImport out;
    std::string error;
    bool ok = false;
    try {
        ok = importProjectFile(path, out, error);
    } catch (...) {
        check(false, "a damaged .ustx must not throw");
        return;
    }
    check(ok && out.project.tracks.size() == 1 && out.project.tracks[0].notes.size() == 1 &&
              out.project.tracks[0].notes[0].startTick == 480,
          "the damaged entries are skipped, the good note is kept");

    // Positions past the int range: kept where lengths can still be added to them.
    const auto far = writeFile("far.ustx", head + "- track_no: 0\n  position: 2147483000\n  notes:\n"
                                                  "  - {position: 2147483000, duration: 2147483647, tone: 60, lyric: a}\n");
    UstxImportResult raw;
    check(loadUstxFile(far, raw, error) && raw.project.tracks[0].notes.size() == 1, "a far note reads");
    const Note& n = raw.project.tracks[0].notes[0];
    check(n.startTick >= 0 && n.lengthTicks > 0 && int64_t(n.startTick) + n.lengthTicks <= int64_t(1) << 31,
          "position and length stay in range");
}

// Absurd numbers in a file (an octave of eleven digits, a NaN bend) are left out or made neutral, never
// an overflow.
void testAbsurdNumbers() {
    const auto path = writeFile("absurd.musicxml", R"(<?xml version="1.0"?>
<score-partwise version="3.1"><part-list><score-part id="P1"/></part-list>
  <part id="P1"><measure number="1"><attributes><divisions>1</divisions></attributes>
    <note><pitch><step>C</step><octave>99999999999</octave></pitch><duration>1</duration></note>
    <note><pitch><step>D</step><alter>-2147483648</alter><octave>4</octave></pitch><duration>1</duration></note>
    <note><pitch><step>E</step><octave>4</octave></pitch><duration>1</duration></note>
  </measure></part></score-partwise>)");
    ProjectImport out;
    std::string error;
    check(importMusicXml(path, out, error) && out.project.tracks.size() == 1, "musicxml with absurd numbers reads");
    const auto& notes = out.project.tracks[0].notes;
    check(notes.size() == 2 && notes[0].noteNum == 50 && notes[1].noteNum == 64,
          "the note past the keyboard is left out, the alteration kept within an octave");

    Project p;
    Note n;
    n.pitchBend = {10.0, std::nan(""), HUGE_VAL};
    n.pbsTimeMs = std::nan("");
    n.pitchPoints.push_back({std::nan(""), HUGE_VAL, PitchCurveType::S});
    p.tracks.front().notes = {n};
    dropUnusableValues(p);
    const Note& m = p.tracks.front().notes.front();
    check(m.pitchBend == std::vector<double>{10.0, 0.0, 0.0} && m.pbsTimeMs == Note{}.pbsTimeMs &&
              m.pitchPoints[0].widthMs == PitchControlPoint{}.widthMs && m.pitchPoints[0].pitchOffsetSemis == 0.0,
          "NaN and infinite pitch values made neutral");
}

// A stray note far out made every render hold the silence before it in memory.
void testNotesPastAnHour() {
    const std::string head = "name: x\nustx_version: \"0.6\"\nresolution: 480\nbpm: 120\ntracks:\n- {}\nvoice_parts:\n";
    // 120 bpm: 960 ticks a second, so an hour is 3456000 ticks.
    const auto path = writeFile("hour.ustx", head + "- track_no: 0\n  position: 0\n  notes:\n"
                                                    "  - {position: 0, duration: 480, tone: 60, lyric: a}\n"
                                                    "  - {position: 3455000, duration: 480, tone: 60, lyric: b}\n"
                                                    "  - {position: 3456000, duration: 480, tone: 60, lyric: c}\n");
    ProjectImport out;
    std::string error;
    check(importProjectFile(path, out, error), "the project reads");
    const auto& notes = out.project.tracks[0].notes;
    check(notes.size() == 2 && notes.back().lyric == "b", "the note past an hour is left out");
    check(out.warnings.size() >= 1 && out.warnings.back() == "Notes more than an hour from the start were left out.",
          "with a warning");
}

int main() {
    testDamagedUstx();
    testNotesPastAnHour();
    testAbsurdNumbers();
    testMidi();
    testMidiDivision();
    testMidiRefusesSmpte();
    testVsq();
    testVsqPreMeasure();
    testVsqx3();
    testLyricFiles();
    testDamagedNewFormats();
    testSvp();
    testSvpRepeatedGroups();
    testSvpOldFormatWithMainGroup();
    testMusicXml();
    testUnknownFormat();
    testJson();
    testXml();
    std::error_code ec;
    std::filesystem::remove_all(scratchDir(), ec);
    if (failures == 0) std::cout << "ProjectImport tests passed\n";
    return failures == 0 ? 0 : 1;
}

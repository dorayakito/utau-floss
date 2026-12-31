// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// A layer's own singer and phonemizer, and a note's own phonemizer: saved in the project, and the
// note's choice winning over the layer's.
#include "core/model/Models.hpp"
#include "core/formats/PortraitMap.hpp"
#include "core/formats/UstParser.hpp"
#include "core/formats/UstWriter.hpp"
#include "audio/engine/VoicebankCache.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>

using namespace utau;

namespace {
void check(bool pass, const char* label) {
    if (pass) return;
    std::cerr << "LayerVoice test failed: " << label << '\n';
    std::exit(1);
}

void portraitMap() {
    core::PortraitMap map;
    check(core::parsePortraitMap("version: 1\n"
                                 "transparent_background: true\n"
                                 "default: {icon: a.bmp, portrait: stand.bmp}\n"
                                 "rules:\n"
                                 "  - {name: Power English, colors: [Power], suffixes: [_EN], portrait: 'art\\pe.png'}\n"
                                 "  - {name: Power, colors: [Power], icon: p.bmp, portrait: ../outside.bmp}\n"
                                 "  - {name: English, suffixes: [_EN], prefixes: [en_], icon: /etc/e.bmp}\n"
                                 "  - {name: Nothing}\n", map), "portraits.yaml is read");
    check(map.transparentBackground && map.rules.size() == 4 && map.fallback.icon == "a.bmp", "its default and rules");
    check(map.rules[0].look.portrait == "art/pe.png", "Windows separators");
    check(map.rules[1].look.portrait.empty() && map.rules[2].look.icon.empty(), "paths outside the voicebank are refused");
    check(map.match("Power", {"a_EN"}) == 0, "color and suffix");
    check(map.match("Power", {"a"}) == 1, "color alone");
    check(map.match("", {"a_EN"}) == 2 && map.match("", {"en_a"}) == 2, "suffix or prefix");
    check(map.match("", {"a_C4", "a_EN"}) == 2, "a form without the pitch suffix counts");
    check(map.match("", {"a"}) == -1, "a rule with no condition matches nothing");
    check(map.lookOf(1).icon == "p.bmp" && map.lookOf(1).portrait == "stand.bmp", "what a rule leaves empty is the default's");
    check(map.lookOf(-1) == map.fallback, "no rule: the default");

    const auto file = std::filesystem::temp_directory_path() / "utau-portraits-test.yaml";
    core::PortraitMap back;
    check(core::savePortraitMapFile(file.string(), map) && core::loadPortraitMapFile(file.string(), back) && back == map,
          "written and read back");
    std::filesystem::remove(file);
    check(!core::parsePortraitMap("[1, 2", back) && back.empty(), "a broken file is ignored");
}

#if !defined(_WIN32)
// A folder the system does not let in (as Windows does with some of its own) must not end the program.
void lockedFolder() {
    namespace fs = std::filesystem;
    const fs::path bank = fs::temp_directory_path() / "utau-locked-bank";
    fs::create_directories(bank / "locked");
    std::ofstream(bank / "oto.ini") << "a.wav=a,0,0,0,0,0\n";
    fs::permissions(bank / "locked", fs::perms::none);
    audio::VoicebankCache cache;
    core::Voicebank vb;
    const bool loaded = cache.loadDirectory(bank.string(), vb);
    fs::permissions(bank / "locked", fs::perms::owner_all);
    fs::remove_all(bank);
    check(loaded && vb.entries.size() == 1, "a bank with a locked folder inside is read");
}
#endif
} // namespace

int main() {
    portraitMap();
#if !defined(_WIN32)
    lockedFolder();
#endif
    core::Project project;
    project.tracks.resize(2);
    project.tracks[0].name = "Lead";
    project.tracks[1].name = "Harmony";
    project.tracks[1].id = 2;
    project.tracks[1].voiceDir = "/singers/Other Singer";
    project.tracks[1].phonemizer = "Japanese CVVC";
    for (auto& track : project.tracks) {
        core::Note n;
        n.id = 1;
        n.lengthTicks = 480;
        n.noteNum = 60;
        n.lyric = "か";
        track.notes.push_back(n);
        n.id = 2;
        n.startTick = 480;
        n.phonemizer = core::kAutomaticPhonemizer;
        n.tensionCurve = {{0.0, -40.0}, {120.5, 60.0}};
        n.growlCurve = {{10.0, 30.0}};
        track.notes.push_back(n);
    }

    const core::Project back = core::parseUst(core::serializeUst(project));
    check(back.tracks.size() == 2, "two layers");
    check(back.tracks[1].voiceDir == "/singers/Other Singer" && back.tracks[1].phonemizer == "Japanese CVVC", "the layer's singer and phonemizer");
    check(back.tracks[0].voiceDir.empty() && back.tracks[0].phonemizer.empty(), "a layer that names none");
    check(back.tracks[1].notes.size() == 2 && back.tracks[1].notes[1].phonemizer == core::kAutomaticPhonemizer &&
              back.tracks[1].notes[0].phonemizer.empty(), "the note's phonemizer");

    check(back.tracks[0].notes[1].tensionCurve == project.tracks[0].notes[1].tensionCurve &&
              back.tracks[0].notes[1].growlCurve == project.tracks[0].notes[1].growlCurve &&
              back.tracks[0].notes[1].nasalityCurve.empty(), "tension and growl curves, negative values included");

    const auto sung = core::withLayerPhonemizer(back.tracks[1].notes, back.tracks[1]);
    check(sung[0].phonemizer == "Japanese CVVC", "a note follows its layer");
    check(sung[1].phonemizer == core::kAutomaticPhonemizer, "a note's own choice wins");
    std::cout << "LayerVoice tests passed\n";
    return 0;
}

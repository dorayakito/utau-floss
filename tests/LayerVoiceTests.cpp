// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// A layer's own singer and phonemizer, and a note's own phonemizer: saved in the project, and the
// note's choice winning over the layer's.
#include "core/model/Models.hpp"
#include "core/formats/UstParser.hpp"
#include "core/formats/UstWriter.hpp"

#include <cstdlib>
#include <iostream>

using namespace utau;

namespace {
void check(bool pass, const char* label) {
    if (pass) return;
    std::cerr << "LayerVoice test failed: " << label << '\n';
    std::exit(1);
}
} // namespace

int main() {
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

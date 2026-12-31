// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/tools/Phrases.hpp"

#include <cstdlib>
#include <iostream>

using namespace utau::core;

namespace {

void check(bool ok, const char* what) {
    if (ok) return;
    std::cerr << what << '\n';
    std::exit(EXIT_FAILURE);
}

Note note(int id, int start, const char* lyric = "a") {
    Note n;
    n.id = id;
    n.startTick = start;
    n.lengthTicks = 480;
    n.lyric = lyric;
    return n;
}

Project twoLayers() {
    Project p;
    p.normalizeTracks();
    p.tracks[0].notes = {note(1, 0), note(2, 480)};
    p.tracks.push_back(p.tracks[0]);
    p.tracks[1].notes = {note(1, 1920), note(3, 0, "R")};
    return p;
}

} // namespace

int main() {
    {
        Project p = twoLayers();
        std::vector<NoteGroup> g{{0, {1, 2}}};
        check(moveNotes(p, g, 480, 0, false), "a block moves over where it was");
        check(p.tracks[0].notes.front().startTick == 480, "moved in time");
        check(!canMoveNotes(p, g, -960, 0, false), "not before the song");
        check(!canMoveNotes(p, g, 1200, 1, false), "not over the notes of another layer");
        check(!canMoveNotes(p, g, 0, 2, false), "not to a layer that is not there");
    }
    {
        Project p = twoLayers();
        std::vector<NoteGroup> g{{0, {1, 2}}};
        check(moveNotes(p, g, 0, 1, false), "to another layer");
        check(p.tracks[0].notes.empty(), "it left the first one");
        check(p.tracks[1].notes.size() == 3, "the rest under it went away");
        check(g.size() == 1 && g[0].layer == 1 && g[0].ids.size() == 2 && g[0].ids[0] != g[0].ids[1], "it says where it is");
        check(g[0].ids[0] != 1, "an id already taken changes");
    }
    {
        Project p = twoLayers();
        std::vector<NoteGroup> g{{0, {1, 2}}};
        check(!moveNotes(p, g, 480, 0, true), "a copy does not fall on the original");
        check(moveNotes(p, g, 960, 0, true), "a copy beside it");
        check(p.tracks[0].notes.size() == 4 && g[0].ids[0] > 2, "with ids of its own");
        const auto clip = takeNotes(p, g);
        removeNotes(p, g);
        check(p.tracks[0].notes.size() == 2, "removed");
        std::vector<NoteGroup> placed;
        check(!pasteNotes(p, clip, 0, 240, placed), "not pasted over notes");
        check(pasteNotes(p, clip, 0, 4800, placed) && p.tracks[0].notes.back().startTick == 5280, "pasted at the tick");
    }
}

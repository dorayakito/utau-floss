// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// Tempo changes: the map's conversions, their normalization, the UST round trip and the vibrato switch.
#include "core/model/TempoMap.hpp"
#include "core/formats/UstParser.hpp"
#include "core/formats/UstWriter.hpp"
#include "core/model/Vibrato.hpp"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace {
namespace fs = std::filesystem;
using namespace utau::core;

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

bool near(double a, double b) { return std::abs(a - b) < 1e-9; }

void constantMap() {
    const TempoMap map(120.0);
    check(map.constant(), "one tempo is a constant map");
    // 480 ticks is a beat: half a second at 120 bpm.
    check(near(map.secondsAt(480), 0.5), "constant map: seconds of a beat");
    check(near(map.ticksAt(1.0), 960.0), "constant map: ticks of a second");
    check(near(map.secondsBetween(0, 960), 1.0), "constant map: a span's duration");
}

void twoTempos() {
    // 120 bpm for the first beat, then 60 bpm: the second beat lasts a full second.
    const TempoMap map(120.0, {{480, 60.0}});
    check(!map.constant(), "a change makes the map non-constant");
    check(near(map.bpmAt(0), 120.0) && near(map.bpmAt(479), 120.0), "tempo before the change");
    check(near(map.bpmAt(480), 60.0), "tempo at the change");
    check(near(map.secondsAt(480), 0.5), "seconds up to the change");
    check(near(map.secondsAt(960), 1.5), "seconds across the change");
    check(near(map.ticksAt(1.5), 960.0), "ticks: inverse across the change");
    check(near(map.ticksAt(0.5), 480.0), "ticks: inverse at the change");
    check(near(map.secondsBetween(480, 480), 1.0), "a span after the change lasts longer");
}

void normalization() {
    // Sorted, a tick of 0 or less is the initial tempo, a later change at the same tick wins,
    // and a change to the tempo already in force disappears.
    const auto changes = normalizedTempoChanges(120.0, {{960, 90.0}, {0, 200.0}, {480, 60.0}, {480, 75.0}, {1440, 90.0}});
    check(changes.size() == 2, "normalized: two changes remain");
    check(changes[0].tick == 480 && near(changes[0].bpm, 75.0), "normalized: the last change at a tick wins");
    check(changes[1].tick == 960 && near(changes[1].bpm, 90.0), "normalized: later changes stay");
}

void ustRoundTrip() {
    Project project;
    project.tempo = 120.0;
    project.tempoChanges = {{480, 60.0}, {1440, 150.0}};
    Track track;
    track.name = "Tempo";
    for (int i = 0; i < 4; ++i) {
        Note n;
        n.id = i + 1;
        n.startTick = i * 480;
        n.lengthTicks = 480;
        n.noteNum = 60 + i;
        n.lyric = "a";
        track.notes.push_back(n);
    }
    project.tracks = {track};

    const fs::path file = fs::temp_directory_path() / "utau_tempo_roundtrip.ust";
    check(saveUstFile(file.string(), project), "the UST is written");
    std::stringstream text;
    {
        // Closed before the remove: Windows cannot delete a file that is still open.
        std::ifstream in(file, std::ios::binary);
        text << in.rdbuf();
    }
    fs::remove(file);

    const Project back = parseUst(text.str());
    check(near(back.tempo, 120.0), "round trip keeps the first tempo");
    check(back.tempoChanges.size() == 2, "round trip keeps the tempo changes");
    check(back.tempoChanges[0].tick == 480 && near(back.tempoChanges[0].bpm, 60.0), "first change survives");
    check(back.tempoChanges[1].tick == 1440 && near(back.tempoChanges[1].bpm, 150.0), "second change survives");
    const auto& notes = back.activeTrack().notes;
    check(notes.size() == 4 && notes[3].startTick == 1440, "notes keep their ticks");
}

void vibratoSwitch() {
    Note n;
    check(n.vibratoLengthPct <= 0.0, "a new note has no vibrato");
    setVibrato(n, true);
    check(near(n.vibratoLengthPct, kVibratoOnLengthPct) && near(n.vibratoDepthCents, 35.0), "vibrato on");
    n.vibratoDepthCents = 50.0;
    setVibrato(n, false);
    check(n.vibratoLengthPct == 0.0 && near(n.vibratoDepthCents, 50.0), "vibrato off keeps the depth");
    setVibrato(n, true);
    check(near(n.vibratoDepthCents, 50.0), "vibrato on keeps the depth it had");
}

// A tempo from a damaged file: kept between 20 and 1000 bpm, NaN as 20.
void tempoLimits() {
    check(TempoMap::clampBpm(1e308) == 1000.0 && TempoMap::clampBpm(5.0) == 20.0 &&
              TempoMap::clampBpm(std::nan("")) == 20.0 && TempoMap::clampBpm(140.0) == 140.0,
          "tempo limits");
    const TempoMap absurd(1e308);
    check(near(absurd.secondsAt(1000 * 480), 60.0), "1000 beats at the top tempo take a minute");
}

} // namespace

int main() {
    try {
        tempoLimits();
        constantMap();
        twoTempos();
        normalization();
        ustRoundTrip();
        vibratoSwitch();
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
    std::cout << "Tempo tests passed\n";
    return 0;
}

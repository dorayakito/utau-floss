// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/lyrics/ReferenceNotes.hpp"

#include <cmath>
#include <iostream>

using namespace utau::core;

namespace {

int failures = 0;

void check(bool ok, const std::string& what) {
    if (ok) return;
    std::cerr << "Reference test failed: " << what << '\n';
    ++failures;
}

// A track of `frames` frames of `frameMs` each: `f0` Hz at the given amplitude, 0 = silence.
FrqData track(const std::vector<std::pair<int, double>>& runs, double amp = 0.5) {
    FrqData frq;
    frq.samplesPerFrq = 441; // 10 ms at 44.1 kHz
    for (const auto& [frames, f0] : runs) {
        for (int i = 0; i < frames; ++i) {
            frq.f0.push_back(f0);
            frq.amp.push_back(f0 > 0.0 ? amp : 0.0);
        }
    }
    return frq;
}

const double kA4 = 440.0;

} // namespace

int main() {
    const int rate = 44100;
    const double bpm = 120.0; // one beat = 500 ms = 480 ticks; 10 ms = 9.6 ticks
    ReferenceOptions opts;
    opts.smoothMs = 0.0;

    // Two notes of 40 frames (400 ms) on A4 and C5, a gap of 20 frames (200 ms), then A4 again.
    {
        const double c5 = kA4 * std::pow(2.0, 3.0 / 12.0);
        FrqData frq = track({{40, kA4}, {20, 0.0}, {40, c5}});
        const auto r = extractReferenceNotes(frq, rate, bpm, opts);
        check(r.notes.size() == 2, "two notes from two pitches");
        if (r.notes.size() == 2) {
            check(r.notes[0].noteNum == 69, "A4 is note 69");
            check(r.notes[1].noteNum == 72, "C5 is note 72");
            check(r.notes[0].startTick == 0, "first note starts at zero");
            check(r.notes[1].startTick > r.notes[0].startTick + r.notes[0].lengthTicks, "the gap is kept");
        }
        check(r.silentGaps == 1, "one silent gap of 200 ms");
        check(r.pitchPoints == 80, "voiced frames counted");
    }

    // A slight drift without a gap is still one note; a short blip between two notes is discarded.
    {
        FrqData drift = track({{30, kA4}, {30, kA4 * 1.02}});
        check(extractReferenceNotes(drift, rate, bpm, opts).notes.size() == 1, "a slight drift stays one note");

        const double c5 = kA4 * std::pow(2.0, 3.0 / 12.0);
        FrqData blip = track({{30, kA4}, {2, 0.0}, {3, c5}, {2, 0.0}, {30, kA4}});
        const auto r = extractReferenceNotes(blip, rate, bpm, opts);
        check(r.notes.size() == 2, "the blip is not a note");
        check(r.discarded == 1, "the 30 ms blip is discarded");
    }

    // Octave shift moves every note; the result is clamped to the MIDI range.
    {
        FrqData frq = track({{40, kA4}});
        ReferenceOptions up = opts;
        up.octaveShift = 1;
        const auto r = extractReferenceNotes(frq, rate, bpm, up);
        check(r.notes.size() == 1 && r.notes[0].noteNum == 81, "octave up adds 12");
    }

    // Quantizing: starts and lengths snap to the grid.
    {
        FrqData frq = track({{7, 0.0}, {37, kA4}});
        ReferenceOptions q = opts;
        q.quantizeTicks = kTicksPerBeat / 4;
        const auto r = extractReferenceNotes(frq, rate, bpm, q);
        check(r.notes.size() == 1, "one note after the lead-in");
        if (r.notes.size() == 1) {
            check(r.notes[0].startTick % q.quantizeTicks == 0, "start on the grid");
            check(r.notes[0].lengthTicks % q.quantizeTicks == 0, "length on the grid");
        }
    }

    // Sensitivity: a quiet voiced frame counts only when sensitivity is high.
    {
        FrqData frq = track({{40, kA4}});
        for (size_t i = 0; i < frq.amp.size(); ++i) frq.amp[i] = i < 20 ? 0.5 : 0.01;
        ReferenceOptions low = opts, high = opts;
        low.sensitivityPct = 0;
        high.sensitivityPct = 100;
        const auto rl = extractReferenceNotes(frq, rate, bpm, low);
        const auto rh = extractReferenceNotes(frq, rate, bpm, high);
        check(rh.pitchPoints > rl.pitchPoints, "higher sensitivity keeps quieter frames");
    }

    // Empty input and bad rates give nothing.
    check(extractReferenceNotes(FrqData{}, rate, bpm, opts).notes.empty(), "empty track has no notes");
    check(extractReferenceNotes(track({{40, kA4}}), 0, bpm, opts).notes.empty(), "no sample rate, no notes");

    // Lyrics: spaces split words; without spaces each character is a syllable.
    {
        const auto kana = splitLyricSyllables("さくらさくらやよいの");
        check(kana.size() == 10, "ten kana are ten syllables");
        check(kana.size() > 0 && kana[0] == "さ" && kana[9] == "の", "kana split by character");
        const auto words = splitLyricSyllables("sa ku  ra");
        check(words.size() == 3 && words[1] == "ku", "romaji split by spaces");
        check(splitLyricSyllables("   ").empty(), "blank lyric has no syllables");
    }

    if (failures == 0) std::cout << "Reference tests passed\n";
    return failures == 0 ? 0 : 1;
}

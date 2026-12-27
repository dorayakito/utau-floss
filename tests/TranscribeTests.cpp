// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// The parts of "Convert to vocal arrangement" that need no model: cutting the recording into phrases,
// and turning what the models heard into notes and a pitch curve.
#include "audio/analysis/VocalTranscriber.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <numbers>

using namespace utau;
using namespace utau::audio::transcribe;

namespace {

void check(bool pass, const char* label) {
    if (pass) return;
    std::cerr << "Transcribe test failed: " << label << '\n';
    std::exit(1);
}

void phrases() {
    constexpr int rate = 44100;
    // 1 s of silence, 2 s of tone, 1 s of silence.
    std::vector<float> wav(4 * rate, 0.0f);
    for (int i = rate; i < 3 * rate; ++i) wav[static_cast<size_t>(i)] = 0.3f * static_cast<float>(std::sin(i * 0.05));
    auto pieces = splitPhrases(wav, rate, 30.0);
    check(pieces.size() == 1 && pieces[0].first == 0 && pieces[0].second == wav.size(), "a short recording is one piece");
    check(splitPhrases(std::vector<float>(rate, 0.0f), rate).empty(), "silence gives no piece");

    // 70 s of tone with a quiet moment every 10 s: no piece is longer than the limit.
    std::vector<float> longWav(70 * rate);
    for (size_t i = 0; i < longWav.size(); ++i) {
        const bool gap = (i / rate) % 10 == 9 && i % rate < rate / 5;
        longWav[i] = gap ? 0.0f : 0.3f * static_cast<float>(std::sin(static_cast<double>(i) * 0.05));
    }
    pieces = splitPhrases(longWav, rate, 30.0);
    check(pieces.size() >= 3, "a long recording is cut");
    size_t covered = 0;
    for (size_t i = 0; i < pieces.size(); ++i) {
        check(pieces[i].second - pieces[i].first <= static_cast<size_t>(30.0 * rate) + rate / 100, "no piece is longer than the limit");
        if (i > 0) check(pieces[i].first == pieces[i - 1].second, "the pieces follow each other");
        covered += pieces[i].second - pieces[i].first;
    }
    check(covered == longWav.size(), "nothing sung is left out");
    // The cuts fall in the quiet moments.
    for (size_t i = 1; i < pieces.size(); ++i) check(longWav[pieces[i].first] == 0.0f, "cut where it is quiet");
}

void notes() {
    const core::TempoMap tempo(120.0); // 1 s = 960 ticks
    Result r;
    r.notes = {{0.5, 0.5, 60.2}, {0.9, 0.5, 62.6}, {2.0, 0.001, 64.0}, {3.0, 1.0, 64.0}};
    auto out = toNotes(r, tempo, 0.0, 0, false);
    check(out.size() == 3, "the very short note is left out");
    check(out[0].startTick == 480 && out[0].lengthTicks == 384 && out[0].noteNum == 60, "a note that overlaps the next is shortened");
    check(out[1].startTick == 864 && out[1].noteNum == 63, "the pitch is rounded to the nearest note");
    check(out[0].portamentoMs == 80.0, "without a curve the portamento stays");
    check(out[0].id == 1 && out[2].id == 3, "ids follow the order");

    out = toNotes(r, tempo, 1.0, 0, true);
    check(out[0].startTick == 1440, "the instrumental's offset moves the notes");
    check(out[0].portamentoMs == 0.0, "with a curve the automatic portamento is off");
    out = toNotes(r, tempo, 0.0, 120, false);
    check(out[1].startTick % 120 == 0 && out[1].lengthTicks % 120 == 0, "snapped to the grid");
    check(toNotes(r, tempo, -10.0, 0, false).empty(), "notes before the project's start are left out");
}

void curve() {
    const core::TempoMap tempo(120.0);
    Result r;
    r.notes = {{0.0, 1.0, 60.0}, {1.0, 1.0, 62.0}};
    r.pitchStepSec = 0.01;
    r.pitchMidi.assign(250, std::numeric_limits<float>::quiet_NaN());
    for (int i = 0; i < 100; ++i) r.pitchMidi[static_cast<size_t>(i)] = 60.3f;        // 30 cents sharp
    for (int i = 100; i < 200; ++i) r.pitchMidi[static_cast<size_t>(i)] = 61.8f;      // 20 cents flat of 62
    r.pitchMidi[150] = 70.0f;                                                         // one wild frame
    const auto ns = toNotes(r, tempo, 0.0, 0, true);
    const auto c = pitchCurve(r, ns, tempo, 0.0);
    check(!c.ticks.empty() && c.ticks.size() == c.cents.size(), "a curve is made");
    for (size_t i = 1; i < c.ticks.size(); ++i) check(c.ticks[i] > c.ticks[i - 1], "the curve goes forward");
    for (size_t i = 0; i < c.ticks.size(); ++i) {
        const int want = c.ticks[i] < 960 ? 30 : -20;
        check(std::abs(c.cents[i] - want) <= 1, "cents are measured from the note each value falls in, without the wild frame");
    }
    check(c.ticks.front() == 0 && c.ticks.back() == 1919, "the curve holds to the edges of the notes");
    check(pitchCurve(Result{}, ns, tempo, 0.0).ticks.empty(), "no pitch, no curve");
}

} // namespace

int main() {
    phrases();
    notes();
    curve();
    std::cout << "Transcribe tests passed\n";
    return 0;
}

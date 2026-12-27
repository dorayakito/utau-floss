// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// Junction analysis on synthetic vowels whose spectrum, level and pitch are known.
#include "audio/analysis/JunctionAnalysis.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <numbers>

using namespace utau::audio;

namespace {

void check(bool pass, const char* label) {
    if (pass) return;
    std::cerr << "Junction test failed: " << label << '\n';
    std::exit(1);
}

constexpr int kRate = 44100;

struct Sound { double f0, formant, gain; };

/// One second of `a`, then one of `b`, with a 40 ms crossfade centered at 1 s.
std::vector<float> join(const Sound& a, const Sound& b) {
    const auto voice = [](const Sound& s, double t) {
        double v = 0.0;
        for (int h = 1; h * s.f0 < 6000.0; ++h) {
            const double hz = h * s.f0;
            const double d = (hz - s.formant) / 350.0;
            v += (std::exp(-0.5 * d * d) + 0.03) * std::sin(2.0 * std::numbers::pi * hz * t);
        }
        return v * s.gain;
    };
    std::vector<float> out(2 * kRate);
    for (size_t i = 0; i < out.size(); ++i) {
        const double t = static_cast<double>(i) / kRate;
        const double w = std::clamp((t - 0.98) / 0.04, 0.0, 1.0);
        out[i] = static_cast<float>(voice(a, t) * (1.0 - w) + voice(b, t) * w);
    }
    return out;
}

JunctionInput input() {
    JunctionInput in;
    in.noteId = 2;
    in.prevNoteId = 1;
    in.noteSec = 1.05;
    in.startSec = 0.98;
    in.crossfadeSec = 0.04;
    in.leadEndSec = 1.10;
    in.prevVowelStartSec = 0.1;
    in.prevVowelEndSec = 1.02;
    in.vowelStartSec = 1.2;
    in.vowelEndSec = 1.9;
    return in;
}

JunctionReport report(const Sound& a, const Sound& b, double origin = 0.0) {
    auto in = input();
    for (double* t : {&in.noteSec, &in.startSec, &in.leadEndSec, &in.prevVowelStartSec, &in.prevVowelEndSec,
                      &in.vowelStartSec, &in.vowelEndSec}) *t += origin;
    return analyzeJunctions(join(a, b), kRate, origin, {in}).front();
}

} // namespace

int main() {
    const Sound vowel{220.0, 800.0, 0.1};
    const auto same = report(vowel, vowel);
    check(same.kind == JunctionKind::Good, "the same sound on both sides is a good junction");
    check(same.timbre.measured && same.volume.measured && same.pitch.measured, "everything is measured");
    check(same.timbre.value < 1.0 && same.volume.value < 0.5, "the same sound measures no change");

    const auto other = report(vowel, {220.0, 2600.0, 0.1});
    check(other.kind == JunctionKind::Timbre, "another vowel is a timbre jump");

    const auto quiet = report(vowel, {220.0, 800.0, 0.025});
    check(quiet.kind == JunctionKind::Volume && std::abs(quiet.volumeDb + 12.0) < 1.0, "a quarter of the level is -12 dB");

    const auto sharp = report(vowel, {220.0 * std::exp2(2.0 / 12.0), 800.0, 0.1});
    check(sharp.pitch.value > 170.0 && sharp.pitch.value < 230.0, "two semitones off measure about 200 cents");

    const auto shifted = report(vowel, {220.0, 800.0, 0.025}, 30.0);
    check(std::abs(shifted.volumeDb - quiet.volumeDb) < 0.1, "times are read from the origin of the render");

    auto missing = input();
    missing.sampled = false;
    check(analyzeJunctions({}, kRate, 0.0, {missing}).front().kind == JunctionKind::Missing, "a note without sample is missing");

    auto consonant = input();
    consonant.leadEndSec = 0.0;
    check(!analyzeJunctions(join(vowel, {220.0, 2600.0, 0.1}), kRate, 0.0, {consonant}).front().timbre.measured,
          "without a shared vowel the timbre is not compared");
    std::cout << "Junction tests passed\n";
    return 0;
}

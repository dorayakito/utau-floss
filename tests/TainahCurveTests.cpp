// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// Tainah's tension, nasality and growl drawn as curves: the render takes them, a curve held at a
// value sounds like the flag at that value, and a curve that moves changes the sound only where it moves.
#include "audio/resamplers/Resampler.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <numbers>

using namespace utau;
using namespace utau::audio;

namespace {

void check(bool pass, const char* label) {
    if (pass) return;
    std::cerr << "TainahCurve test failed: " << label << '\n';
    std::exit(1);
}

/// A vowel-like sound: a 220 Hz buzz with a few formant-ish harmonics, 1 s.
core::WavData vowel() {
    core::WavData w;
    w.sampleRate = 44100;
    w.samples.resize(44100);
    for (size_t i = 0; i < w.samples.size(); ++i) {
        const double t = static_cast<double>(i) / w.sampleRate;
        double v = 0.0;
        for (int h = 1; h <= 20; ++h) {
            const double hz = 220.0 * h;
            const double formant = std::exp(-std::pow((hz - 700.0) / 300.0, 2)) + 0.6 * std::exp(-std::pow((hz - 1200.0) / 400.0, 2)) + 0.05;
            v += formant / h * std::sin(2.0 * std::numbers::pi * hz * t);
        }
        w.samples[i] = static_cast<float>(0.3 * v);
    }
    return w;
}

double rms(const std::vector<float>& x, size_t from, size_t to) {
    double s = 0.0;
    to = std::min(to, x.size());
    for (size_t i = from; i < to; ++i) s += double(x[i]) * x[i];
    return to > from ? std::sqrt(s / double(to - from)) : 0.0;
}

double difference(const std::vector<float>& a, const std::vector<float>& b, size_t from, size_t to) {
    double s = 0.0;
    to = std::min({to, a.size(), b.size()});
    for (size_t i = from; i < to; ++i) s += std::pow(double(a[i]) - b[i], 2);
    return to > from ? std::sqrt(s / double(to - from)) : 0.0;
}

} // namespace

int main() {
    ResampleRequest req;
    req.wav = std::make_shared<core::WavData>(vowel());
    req.oto.wavFile = "a.wav";
    req.oto.offsetMs = 50;
    req.oto.consonantMs = 100;
    req.oto.cutoffMs = -800;
    req.oto.preutteranceMs = 60;
    req.targetNoteNum = 57;
    req.durationMs = 600;
    req.levelVoice = false;
    const TainahResampler tainah;

    const auto plain = tainah.resample(req);
    check(!plain.empty() && rms(plain, 0, plain.size()) > 1e-3, "plain render");

    // A tension curve held at +80 sounds like the T80 flag.
    ResampleRequest flag = req;
    flag.flags = "T80";
    const auto withFlag = tainah.resample(flag);
    ResampleRequest held = req;
    held.tensionCurve = {{0.0, 80.0}, {600.0, 80.0}};
    const auto withCurve = tainah.resample(held);
    check(withCurve.size() == withFlag.size(), "same length");
    check(difference(withCurve, withFlag, 4410, 22050) < 0.05 * rms(withFlag, 4410, 22050) + 1e-4, "curve held = flag");
    check(difference(withCurve, plain, 4410, 22050) > 0.02 * rms(plain, 4410, 22050), "tension changes the sound");

    // A curve that starts at 0 and rises late leaves the start as it was.
    for (auto member : {&ResampleRequest::tensionCurve, &ResampleRequest::nasalityCurve, &ResampleRequest::growlCurve}) {
        ResampleRequest late = req;
        late.*member = {{0.0, 0.0}, {350.0, 0.0}, {450.0, 90.0}, {600.0, 90.0}};
        const auto out = tainah.resample(late);
        check(!out.empty(), "renders with the curve");
        const size_t early = static_cast<size_t>(0.30 * 44100), lateStart = static_cast<size_t>(0.47 * 44100);
        check(difference(out, plain, 2205, early) < 0.05 * rms(plain, 2205, early) + 1e-4, "unchanged before the curve rises");
        check(difference(out, plain, lateStart, lateStart + 4000) > 0.01 * rms(plain, lateStart, lateStart + 4000), "changed after it rises");
    }

    // A curve outside the range is clamped by the host, not refused.
    ResampleRequest wild = req;
    wild.growlCurve = {{0.0, -50.0}, {600.0, 500.0}};
    check(!tainah.resample(wild).empty(), "out-of-range curve still renders");
    std::cout << "TainahCurve tests passed\n";
    return 0;
}

// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Times the built-in resamplers on a synthetic sung vowel, so changes to the engines can be
// measured. It needs no voicebank. Build with -DUTAU_BUILD_BENCH=ON and run utau_engine_bench.
//
//   cold      first note: includes the analysis of the recording
//   warm      later notes, one after another, with the analysis cached
//   parallel  the same notes spread over every core (wall time)
//   x RT      seconds of audio rendered per second of work (higher is faster)
//
// Options: <engine> runs one engine; --notes N; --noise DB adds a noise floor to the sample;
// --dump PREFIX writes each engine's output to PREFIX.<engine>.f32 instead of timing it.
#include "audio/resamplers/Resampler.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <future>
#include <memory>
#include <numbers>
#include <random>
#include <string>
#include <thread>
#include <vector>

using namespace utau;
using Clock = std::chrono::steady_clock;

namespace {

constexpr int kRate = 44100;
constexpr double kF0 = 220.0;

double ms(Clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); }

/// 1.5 s of a sung "a": harmonics shaped by three formants, light vibrato, and a short noisy onset.
std::shared_ptr<core::WavData> makeVowel(double noiseFloor) {
    auto wav = std::make_shared<core::WavData>();
    wav->sampleRate = kRate;
    const size_t n = static_cast<size_t>(kRate * 1.5);
    wav->samples.resize(n);
    std::mt19937 rng(7);
    std::normal_distribution<float> noise(0.0f, 1.0f);
    const double formants[3][3] = {{800, 80, 1.0}, {1200, 90, 0.5}, {2500, 120, 0.25}}; // Hz, width, gain
    double phase = 0.0;
    for (size_t i = 0; i < n; ++i) {
        const double t = static_cast<double>(i) / kRate;
        const double f0 = kF0 * std::pow(2.0, 0.2 / 12.0 * std::sin(2 * std::numbers::pi * 5.5 * t));
        phase += 2 * std::numbers::pi * f0 / kRate;
        double s = 0.0;
        for (int h = 1; h * f0 < 8000.0; ++h) {
            double gain = 0.0;
            for (const auto& f : formants) {
                const double d = (h * f0 - f[0]) / f[1];
                gain += f[2] / (1.0 + d * d);
            }
            s += gain / h * std::sin(h * phase);
        }
        const double onset = t < 0.08 ? 0.6 * noise(rng) * (1.0 - t / 0.08) : 0.0;
        const double env = std::min(1.0, t / 0.02) * std::min(1.0, (1.5 - t) / 0.05);
        wav->samples[i] = static_cast<float>(0.25 * env * (s + onset) + noiseFloor * noise(rng));
    }
    return wav;
}

/// A .frq table for the vowel above (the TD-PSOLA engine reads its pitch marks from it).
std::shared_ptr<core::FrqData> makeFrq(const core::WavData& wav) {
    auto frq = std::make_shared<core::FrqData>();
    frq->samplesPerFrq = 256;
    frq->averageF0 = kF0;
    const size_t frames = wav.samples.size() / 256;
    for (size_t i = 0; i < frames; ++i) {
        const double t = (i * 256.0) / kRate;
        frq->f0.push_back(t < 0.06 ? 0.0 : kF0);
        frq->amp.push_back(0.1);
    }
    return frq;
}

std::vector<audio::ResampleRequest> makeRequests(const std::shared_ptr<core::WavData>& wav,
                                                 const std::shared_ptr<core::FrqData>& frq, int count) {
    std::vector<audio::ResampleRequest> out;
    for (int i = 0; i < count; ++i) {
        audio::ResampleRequest r;
        r.wavPath = "bench_a.wav";
        r.wav = wav;
        r.frq = frq;
        r.oto.wavFile = "bench_a.wav";
        r.oto.alias = "a";
        r.oto.offsetMs = 40;
        r.oto.consonantMs = 110;
        r.oto.cutoffMs = -1300;
        r.oto.preutteranceMs = 70;
        r.oto.overlapMs = 25;
        r.targetNoteNum = 55 + (i * 5) % 18;     // G3 .. C5
        r.durationMs = 400.0 + (i * 137) % 800;  // 400 .. 1200 ms
        r.pitchCurveCents.resize(static_cast<size_t>(r.durationMs / 5.0) + 1);
        for (size_t k = 0; k < r.pitchCurveCents.size(); ++k) {
            r.pitchCurveCents[k] = static_cast<int>(30.0 * std::sin(k * 0.05)); // gentle bend
        }
        out.push_back(std::move(r));
    }
    return out;
}

struct Result {
    double coldMs = 0, warmMs = 0, parallelMs = 0, audioSeconds = 0;
    bool ok = true;
};

Result run(const audio::IResampler& engine, const std::vector<audio::ResampleRequest>& reqs) {
    Result r;
    for (const auto& q : reqs) r.audioSeconds += q.durationMs / 1000.0;

    auto t0 = Clock::now();
    r.ok = !engine.resample(reqs[0]).empty();
    r.coldMs = ms(Clock::now() - t0);

    t0 = Clock::now();
    for (size_t i = 1; i < reqs.size(); ++i) r.ok &= !engine.resample(reqs[i]).empty();
    r.warmMs = ms(Clock::now() - t0) / static_cast<double>(reqs.size() - 1);

    if (engine.supportsParallel()) {
        const unsigned threads = std::max(1u, std::thread::hardware_concurrency());
        t0 = Clock::now();
        std::vector<std::future<bool>> jobs;
        for (unsigned w = 0; w < threads; ++w) {
            jobs.push_back(std::async(std::launch::async, [&, w] {
                bool ok = true;
                for (size_t i = w; i < reqs.size(); i += threads) ok &= !engine.resample(reqs[i]).empty();
                return ok;
            }));
        }
        for (auto& j : jobs) r.ok &= j.get();
        r.parallelMs = ms(Clock::now() - t0);
    }
    return r;
}

} // namespace

int main(int argc, char** argv) {
    int notes = 48;
    double noiseFloor = 0.0;
    const char* dumpPath = nullptr;
    const char* only = nullptr;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--notes") && i + 1 < argc) notes = std::max(2, std::atoi(argv[++i]));
        else if (!std::strcmp(argv[i], "--dump") && i + 1 < argc) dumpPath = argv[++i];
        else if (!std::strcmp(argv[i], "--noise") && i + 1 < argc) noiseFloor = std::pow(10.0, std::atof(argv[++i]) / 20.0);
        else only = argv[i];
    }

    const auto wav = makeVowel(noiseFloor);
    const auto frq = makeFrq(*wav);
    const auto reqs = makeRequests(wav, frq, notes);

    struct Entry { const char* key; std::unique_ptr<audio::IResampler> engine; };
    std::vector<Entry> engines;
    engines.push_back({"tainah", std::make_unique<audio::TainahResampler>()});
    engines.push_back({"w4u", std::make_unique<audio::W4uResampler>()});
    engines.push_back({"macres", std::make_unique<audio::MacresResampler>()});
    engines.push_back({"psola", std::make_unique<audio::BuiltinResampler>()});

    std::printf("%d notes, %u threads\n", notes, std::max(1u, std::thread::hardware_concurrency()));
    std::printf("%-8s %10s %10s %12s %8s %8s\n", "engine", "cold ms", "warm ms", "parallel ms", "x RT", "x RT par");
    bool allOk = true;
    for (const auto& e : engines) {
        if (only && std::strcmp(only, e.key) != 0) continue;
        if (dumpPath) {
            // Raw float32 output of every note, one after another, to compare builds sample by sample.
            std::ofstream f(std::string(dumpPath) + "." + e.key + ".f32", std::ios::binary);
            for (const auto& q : reqs) {
                const std::vector<float> y = e.engine->resample(q);
                f.write(reinterpret_cast<const char*>(y.data()), static_cast<std::streamsize>(y.size() * sizeof(float)));
            }
            continue;
        }
        const Result r = run(*e.engine, reqs);
        allOk &= r.ok;
        const double serialSec = (r.coldMs + r.warmMs * (notes - 1)) / 1000.0;
        std::printf("%-8s %10.1f %10.1f %12.1f %8.1f %8.1f%s\n", e.key, r.coldMs, r.warmMs, r.parallelMs,
                    r.audioSeconds / serialSec, r.parallelMs > 0 ? r.audioSeconds / (r.parallelMs / 1000.0) : 0.0,
                    r.ok ? "" : "  (empty output)");
    }
    return allOk ? 0 : 1;
}

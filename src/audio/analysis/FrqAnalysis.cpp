// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/analysis/FrqAnalysis.hpp"

#include "world/dio.h"
#include "world/harvest.h"
#include "world/stonemask.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

#define FP_TYPE float
extern "C" {
#include "libpyin/pyin.h"
}
#undef FP_TYPE

namespace utau::audio {

namespace {

// The range a singing voice can reach, for every method.
constexpr double kF0Floor = 60.0;
constexpr double kF0Ceiling = 1100.0;

size_t frameCount(const core::WavData& wav, int spf) {
    return (wav.samples.size() + static_cast<size_t>(spf) - 1) / static_cast<size_t>(spf);
}

/// RMS over two frames around each frame centre, as UTAU's amplitude column.
std::vector<double> frameAmplitudes(const core::WavData& wav, int spf, size_t frames) {
    std::vector<double> amp(frames, 0.0);
    const long n = static_cast<long>(wav.samples.size());
    for (size_t i = 0; i < frames; ++i) {
        const long centre = static_cast<long>(i) * spf;
        const long a = std::max(0L, centre - spf), b = std::min(n, centre + spf);
        double sum = 0.0;
        for (long k = a; k < b; ++k) sum += static_cast<double>(wav.samples[k]) * wav.samples[k];
        amp[i] = b > a ? std::sqrt(sum / static_cast<double>(b - a)) : 0.0;
    }
    return amp;
}

std::vector<double> pyinTrack(const core::WavData& wav, int spf, size_t frames) {
    std::vector<double> f0(frames, 0.0);
    const int fs = wav.sampleRate;
    pyin_config config = pyin_init(spf);
    config.fmin = static_cast<float>(kF0Floor);
    config.fmax = static_cast<float>(kF0Ceiling);
    config.trange = pyin_trange(config.nq, config.fmin, config.fmax);
    // The correlation is w samples long; the lags it searches must reach the longest period.
    config.w = std::max(64, fs / 125);
    config.nf = config.w + static_cast<int>(std::ceil(fs / kF0Floor)) + 4;
    // Padding by a frame keeps the last, partial frame (pyin counts whole hops only).
    std::vector<float> x(wav.samples.begin(), wav.samples.end());
    x.resize(frames * static_cast<size_t>(spf) + static_cast<size_t>(spf), 0.0f);
    int count = 0;
    float* track = pyin_analyze(config, x.data(), static_cast<int>(x.size()), static_cast<float>(fs), &count);
    if (track) {
        for (size_t i = 0; i < frames && static_cast<int>(i) < count; ++i) {
            const double v = track[i];
            f0[i] = std::isfinite(v) && v > 0.0 ? v : 0.0;
        }
    }
    std::free(track);
    return f0;
}

std::vector<double> worldTrack(const core::WavData& wav, int spf, size_t frames, bool harvest) {
    std::vector<double> out(frames, 0.0);
    const int fs = wav.sampleRate;
    const int n = static_cast<int>(wav.samples.size());
    const std::vector<double> x(wav.samples.begin(), wav.samples.end());
    // A frame period of exactly one .frq frame: WORLD's frame i sits at i * period.
    const double periodMs = spf * 1000.0 / fs;
    std::vector<double> times, f0;
    if (harvest) {
        HarvestOption option;
        InitializeHarvestOption(&option);
        option.f0_floor = kF0Floor;
        option.f0_ceil = kF0Ceiling;
        option.frame_period = periodMs;
        const int len = GetSamplesForHarvest(fs, n, periodMs);
        times.resize(static_cast<size_t>(len));
        f0.resize(static_cast<size_t>(len));
        Harvest(x.data(), n, fs, &option, times.data(), f0.data());
    } else {
        DioOption option;
        InitializeDioOption(&option);
        option.f0_floor = kF0Floor;
        option.f0_ceil = kF0Ceiling;
        option.frame_period = periodMs;
        option.speed = 1;
        const int len = GetSamplesForDIO(fs, n, periodMs);
        times.resize(static_cast<size_t>(len));
        std::vector<double> coarse(static_cast<size_t>(len));
        Dio(x.data(), n, fs, &option, times.data(), coarse.data());
        f0.resize(static_cast<size_t>(len));
        StoneMask(x.data(), n, fs, times.data(), coarse.data(), len, f0.data());
    }
    for (size_t i = 0; i < frames && i < f0.size(); ++i) out[i] = std::isfinite(f0[i]) && f0[i] > 0.0 ? f0[i] : 0.0;
    return out;
}

} // namespace

const char* frqMethodId(FrqMethod method) {
    switch (method) {
    case FrqMethod::Pyin: return "pyin";
    case FrqMethod::Harvest: return "harvest";
    case FrqMethod::Dio: return "dio";
    case FrqMethod::Autocorrelation: break;
    }
    return "autocorrelation";
}

FrqMethod frqMethodFromId(const char* id) {
    for (int m = 0; m < kFrqMethodCount; ++m) {
        if (id && std::strcmp(id, frqMethodId(static_cast<FrqMethod>(m))) == 0) return static_cast<FrqMethod>(m);
    }
    return FrqMethod::Pyin;
}

core::FrqData analyzeFrq(const core::WavData& wav, FrqMethod method, int samplesPerFrq) {
    if (method == FrqMethod::Autocorrelation || wav.samples.empty() || wav.sampleRate <= 0) {
        return core::generateFrq(wav, samplesPerFrq);
    }
    core::FrqData frq;
    frq.samplesPerFrq = std::max(64, samplesPerFrq);
    const size_t frames = frameCount(wav, frq.samplesPerFrq);
    frq.amp = frameAmplitudes(wav, frq.samplesPerFrq, frames);
    frq.f0 = method == FrqMethod::Pyin ? pyinTrack(wav, frq.samplesPerFrq, frames)
                                       : worldTrack(wav, frq.samplesPerFrq, frames, method == FrqMethod::Harvest);
    // Silence is unvoiced whatever the estimator heard in the noise floor.
    for (size_t i = 0; i < frames; ++i) {
        if (frq.amp[i] < 0.003) frq.f0[i] = 0.0;
    }
    double weighted = 0.0, weight = 0.0;
    for (size_t i = 0; i < frames; ++i) {
        if (frq.f0[i] > 0.0) {
            weighted += frq.f0[i] * frq.amp[i];
            weight += frq.amp[i];
        }
    }
    frq.averageF0 = weight > 0.0 ? weighted / weight : 220.0;
    return frq;
}

} // namespace utau::audio

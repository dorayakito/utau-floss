// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/analysis/TipsMarks.hpp"
#include "audio/analysis/FrqAnalysis.hpp"
#include "core/system/AtomicFile.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <complex>
#include <filesystem>
#include <fstream>
#include <numbers>

namespace utau::audio {

namespace {

constexpr std::uint16_t kVersion = 19; ///< TIPS 0.19 makes the file again when it finds another one
constexpr double kTwoPi = 2.0 * std::numbers::pi;

/// Phase of the fundamental around sample `at`, seen through a window of two periods.
double phaseAt(const std::vector<float>& x, double at, double period) {
    const auto centre = static_cast<long long>(std::llround(at));
    const auto half = static_cast<long long>(std::llround(period));
    std::complex<double> sum;
    for (long long i = std::max(-half, -centre); i <= half && centre + i < static_cast<long long>(x.size()); ++i) {
        const double window = 0.5 + 0.5 * std::cos(std::numbers::pi * static_cast<double>(i) / static_cast<double>(half));
        sum += x[static_cast<size_t>(centre + i)] * window * std::polar(1.0, -kTwoPi * (static_cast<double>(centre + i) - at) / period);
    }
    return std::arg(sum);
}

/// How alike the periods before and after `at` are, from -1 to 1.
double likeness(const std::vector<float>& x, double at, double period) {
    const auto t = static_cast<long long>(std::llround(period)), from = static_cast<long long>(std::llround(at)) - t;
    if (from < 0 || from + 2 * t > static_cast<long long>(x.size())) return 0.0;
    double ab = 0.0, aa = 0.0, bb = 0.0;
    for (long long i = from; i < from + t; ++i) {
        const double a = x[static_cast<size_t>(i)], b = x[static_cast<size_t>(i + t)];
        ab += a * b;
        aa += a * a;
        bb += b * b;
    }
    return ab / std::sqrt(aa * bb + 1e-12);
}

template <typename T>
void put(std::ostream& out, T value) {
    static_assert(std::endian::native == std::endian::little);
    out.write(reinterpret_cast<const char*>(&value), sizeof value);
}

} // namespace

std::vector<TipsMark> tipsMarks(const core::WavData& wav, const core::FrqData& frq) {
    const std::vector<float>& x = wav.samples;
    const double length = static_cast<double>(x.size()), hop = std::max(1, frq.samplesPerFrq);
    const auto periodOf = [&](size_t frame) { return wav.sampleRate / frq.f0[frame]; };

    std::vector<TipsMark> marks;
    const auto unvoicedUntil = [&](double end) {
        std::uint32_t at = marks.empty() ? 0 : marks.back().position;
        while (at + 1.5 * kTipsUnvoiced < end) marks.push_back({at += kTipsUnvoiced, kTipsUnvoiced});
    };

    // A frame has voice when the table has a pitch there and the sound does repeat with it.
    std::vector<char> voiced(frq.f0.size());
    for (size_t i = 0; i < voiced.size(); ++i) {
        voiced[i] = frq.f0[i] > 50.0 && frq.f0[i] < 880.0 && likeness(x, static_cast<double>(i) * hop, periodOf(i)) > 0.5;
    }

    for (size_t first = 0; first < voiced.size(); ++first) {
        if (!voiced[first]) continue;
        size_t last = first;
        while (last + 1 < voiced.size() && voiced[last + 1]) ++last;
        const double begin = std::max(0.0, (static_cast<double>(first) - 0.5) * hop);
        const double end = std::min(length, (static_cast<double>(last) + 0.5) * hop);
        const auto periodAt = [&](double at) {
            const double frame = std::clamp(at / hop, static_cast<double>(first), static_cast<double>(last));
            const auto i = static_cast<size_t>(frame);
            const double a = periodOf(i), b = periodOf(std::min(i + 1, last));
            return a + (b - a) * (frame - static_cast<double>(i));
        };
        if (end - begin >= 3.0 * periodAt(begin)) {
            const auto peak = static_cast<double>(std::max_element(x.begin() + static_cast<long long>(begin), x.begin() + static_cast<long long>(end)) - x.begin());
            const double phase = phaseAt(x, peak, periodAt(peak));
            // The next place with that phase, one period away.
            const auto step = [&](double at, double direction) {
                const double period = periodAt(at), next = at + direction * period;
                const double off = std::remainder(phaseAt(x, next, periodAt(next)) - phase, kTwoPi) / kTwoPi;
                return next - std::clamp(off, -0.2, 0.2) * period;
            };
            std::vector<double> places;
            for (double at = peak; at >= begin && places.size() < x.size(); at = step(at, -1.0)) places.push_back(at);
            std::reverse(places.begin(), places.end());
            for (double at = step(peak, 1.0); at < end && places.size() < x.size(); at = step(at, 1.0)) places.push_back(at);

            unvoicedUntil(places.front());
            for (size_t i = 0; i < places.size(); ++i) {
                const size_t a = i > 0 ? i - 1 : 0, b = std::min(i + 1, places.size() - 1);
                const double period = b > a ? (places[b] - places[a]) / static_cast<double>(b - a) : periodAt(places[i]);
                marks.push_back({static_cast<std::uint32_t>(std::lround(places[i])), static_cast<std::uint32_t>(std::lround(period))});
            }
        }
        first = last;
    }
    unvoicedUntil(length);
    return marks;
}

std::string tipsMarksPath(const std::string& wavPath) {
    const size_t dot = wavPath.find_last_of('.');
    return (dot == std::string::npos ? wavPath : wavPath.substr(0, dot)) + "_wav.pmk";
}

bool ensureTipsMarks(const std::string& wavPath, const core::WavData& wav) {
    const std::string path = tipsMarksPath(wavPath);
    std::error_code ec;
    if (std::filesystem::exists(path, ec)) return true;
    const std::vector<TipsMark> marks = tipsMarks(wav, analyzeFrq(wav, FrqMethod::Pyin));
    double sum = 0.0, count = 0.0;
    for (const TipsMark& m : marks) {
        if (m.period == kTipsUnvoiced) continue;
        sum += m.period;
        ++count;
    }
    if (count == 0.0) return false; // TIPS knows better what to do with it
    return core::replaceFileAtomically(path, [&](const std::string& out) {
        std::ofstream file(out, std::ios::binary);
        put(file, kVersion);
        put(file, sum / count);
        put(file, static_cast<std::uint32_t>(marks.size()));
        for (const TipsMark& m : marks) {
            put(file, m.position);
            put(file, m.period);
        }
        return static_cast<bool>(file.flush());
    });
}

} // namespace utau::audio

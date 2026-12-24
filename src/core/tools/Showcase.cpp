// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/tools/Showcase.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace utau::core {

namespace {

std::string trimmed(const std::string& s) {
    const auto first = s.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    const auto last = s.find_last_not_of(" \t\r\n");
    return s.substr(first, last - first + 1);
}

std::string lower(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

bool ascii(const std::string& s) {
    return std::all_of(s.begin(), s.end(), [](char c) { return static_cast<unsigned char>(c) < 0x80; });
}

int utf8Length(const std::string& s) {
    int n = 0;
    for (char c : s) {
        if ((static_cast<unsigned char>(c) & 0xC0) != 0x80) ++n;
    }
    return n;
}

} // namespace

std::string showcaseLyric(const std::string& alias) {
    std::string text = trimmed(alias);
    // VCV and CVVC aliases carry the vowel before: "a ka", "- ka". The syllable is what follows.
    const auto space = text.find_last_of(' ');
    if (space != std::string::npos) text = text.substr(space + 1);
    const std::string key = lower(text);
    static const char* const kSilent[] = {"", "r", "rest", "-", "+", "+~", "+*", "br", "breath", "息", "吸", "・", "sil", "pau"};
    for (const char* s : kSilent) {
        if (key == s) return {};
    }
    return text;
}

std::vector<ShowcasePhrase> groupShowcasePhrases(const std::vector<ShowcaseSyllable>& syllables, double gapSec,
                                                 int maxChars) {
    std::vector<ShowcasePhrase> phrases;
    int asciiCount = 0;
    for (const auto& s : syllables) asciiCount += ascii(s.text) ? 1 : 0;
    const bool spaced = asciiCount * 2 > static_cast<int>(syllables.size());

    int chars = 0;
    for (const auto& s : syllables) {
        const int len = utf8Length(s.text) + (spaced ? 1 : 0);
        using Break = ShowcaseSyllable::Break;
        const bool automatic = s.start - (phrases.empty() ? 0.0 : phrases.back().end) >= gapSec ||
                               (!phrases.empty() && chars + len > maxChars && !phrases.back().syllables.empty());
        const bool newLine = phrases.empty() || s.lineBreak == Break::NewLine || (s.lineBreak == Break::Auto && automatic);
        if (newLine) {
            phrases.push_back({});
            phrases.back().start = s.start;
            phrases.back().spaced = spaced;
            chars = 0;
        }
        ShowcasePhrase& p = phrases.back();
        p.syllables.push_back(s);
        p.end = std::max(p.end, s.end);
        chars += len;
    }
    return phrases;
}

std::string showcasePhraseText(const ShowcasePhrase& phrase) {
    std::string out;
    for (const auto& s : phrase.syllables) {
        if (phrase.spaced && !out.empty()) out += ' ';
        out += s.text;
    }
    return out;
}

void fftInPlace(std::vector<double>& re, std::vector<double>& im) {
    const size_t n = re.size();
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            std::swap(re[i], re[j]);
            std::swap(im[i], im[j]);
        }
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const double angle = -2.0 * std::numbers::pi / static_cast<double>(len);
        const double wr = std::cos(angle), wi = std::sin(angle);
        for (size_t i = 0; i < n; i += len) {
            double cr = 1.0, ci = 0.0;
            for (size_t k = 0; k < len / 2; ++k) {
                const size_t a = i + k, b = i + k + len / 2;
                const double xr = re[b] * cr - im[b] * ci;
                const double xi = re[b] * ci + im[b] * cr;
                re[b] = re[a] - xr;
                im[b] = im[a] - xi;
                re[a] += xr;
                im[a] += xi;
                const double nr = cr * wr - ci * wi;
                ci = cr * wi + ci * wr;
                cr = nr;
            }
        }
    }
}

std::vector<float> showcaseSpectrum(const std::vector<float>& mono, int sampleRate, double t, int bands) {
    constexpr size_t kSize = 2048;
    std::vector<float> out(static_cast<size_t>(std::max(0, bands)), 0.0f);
    if (bands <= 0 || sampleRate <= 0 || mono.empty()) return out;

    std::vector<double> re(kSize, 0.0), im(kSize, 0.0);
    const long long center = std::llround(t * sampleRate);
    const long long first = center - static_cast<long long>(kSize / 2);
    double windowSum = 0.0;
    for (size_t i = 0; i < kSize; ++i) {
        const double w = 0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * static_cast<double>(i) / (kSize - 1));
        windowSum += w;
        const long long idx = first + static_cast<long long>(i);
        if (idx >= 0 && idx < static_cast<long long>(mono.size())) re[i] = mono[static_cast<size_t>(idx)] * w;
    }
    fftInPlace(re, im);

    const double binHz = static_cast<double>(sampleRate) / kSize;
    const double lo = 50.0, hi = std::min(14000.0, sampleRate / 2.0);
    for (int b = 0; b < bands; ++b) {
        const double f0 = lo * std::pow(hi / lo, static_cast<double>(b) / bands);
        const double f1 = lo * std::pow(hi / lo, static_cast<double>(b + 1) / bands);
        auto k0 = static_cast<size_t>(std::floor(f0 / binHz));
        auto k1 = static_cast<size_t>(std::ceil(f1 / binHz));
        k0 = std::clamp<size_t>(k0, 1, kSize / 2 - 1);
        k1 = std::clamp<size_t>(k1, k0 + 1, kSize / 2);
        double peak = 0.0;
        for (size_t k = k0; k < k1; ++k) peak = std::max(peak, std::hypot(re[k], im[k]));
        const double amp = 2.0 * peak / windowSum;
        const double db = 20.0 * std::log10(std::max(amp, 1e-9));
        out[static_cast<size_t>(b)] = static_cast<float>(std::clamp((db + 70.0) / 70.0, 0.0, 1.0));
    }
    return out;
}

float showcaseLevel(const std::vector<float>& mono, int sampleRate, double t) {
    if (sampleRate <= 0 || mono.empty()) return 0.0f;
    const long long half = sampleRate / 40; // 25 ms each side
    const long long center = std::llround(t * sampleRate);
    double sum = 0.0;
    long long count = 0;
    for (long long i = std::max(0LL, center - half); i < std::min<long long>(static_cast<long long>(mono.size()), center + half); ++i) {
        sum += static_cast<double>(mono[static_cast<size_t>(i)]) * mono[static_cast<size_t>(i)];
        ++count;
    }
    if (count == 0) return 0.0f;
    // -50 dB is silence, -6 dB is loud.
    const double db = 10.0 * std::log10(std::max(sum / count, 1e-12));
    return static_cast<float>(std::clamp((db + 50.0) / 44.0, 0.0, 1.0));
}

std::uint32_t showcaseSeed(std::uint32_t a, std::uint32_t b) {
    std::uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u + (a << 6) + (a >> 2));
    h ^= h >> 16;
    h *= 0x85EBCA6Bu;
    h ^= h >> 13;
    h *= 0xC2B2AE35u;
    h ^= h >> 16;
    return h;
}

double showcaseRandom(std::uint32_t seed) {
    return static_cast<double>(showcaseSeed(seed, 0x51ED270Bu) >> 8) / static_cast<double>(1u << 24);
}

std::string pickShowcaseEncoder(const std::string& encodersList) {
    // Each line of `ffmpeg -encoders` is " V....D name   description".
    const auto has = [&encodersList](const char* name) {
        const std::string needle = std::string(" ") + name + " ";
        return encodersList.find(needle) != std::string::npos;
    };
    for (const char* name : {"libx264", "h264_videotoolbox", "h264_mf", "libopenh264", "mpeg4"}) {
        if (has(name)) return name;
    }
    return {};
}

std::vector<std::string> showcaseVideoArgs(const ShowcaseVideoJob& job) {
    const std::string size = std::to_string(job.width) + "x" + std::to_string(job.height);
    const std::string fps = std::to_string(job.fps);
    std::vector<std::string> a{job.ffmpeg, "-hide_banner", "-loglevel", "error", "-y",
                               "-f", "rawvideo", "-pix_fmt", "rgba", "-s", size, "-framerate", fps, "-i", "pipe:0",
                               "-i", job.wavPath, "-map", "0:v:0", "-map", "1:a:0", "-c:v", job.encoder};
    // About 0.2 bits per pixel: enough for flat colors and fine text after the sites encode it again.
    const double bits = std::clamp(static_cast<double>(job.width) * job.height * job.fps * 0.2, 4e6, 60e6);
    const std::string bitrate = std::to_string(static_cast<long long>(bits / 1000)) + "k";
    if (job.encoder == "libx264") {
        a.insert(a.end(), {"-preset", "medium", "-crf", "18", "-profile:v", "high", "-pix_fmt", "yuv420p"});
    } else if (job.encoder == "mpeg4") {
        a.insert(a.end(), {"-q:v", "2", "-pix_fmt", "yuv420p"});
    } else if (job.encoder == "h264_mf") {
        a.insert(a.end(), {"-b:v", bitrate, "-pix_fmt", "nv12"});
    } else {
        a.insert(a.end(), {"-b:v", bitrate, "-pix_fmt", "yuv420p"});
    }
    a.insert(a.end(), {"-g", std::to_string(job.fps * 2), "-c:a", "aac", "-b:a", "256k", "-shortest",
                       "-movflags", "+faststart", job.outPath});
    return a;
}

} // namespace utau::core

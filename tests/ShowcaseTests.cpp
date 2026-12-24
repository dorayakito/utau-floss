// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// The showcase without drawing: lyric text, phrases, the spectrum, repeatable chance and the FFmpeg command.
#include "core/tools/Showcase.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <numbers>
#include <stdexcept>

namespace {
using namespace utau::core;

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

void lyrics() {
    check(showcaseLyric("ka") == "ka", "a CV lyric stays");
    check(showcaseLyric("a ka") == "ka", "VCV: the syllable after the vowel");
    check(showcaseLyric("- ka") == "ka", "a phrase start");
    check(showcaseLyric("R").empty() && showcaseLyric("r").empty(), "rests are not shown");
    check(showcaseLyric("+").empty() && showcaseLyric("-").empty(), "held notes are not shown");
    check(showcaseLyric("br").empty() && showcaseLyric("息").empty(), "breaths are not shown");
    check(showcaseLyric("a R").empty(), "VCV into a rest");
    check(showcaseLyric(" か ") == "か", "kana, trimmed");
}

void phrases() {
    const std::vector<ShowcaseSyllable> latin{{0.0, 0.5, "hel"}, {0.5, 1.0, "lo"}, {2.0, 2.5, "world"}};
    const auto p = groupShowcasePhrases(latin, 0.6, 30);
    check(p.size() == 2, "a pause starts a new line");
    check(p[0].spaced && showcasePhraseText(p[0]) == "hel lo", "latin syllables are spaced");
    check(p[0].start == 0.0 && p[0].end == 1.0, "a line spans its syllables");

    const std::vector<ShowcaseSyllable> kana{{0.0, 0.3, "か"}, {0.3, 0.6, "ら"}, {0.6, 0.9, "す"}};
    const auto k = groupShowcasePhrases(kana, 0.6, 30);
    check(k.size() == 1 && !k[0].spaced && showcasePhraseText(k[0]) == "からす", "kana are joined");

    // Long lines break at the character limit, counted in characters, not bytes.
    std::vector<ShowcaseSyllable> many;
    for (int i = 0; i < 10; ++i) many.push_back({i * 0.2, i * 0.2 + 0.2, "あ"});
    check(groupShowcasePhrases(many, 0.6, 4).size() == 3, "a long line is broken");

    // Lines chosen by hand: a break where there is no pause, none where there is one.
    using Break = ShowcaseSyllable::Break;
    std::vector<ShowcaseSyllable> edited = latin;
    edited[1].lineBreak = Break::NewLine;
    edited[2].lineBreak = Break::SameLine;
    const auto e = groupShowcasePhrases(edited, 0.6, 30);
    check(e.size() == 2 && showcasePhraseText(e[0]) == "hel" && showcasePhraseText(e[1]) == "lo world",
          "line breaks chosen by hand");
    many[4].lineBreak = Break::SameLine;
    check(groupShowcasePhrases(many, 0.6, 4)[0].syllables.size() == 5, "staying on the line passes the character limit");
}

void spectrum() {
    // A 1 kHz sine at full scale: the band holding 1 kHz is the loudest, near the top.
    const int rate = 44100;
    std::vector<float> sine(rate);
    for (int i = 0; i < rate; ++i) sine[static_cast<size_t>(i)] = static_cast<float>(std::sin(2 * std::numbers::pi * 1000.0 * i / rate));
    const auto bands = showcaseSpectrum(sine, rate, 0.5, 32);
    check(bands.size() == 32, "one value per band");
    const auto loudest = std::max_element(bands.begin(), bands.end()) - bands.begin();
    const double f0 = 50.0 * std::pow(14000.0 / 50.0, loudest / 32.0);
    const double f1 = 50.0 * std::pow(14000.0 / 50.0, (loudest + 1) / 32.0);
    check(f0 <= 1100.0 && f1 >= 900.0, "the loudest band holds the sine");
    check(bands[static_cast<size_t>(loudest)] > 0.85f, "a full-scale sine is near the top");
    check(bands.front() < 0.3f, "far bands are low");

    const std::vector<float> silence(rate, 0.0f);
    const auto quiet = showcaseSpectrum(silence, rate, 0.5, 16);
    check(std::all_of(quiet.begin(), quiet.end(), [](float v) { return v == 0.0f; }), "silence is zero");
    check(showcaseLevel(silence, rate, 0.5) == 0.0f, "silence has no level");
    check(showcaseLevel(sine, rate, 0.5) > 0.8f, "a loud sine has a high level");
    check(showcaseSpectrum(sine, rate, 99.0, 8).size() == 8, "past the end: still one value per band");
}

void chance() {
    check(showcaseRandom(42) == showcaseRandom(42), "the same seed gives the same number");
    check(showcaseRandom(42) != showcaseRandom(43), "another seed, another number");
    double lo = 1.0, hi = 0.0;
    for (std::uint32_t i = 0; i < 1000; ++i) {
        const double r = showcaseRandom(showcaseSeed(i, 7));
        check(r >= 0.0 && r < 1.0, "numbers from 0 to 1");
        lo = std::min(lo, r);
        hi = std::max(hi, r);
    }
    check(lo < 0.05 && hi > 0.95, "numbers spread over the range");
}

void ffmpeg() {
    check(pickShowcaseEncoder(" V....D libx264              libx264 H.264\n V....D h264_videotoolbox x\n") == "libx264",
          "libx264 first");
    check(pickShowcaseEncoder(" V....D h264_mf              H264 via MediaFoundation\n V....D mpeg4 x\n") == "h264_mf",
          "the system's encoder without libx264");
    check(pickShowcaseEncoder(" A....D aac  AAC\n").empty(), "no video encoder");

    ShowcaseVideoJob job;
    job.ffmpeg = "ffmpeg";
    job.encoder = "libx264";
    job.wavPath = "song.wav";
    job.outPath = "out.mp4";
    const auto args = showcaseVideoArgs(job);
    const auto has = [&args](const std::string& a, const std::string& b) {
        for (size_t i = 0; i + 1 < args.size(); ++i) {
            if (args[i] == a && args[i + 1] == b) return true;
        }
        return false;
    };
    check(args.front() == "ffmpeg" && args.back() == "out.mp4", "program first, file last");
    check(has("-s", "1080x1920") && has("-pix_fmt", "rgba") && has("-i", "pipe:0"), "raw frames on the input");
    check(has("-c:v", "libx264") && has("-pix_fmt", "yuv420p"), "H.264 that phones play");
    check(has("-c:a", "aac") && has("-movflags", "+faststart"), "AAC audio, ready to stream");
    job.encoder = "h264_mf";
    const auto mf = showcaseVideoArgs(job);
    check(std::find(mf.begin(), mf.end(), "nv12") != mf.end(), "Media Foundation takes NV12");
}

} // namespace

int main() {
    try {
        lyrics();
        phrases();
        spectrum();
        chance();
        ffmpeg();
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << "\n";
        return 1;
    }
    std::cout << "Showcase tests passed\n";
    return 0;
}

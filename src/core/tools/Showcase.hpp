// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// The parts of the showcase (the song as a video) that need no drawing: the text of the lyrics,
// their phrases, the spectrum of the audio, chance that repeats, and the FFmpeg command.
// Every function here depends only on its arguments, so a frame is the same in the preview and
// in the video, whatever frames came before it.

#include <cstdint>
#include <string>
#include <vector>

namespace utau::core {

/// The text a note shows on screen: "a ka" (VCV) gives "ka", "- ka" gives "ka". Empty for what is not
/// sung as a syllable: rests ("R"), breaths, held notes ("+", "-") and empty lyrics.
std::string showcaseLyric(const std::string& alias);

struct ShowcaseSyllable {
    enum class Break { Auto, NewLine, SameLine };
    double start = 0.0; ///< Seconds
    double end = 0.0;
    std::string text;
    Break lineBreak = Break::Auto; ///< Auto: by the pause and the length of the line
};

/// A line of the lyrics: the syllables sung together, with no long pause between them.
struct ShowcasePhrase {
    std::vector<ShowcaseSyllable> syllables;
    double start = 0.0;
    double end = 0.0;
    bool spaced = false; ///< Latin letters: a space between syllables. Kana, hanzi: none.
};

/// Groups syllables (sorted by start) into lines: a new line after a pause of `gapSec` or more, or once
/// the line has `maxChars` characters (UTF-8 characters, not bytes). A syllable's lineBreak, when not
/// Auto, decides instead.
std::vector<ShowcasePhrase> groupShowcasePhrases(const std::vector<ShowcaseSyllable>& syllables, double gapSec,
                                                 int maxChars);

/// The text of a phrase as shown.
std::string showcasePhraseText(const ShowcasePhrase& phrase);

/// In-place radix-2 FFT. `re` and `im` have the same size, a power of two.
void fftInPlace(std::vector<double>& re, std::vector<double>& im);

/// Spectrum of `mono` around second `t`: `bands` values from 0 (silence, -70 dB) to 1 (full scale), from
/// 50 Hz to 14 kHz in steps that are even to the ear (log scale). A window of 2048 frames, Hann.
std::vector<float> showcaseSpectrum(const std::vector<float>& mono, int sampleRate, double t, int bands);

/// Loudness of `mono` around second `t` (RMS over 50 ms), from 0 to 1.
float showcaseLevel(const std::vector<float>& mono, int sampleRate, double t);

/// A number from 0 to 1 that is always the same for the same seed.
double showcaseRandom(std::uint32_t seed);
/// Mixes two numbers into a seed.
std::uint32_t showcaseSeed(std::uint32_t a, std::uint32_t b);

/// The H.264 encoder to use, from what `ffmpeg -encoders` lists: libx264 when there is one, else the
/// system's (VideoToolbox, Media Foundation), else OpenH264; "mpeg4" as a last resort. Empty if none.
std::string pickShowcaseEncoder(const std::string& encodersList);

struct ShowcaseVideoJob {
    std::string ffmpeg;
    std::string encoder; ///< From pickShowcaseEncoder
    int width = 1080;
    int height = 1920;
    int fps = 30;
    std::string wavPath; ///< The song's audio
    std::string outPath; ///< .mp4
};

/// FFmpeg's arguments: frames come as raw RGBA on its input, the audio from the WAV, out an MP4
/// (H.264 + AAC) that phones and the sites play.
std::vector<std::string> showcaseVideoArgs(const ShowcaseVideoJob& job);

} // namespace utau::core

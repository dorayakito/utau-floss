// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace utau::audio {

namespace fx {
class EffectChain;
}

/// An instrumental (backing track) ready to play and to draw: stereo at the playback rate, with the
/// peaks of every block of frames, so that a long song can be drawn at any zoom without a scan.
struct BackingAudio {
    static constexpr int kRate = 44100;   ///< Same as the rate the project is played at
    static constexpr int kPeakBlock = 128; ///< Frames per peak
    static constexpr double kMaxSeconds = 20.0 * 60.0;

    std::string path;
    std::shared_ptr<const std::vector<float>> stereo; ///< Interleaved left/right
    std::vector<float> peakMin, peakMax;              ///< Mono mix, one pair per block

    size_t frames() const { return stereo ? stereo->size() / 2 : 0; }
    double durationSec() const { return static_cast<double>(frames()) / kRate; }
    /// Lowest and highest mono sample from frame `from` to frame `to` (fractions and outside values are fine;
    /// 0 and 0 where there is no audio).
    void range(double from, double to, float& low, float& high) const;
};

/// Adds `frames` stereo frames of `stereo` to `out`, starting at frame `first` of it. A negative `first`
/// is silence before the start; past the end, nothing is added.
void mixBacking(float* out, size_t frames, const std::vector<float>& stereo, long long first, float gain);
/// The same, with the gain going from `from` to `to` along the frames.
void mixBacking(float* out, size_t frames, const std::vector<float>& stereo, long long first, float from, float to);

/// The whole of `stereo` through `chain`, with the effects' tail after it. Takes the chain for as long as
/// it runs.
std::vector<float> withEffects(const std::vector<float>& stereo, fx::EffectChain& chain);

/// File types that can be loaded: wav, mp3 and ogg (by extension).
bool isBackingFile(const std::string& path);
/// "*.mp3 *.wav *.ogg", for file dialogs.
const char* backingFileGlobs();

/// Decodes the file (WAV, MP3 or Ogg Vorbis), converts it to stereo at kRate and measures its peaks.
/// Null, with the reason in `error`, when the file cannot be read, is not audio, or is longer than kMaxSeconds.
std::shared_ptr<const BackingAudio> loadBackingAudio(const std::string& path, std::string* error = nullptr);

} // namespace utau::audio

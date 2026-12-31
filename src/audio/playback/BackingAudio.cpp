// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/playback/BackingAudio.hpp"
#include "audio/fx/EffectChain.hpp"

#include "audio/resamplers/RateConverter.hpp"

#define DR_WAV_NO_STDIO
#define DR_MP3_NO_STDIO
#include "dr_libs/dr_wav.h"
#include "dr_libs/dr_mp3.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>

extern "C" int stb_vorbis_decode_memory(const unsigned char* mem, int len, int* channels, int* sample_rate, short** output);

namespace utau::audio {
namespace {

constexpr uintmax_t kMaxFileBytes = 512ull * 1024 * 1024;

std::string extensionOf(const std::string& path) {
    std::string ext = std::filesystem::path(path).extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext;
}

/// Interleaved samples as read from a file, before they become stereo at kRate.
struct Raw {
    int rate = 0;
    int channels = 0;
    std::vector<float> samples;
};

bool decode(const std::string& ext, const std::vector<unsigned char>& bytes, Raw& raw, std::string& error) {
    if (ext == ".wav") {
        unsigned int channels = 0, rate = 0;
        drwav_uint64 frames = 0;
        float* pcm = drwav_open_memory_and_read_pcm_frames_f32(bytes.data(), bytes.size(), &channels, &rate, &frames, nullptr);
        if (!pcm) { error = "This WAV file cannot be read."; return false; }
        raw.channels = static_cast<int>(channels);
        raw.rate = static_cast<int>(rate);
        raw.samples.assign(pcm, pcm + frames * channels);
        drwav_free(pcm, nullptr);
    } else if (ext == ".mp3") {
        drmp3_config config{};
        drmp3_uint64 frames = 0;
        float* pcm = drmp3_open_memory_and_read_pcm_frames_f32(bytes.data(), bytes.size(), &config, &frames, nullptr);
        if (!pcm) { error = "This MP3 file cannot be read."; return false; }
        raw.channels = static_cast<int>(config.channels);
        raw.rate = static_cast<int>(config.sampleRate);
        raw.samples.assign(pcm, pcm + frames * config.channels);
        drmp3_free(pcm, nullptr);
    } else if (ext == ".ogg") {
        int channels = 0, rate = 0;
        short* pcm = nullptr;
        const int frames = stb_vorbis_decode_memory(bytes.data(), static_cast<int>(bytes.size()), &channels, &rate, &pcm);
        if (frames <= 0 || !pcm) { error = "This Ogg Vorbis file cannot be read."; std::free(pcm); return false; }
        raw.channels = channels;
        raw.rate = rate;
        raw.samples.resize(static_cast<size_t>(frames) * static_cast<size_t>(channels));
        for (size_t i = 0; i < raw.samples.size(); ++i) raw.samples[i] = static_cast<float>(pcm[i]) / 32768.0f;
        std::free(pcm);
    } else {
        error = "This audio format is not supported. Use WAV, MP3 or OGG.";
        return false;
    }
    if (raw.channels < 1 || raw.rate < 8000 || raw.rate > 384000 || raw.samples.empty()) {
        error = "This file has no usable audio.";
        return false;
    }
    return true;
}

} // namespace

std::vector<float> withEffects(const std::vector<float>& stereo, fx::EffectChain& chain) {
    const std::lock_guard own(chain.renderMutex());
    chain.reset();
    const size_t tail = static_cast<size_t>(std::max(0.0, chain.tailSeconds()) * BackingAudio::kRate);
    const size_t frames = stereo.size() / 2 + tail;
    std::vector<float> left(frames, 0.0f), right(frames, 0.0f), out(frames * 2);
    for (size_t i = 0; i < stereo.size() / 2; ++i) {
        left[i] = stereo[i * 2];
        right[i] = stereo[i * 2 + 1];
    }
    chain.process(left.data(), right.data(), frames);
    for (size_t i = 0; i < frames; ++i) {
        out[i * 2] = std::isfinite(left[i]) ? left[i] : 0.0f;
        out[i * 2 + 1] = std::isfinite(right[i]) ? right[i] : 0.0f;
    }
    return out;
}

bool isBackingFile(const std::string& path) {
    const std::string ext = extensionOf(path);
    return ext == ".wav" || ext == ".mp3" || ext == ".ogg";
}

const char* backingFileGlobs() { return "*.mp3 *.wav *.ogg"; }

void BackingAudio::range(double from, double to, float& low, float& high) const {
    low = high = 0.0f;
    const size_t total = frames();
    if (total == 0 || to <= 0.0 || from >= static_cast<double>(total)) return;
    from = std::max(0.0, from);
    to = std::min(static_cast<double>(total), std::max(to, from + 1.0));
    const std::vector<float>& s = *stereo;
    const auto first = static_cast<size_t>(from), last = std::min(total, static_cast<size_t>(std::ceil(to)));
    low = 1.0f;
    high = -1.0f;
    if (last - first <= 2 * static_cast<size_t>(kPeakBlock)) {
        for (size_t i = first; i < last; ++i) {
            const float v = 0.5f * (s[2 * i] + s[2 * i + 1]);
            low = std::min(low, v);
            high = std::max(high, v);
        }
    } else {
        const size_t b0 = first / kPeakBlock, b1 = std::min(peakMin.size(), (last + kPeakBlock - 1) / kPeakBlock);
        for (size_t b = b0; b < b1; ++b) {
            low = std::min(low, peakMin[b]);
            high = std::max(high, peakMax[b]);
        }
    }
    if (low > high) low = high = 0.0f;
}

void mixBacking(float* out, size_t frames, const std::vector<float>& stereo, long long first, float gain) {
    const long long total = static_cast<long long>(stereo.size() / 2);
    const long long from = std::max<long long>(0, -first);
    const long long to = std::min<long long>(static_cast<long long>(frames), total - first);
    for (long long i = from; i < to; ++i) {
        const size_t src = static_cast<size_t>(first + i) * 2;
        out[2 * i] += gain * stereo[src];
        out[2 * i + 1] += gain * stereo[src + 1];
    }
}

void mixBacking(float* out, size_t frames, const std::vector<float>& stereo, long long first, float from, float to) {
    if (from == to) return mixBacking(out, frames, stereo, first, to);
    const long long total = static_cast<long long>(stereo.size() / 2);
    const float step = (to - from) / static_cast<float>(frames);
    for (long long i = std::max<long long>(0, -first); i < std::min(static_cast<long long>(frames), total - first); ++i) {
        const size_t src = static_cast<size_t>(first + i) * 2;
        const float gain = from + step * static_cast<float>(i + 1);
        out[2 * i] += gain * stereo[src];
        out[2 * i + 1] += gain * stereo[src + 1];
    }
}

std::shared_ptr<const BackingAudio> loadBackingAudio(const std::string& path, std::string* error) {
    const auto fail = [&](const std::string& why) -> std::shared_ptr<const BackingAudio> {
        if (error) *error = why;
        return nullptr;
    };
    std::error_code ec;
    const uintmax_t size = std::filesystem::file_size(path, ec);
    if (ec) return fail("The file cannot be opened.");
    if (size == 0 || size > kMaxFileBytes) return fail("The file is empty or too large.");
    std::vector<unsigned char> bytes(static_cast<size_t>(size));
    {
        std::ifstream in(path, std::ios::binary);
        if (!in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size))) return fail("The file cannot be read.");
    }

    Raw raw;
    std::string why;
    if (!decode(extensionOf(path), bytes, raw, why)) return fail(why);
    bytes = {};

    const size_t channels = static_cast<size_t>(raw.channels);
    const size_t inFrames = raw.samples.size() / channels;
    if (static_cast<double>(inFrames) / raw.rate > BackingAudio::kMaxSeconds) return fail("The audio is longer than 20 minutes.");

    // Left and right: a mono file sings from both, and extra channels beyond the second are dropped.
    std::vector<float> left(inFrames), right(inFrames);
    for (size_t i = 0; i < inFrames; ++i) {
        left[i] = raw.samples[i * channels];
        right[i] = channels > 1 ? raw.samples[i * channels + 1] : left[i];
    }
    raw.samples = {};
    if (raw.rate != BackingAudio::kRate) {
        left = convertRate(left, raw.rate, BackingAudio::kRate);
        right = convertRate(right, raw.rate, BackingAudio::kRate);
    }
    const size_t frames = std::min(left.size(), right.size());

    auto audio = std::make_shared<BackingAudio>();
    audio->path = path;
    auto stereo = std::make_shared<std::vector<float>>(frames * 2);
    for (size_t i = 0; i < frames; ++i) {
        (*stereo)[2 * i] = left[i];
        (*stereo)[2 * i + 1] = right[i];
    }
    const size_t blocks = (frames + BackingAudio::kPeakBlock - 1) / BackingAudio::kPeakBlock;
    audio->peakMin.assign(blocks, 0.0f);
    audio->peakMax.assign(blocks, 0.0f);
    for (size_t b = 0; b < blocks; ++b) {
        float low = 1.0f, high = -1.0f;
        const size_t end = std::min(frames, (b + 1) * BackingAudio::kPeakBlock);
        for (size_t i = b * BackingAudio::kPeakBlock; i < end; ++i) {
            const float v = 0.5f * ((*stereo)[2 * i] + (*stereo)[2 * i + 1]);
            low = std::min(low, v);
            high = std::max(high, v);
        }
        audio->peakMin[b] = low;
        audio->peakMax[b] = high;
    }
    audio->stereo = std::move(stereo);
    return audio;
}

} // namespace utau::audio

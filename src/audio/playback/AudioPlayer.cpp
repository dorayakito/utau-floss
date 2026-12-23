// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/playback/AudioPlayer.hpp"
#include "audio/playback/BackingAudio.hpp"
#include "miniaudio/miniaudio.h"

#include <algorithm>
#include <chrono>
#include <cstring>

namespace utau::audio {

struct AudioPlayer::Impl {
    ma_device device{};
    bool initialized = false;
    std::string openedDevice; ///< Device name the open device was created for ("" = default)
};

namespace {

int64_t nowNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch()).count();
}

/// Looks up a playback device by name. Returns false when no device has that name, so the caller
/// can fall back to the system default instead of failing to play.
bool findPlaybackDevice(const std::string& name, ma_device_id& outId) {
    if (name.empty()) return false;
    ma_context ctx;
    if (ma_context_init(nullptr, 0, nullptr, &ctx) != MA_SUCCESS) return false;
    ma_device_info* infos = nullptr;
    ma_uint32 count = 0;
    bool found = false;
    if (ma_context_get_devices(&ctx, &infos, &count, nullptr, nullptr) == MA_SUCCESS) {
        for (ma_uint32 i = 0; i < count && !found; ++i) {
            if (name == infos[i].name) {
                outId = infos[i].id;
                found = true;
            }
        }
    }
    ma_context_uninit(&ctx);
    return found;
}

} // namespace

std::vector<std::string> AudioPlayer::outputDevices() {
    std::vector<std::string> names;
    ma_context ctx;
    if (ma_context_init(nullptr, 0, nullptr, &ctx) != MA_SUCCESS) return names;
    ma_device_info* infos = nullptr;
    ma_uint32 count = 0;
    if (ma_context_get_devices(&ctx, &infos, &count, nullptr, nullptr) == MA_SUCCESS) {
        for (ma_uint32 i = 0; i < count; ++i) names.emplace_back(infos[i].name);
    }
    ma_context_uninit(&ctx);
    return names;
}

void audioCallback(void* pDeviceRaw, void* pOutput, const void* /*pInput*/, unsigned int frameCount) {
    auto* pDevice = static_cast<ma_device*>(pDeviceRaw);
    auto* self = static_cast<AudioPlayer*>(pDevice->pUserData);
    auto* out = static_cast<float*>(pOutput);
    const size_t ch = static_cast<size_t>(std::clamp(self ? self->m_channels : 1, 1, 2));

    if (!self || !self->m_playing.load(std::memory_order_acquire)) {
        std::memset(out, 0, frameCount * ch * sizeof(float));
        return;
    }

    if (self->m_streaming.load(std::memory_order_acquire)) {
        std::lock_guard<std::mutex> lock(self->m_mutex);
        const bool open = self->m_streamOpen.load(std::memory_order_acquire);
        size_t cursor = self->m_cursor.load(std::memory_order_acquire);
        const size_t totalFrames = self->m_streamBuffer.size() / ch;
        const size_t remaining = (cursor < totalFrames) ? (totalFrames - cursor) : 0;

        // Pre-roll (and re-roll after an underrun): wait for a cushion of rendered audio.
        if (!self->m_primed.load(std::memory_order_acquire)) {
            if (remaining >= self->m_primeFrames || !open) {
                self->m_primed.store(true, std::memory_order_release);
            } else {
                std::memset(out, 0, frameCount * ch * sizeof(float));
                return;
            }
        }

        const size_t toCopy = std::min<size_t>(frameCount, remaining);
        if (toCopy > 0) {
            std::memcpy(out, self->m_streamBuffer.data() + cursor * ch, toCopy * ch * sizeof(float));
        }
        // The instrumentals are added by frame number, so that they stop and go on with the stream.
        const bool backing = !self->m_backings.empty() && ch == 2;
        const auto addBacking = [&](size_t frames) {
            if (!backing) return;
            for (const auto& b : self->m_backings) {
                if (b.stereo) mixBacking(out, frames, *b.stereo, b.originFrame + static_cast<long long>(cursor), b.gain);
            }
        };
        const auto backingPlaysAt = [&](size_t frame) {
            if (!backing) return false;
            for (const auto& b : self->m_backings) {
                if (b.stereo && b.originFrame + static_cast<long long>(frame) < static_cast<long long>(b.stereo->size() / 2)) return true;
            }
            return false;
        };
        if (toCopy < frameCount) {
            std::memset(out + toCopy * ch, 0, (frameCount - toCopy) * ch * sizeof(float));
            if (!open) {
                // Stream finished: the instrumental may still have its ending to play.
                if (backingPlaysAt(cursor + toCopy)) {
                    addBacking(frameCount);
                    self->advance(cursor, cursor + frameCount);
                    return;
                }
                // Play out what is left, then stop.
                addBacking(toCopy);
                self->advance(cursor, cursor + toCopy);
                self->m_playing.store(false, std::memory_order_release);
                return;
            }
            // Underrun: the renderer is behind. Keep the cursor at the last sample played and
            // re-prime, so the audio pauses in sync instead of skipping ahead.
            addBacking(toCopy);
            self->advance(cursor, cursor + toCopy);
            self->m_primed.store(false, std::memory_order_release);
            return;
        }
        addBacking(toCopy);
        self->advance(cursor, cursor + toCopy);
        return;
    }

    std::shared_ptr<const std::vector<float>> buf;
    {
        std::lock_guard<std::mutex> lock(self->m_mutex);
        buf = self->m_buffer;
    }

    if (!buf || buf->empty()) {
        std::memset(out, 0, frameCount * ch * sizeof(float));
        self->m_playing.store(false, std::memory_order_release);
        return;
    }

    size_t cursor = self->m_cursor.load(std::memory_order_acquire);
    const size_t totalFrames = buf->size() / ch;
    const size_t remaining = (cursor < totalFrames) ? (totalFrames - cursor) : 0;
    const size_t toCopy = std::min<size_t>(frameCount, remaining);

    size_t toCopy2 = toCopy;
    if (toCopy > 0) {
        std::memcpy(out, buf->data() + cursor * ch, toCopy * ch * sizeof(float));
    }
    if (int left = self->m_fadeLeft.load(std::memory_order_acquire); left >= 0) {
        const float total = static_cast<float>(std::max(1, self->m_fadeTotal.load(std::memory_order_relaxed)));
        for (size_t f = 0; f < toCopy; ++f) {
            const float gain = static_cast<float>(left) / total;
            for (size_t c = 0; c < ch; ++c) out[f * ch + c] *= gain;
            if (left > 0) --left;
            else if (toCopy2 == toCopy) toCopy2 = f; // silent from here: the end
        }
        self->m_fadeLeft.store(left, std::memory_order_release);
        if (toCopy2 < toCopy) {
            std::memset(out + toCopy2 * ch, 0, (toCopy - toCopy2) * ch * sizeof(float));
            self->m_playing.store(false, std::memory_order_release);
        }
    }
    if (toCopy < frameCount) {
        std::memset(out + toCopy * ch, 0, (frameCount - toCopy) * ch * sizeof(float));
        self->m_playing.store(false, std::memory_order_release);
    }
    self->advance(cursor, cursor + toCopy);
}

AudioPlayer::AudioPlayer() : m_impl(std::make_unique<Impl>()) {}

AudioPlayer::~AudioPlayer() {
    stop();
    if (m_impl && m_impl->initialized) {
        ma_device_uninit(&m_impl->device);
        m_impl->initialized = false;
    }
}

bool AudioPlayer::ensureDevice(int sampleRate, int channels) {
    const int ch = std::clamp(channels, 1, 2);
    const bool deviceChanged = m_impl->openedDevice != m_deviceName;
    if (!m_impl->initialized || m_sampleRate != sampleRate || m_channels != ch || deviceChanged) {
        if (m_impl->initialized) {
            ma_device_uninit(&m_impl->device);
            m_impl->initialized = false;
        }
        ma_device_config config = ma_device_config_init(ma_device_type_playback);
        config.playback.format = ma_format_f32;
        config.playback.channels = static_cast<ma_uint32>(ch);
        config.sampleRate = static_cast<ma_uint32>(sampleRate);
        config.dataCallback = reinterpret_cast<ma_device_data_proc>(audioCallback);
        config.pUserData = this;

        // A selected device that is no longer present falls back to the system default.
        ma_device_id selectedId{};
        const bool haveId = findPlaybackDevice(m_deviceName, selectedId);
        if (haveId) config.playback.pDeviceID = &selectedId;

        if (ma_device_init(nullptr, &config, &m_impl->device) != MA_SUCCESS) {
            return false;
        }
        m_impl->openedDevice = m_deviceName;
        m_impl->initialized = true;
        m_sampleRate = sampleRate;
        m_channels = ch;
    }
    return true;
}

void AudioPlayer::advance(size_t from, size_t to) {
    m_blockTimeNs.store(0);
    m_blockStart.store(from);
    m_cursor.store(to);
    m_blockTimeNs.store(nowNs());
}

double AudioPlayer::currentFrame() const {
    for (int attempt = 0; attempt < 16; ++attempt) {
        const int64_t time = m_blockTimeNs.load();
        const double from = static_cast<double>(m_blockStart.load());
        const double to = static_cast<double>(m_cursor.load());
        if (time == 0 || time != m_blockTimeNs.load()) continue; // being written right now
        return std::min(to, from + static_cast<double>(nowNs() - time) * 1e-9 * m_sampleRate);
    }
    return static_cast<double>(m_cursor.load());
}

bool AudioPlayer::playBuffer(std::vector<float> samples, int sampleRate, int channels) {
    if (samples.empty()) return false;
    if (!ensureDevice(sampleRate, channels)) return false;

    m_streaming.store(false, std::memory_order_release);
    m_streamOpen.store(false, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_buffer = std::make_shared<const std::vector<float>>(std::move(samples));
    }
    m_fadeLeft.store(-1, std::memory_order_release);
    m_cursor.store(0, std::memory_order_release);
    m_playing.store(true, std::memory_order_release);

    if (ma_device_is_started(&m_impl->device) == MA_FALSE) {
        if (ma_device_start(&m_impl->device) != MA_SUCCESS) {
            m_playing.store(false, std::memory_order_release);
            return false;
        }
    }
    return true;
}

bool AudioPlayer::startStream(int sampleRate, int channels) {
    if (!ensureDevice(sampleRate, channels)) return false;

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_streamBuffer.clear();
    }
    m_primeFrames = static_cast<size_t>(m_streamPrimeSec * sampleRate);
    m_primed.store(false, std::memory_order_release);
    m_streaming.store(true, std::memory_order_release);
    m_streamOpen.store(true, std::memory_order_release);
    m_cursor.store(0, std::memory_order_release);
    m_playing.store(true, std::memory_order_release);

    if (ma_device_is_started(&m_impl->device) == MA_FALSE) {
        if (ma_device_start(&m_impl->device) != MA_SUCCESS) {
            m_playing.store(false, std::memory_order_release);
            m_streamOpen.store(false, std::memory_order_release);
            return false;
        }
    }
    return true;
}

void AudioPlayer::setBackings(std::vector<BackingSource> sources) {
    std::erase_if(sources, [](const BackingSource& b) { return !b.stereo; });
    std::lock_guard<std::mutex> lock(m_mutex);
    m_backings = std::move(sources);
}

void AudioPlayer::pushStreamSamples(const std::vector<float>& samples) {
    if (samples.empty()) return;
    std::lock_guard<std::mutex> lock(m_mutex);
    m_streamBuffer.insert(m_streamBuffer.end(), samples.begin(), samples.end());
}

void AudioPlayer::finishStream() {
    m_streamOpen.store(false, std::memory_order_release);
}

void AudioPlayer::fadeOutBuffer(double ms) {
    if (m_streaming.load(std::memory_order_acquire) || !m_playing.load(std::memory_order_acquire)) return;
    const int frames = std::max(1, static_cast<int>(ms / 1000.0 * std::max(1, m_sampleRate)));
    m_fadeTotal.store(frames, std::memory_order_relaxed);
    m_fadeLeft.store(frames, std::memory_order_release);
}

void AudioPlayer::stop() {
    m_playing.store(false, std::memory_order_release);
    m_streamOpen.store(false, std::memory_order_release);
    m_cursor.store(0, std::memory_order_release);
}

} // namespace utau::audio

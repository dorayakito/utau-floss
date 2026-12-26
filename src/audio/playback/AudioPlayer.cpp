// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/playback/AudioPlayer.hpp"
#include "audio/playback/BackingAudio.hpp"
#include "miniaudio/miniaudio.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

namespace utau::audio {

struct AudioPlayer::Impl {
    ma_device device{};
    bool initialized = false;
    std::string openedDevice; ///< Device name the open device was created for ("" = default)
};

namespace {

/// A short decaying tone, higher on the first beat of the bar; `from` is where in it `out` begins.
void addTick(float* out, size_t frames, size_t from, bool accent, size_t ch, int sampleRate) {
    const size_t length = static_cast<size_t>(sampleRate * 0.03);
    const double hz = accent ? 1760.0 : 1175.0;
    for (size_t i = 0; i < frames && from + i < length; ++i) {
        const double t = static_cast<double>(from + i) / sampleRate;
        const auto v = static_cast<float>(0.35 * std::sin(2.0 * 3.14159265358979 * hz * t) * std::exp(-t / 0.006));
        for (size_t c = 0; c < ch; ++c) out[i * ch + c] += v;
    }
}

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
        self->readStream(out, frameCount);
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
    self->advance(cursor, cursor + toCopy, cursor + toCopy);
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

void AudioPlayer::advance(size_t from, size_t to, size_t next) {
    m_blockTimeNs.store(0);
    m_blockStart.store(from);
    m_blockEnd.store(to);
    m_cursor.store(next);
    m_blockTimeNs.store(nowNs());
}

double AudioPlayer::currentFrame() const {
    double frame = static_cast<double>(m_cursor.load());
    for (int attempt = 0; attempt < 16; ++attempt) {
        const int64_t time = m_blockTimeNs.load();
        const double from = static_cast<double>(m_blockStart.load());
        const double to = static_cast<double>(m_blockEnd.load());
        if (time == 0 || time != m_blockTimeNs.load()) continue; // being written right now
        frame = std::min(to, from + static_cast<double>(nowNs() - time) * 1e-9 * m_sampleRate);
        break;
    }
    const double start = static_cast<double>(m_loopStart.load()), end = static_cast<double>(m_loopEnd.load());
    if (end > start && frame >= end) frame = start + std::fmod(frame - start, end - start);
    return frame;
}

void AudioPlayer::addClicks(float* out, size_t frames, size_t at, size_t ch) const {
    const size_t length = static_cast<size_t>(m_sampleRate * 0.03);
    auto it = std::lower_bound(m_clicks.begin(), m_clicks.end(), at > length ? at - length : 0,
                               [](const Click& c, size_t frame) { return c.frame < frame; });
    for (; it != m_clicks.end() && it->frame < at + frames; ++it) {
        const size_t skip = it->frame < at ? at - it->frame : 0;  // the tick began before this block
        const size_t delay = it->frame > at ? it->frame - at : 0; // or begins inside it
        addTick(out + delay * ch, frames - delay, skip, it->accent, ch, m_sampleRate);
    }
}

void AudioPlayer::setClicks(std::vector<Click> clicks) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_clicks = std::move(clicks);
}

void AudioPlayer::readStream(float* out, size_t frames) {
    const size_t ch = static_cast<size_t>(std::clamp(m_channels, 1, 2));
    std::memset(out, 0, frames * ch * sizeof(float));
    std::lock_guard<std::mutex> lock(m_mutex);
    size_t cursor = m_cursor.load(std::memory_order_acquire);
    size_t done = 0;
    // The count-in: ticks alone, with the stream held where it starts.
    while (done < frames && m_countInLeft > 0) {
        const size_t at = m_countInTotal - m_countInLeft;
        const size_t beat = at / m_countInBeat, offset = at % m_countInBeat;
        const size_t n = std::min({frames - done, m_countInBeat - offset, m_countInLeft});
        addTick(out + done * ch, n, offset, beat % 4 == 0, ch, m_sampleRate);
        done += n;
        m_countInLeft -= n;
    }
    if (done == frames) {
        advance(cursor, cursor, cursor);
        return;
    }

    const bool open = m_streamOpen.load(std::memory_order_acquire);
    const size_t buffered = m_streamBuffer.size() / ch;
    // Pre-roll (and re-roll after an underrun): wait for a cushion of rendered audio.
    if (!m_primed.load(std::memory_order_acquire)) {
        if ((buffered > cursor && buffered - cursor >= m_primeFrames) || !open) {
            m_primed.store(true, std::memory_order_release);
        } else {
            return;
        }
    }

    const size_t loopStart = m_loopStart.load(), loopEnd = m_loopEnd.load();
    // The instrumentals are added by frame number, so that they stop and go on with the stream.
    const bool backing = !m_backings.empty() && ch == 2;
    const auto addOver = [&](size_t count) {
        if (backing) {
            for (const auto& b : m_backings) {
                if (b.stereo) mixBacking(out + done * ch, count, *b.stereo, b.originFrame + static_cast<long long>(cursor), b.gain);
            }
        }
        addClicks(out + done * ch, count, cursor, ch);
    };
    const size_t from = cursor;
    size_t taken = 0;
    bool looping = false;
    while (done < frames) {
        looping = loopEnd > loopStart && cursor < loopEnd;
        // A song that ends inside the loop leaves silence up to the loop's end.
        const size_t available = looping && !open ? std::max(buffered, loopEnd) : buffered;
        const size_t limit = looping ? std::min(available, loopEnd) : available;
        if (cursor >= limit) break;
        const size_t n = std::min(frames - done, limit - cursor);
        if (cursor < buffered) {
            std::memcpy(out + done * ch, m_streamBuffer.data() + cursor * ch, std::min(n, buffered - cursor) * ch * sizeof(float));
        }
        addOver(n);
        cursor += n;
        done += n;
        taken += n;
        if (looping && cursor >= loopEnd) cursor = loopStart;
    }
    if (done < frames) {
        if (open) {
            // Underrun: the renderer is behind. Keep the cursor at the last sample played and
            // re-prime, so the audio pauses in sync instead of skipping ahead.
            m_primed.store(false, std::memory_order_release);
        } else {
            // Stream finished: the instrumental may still have its ending to play.
            const bool more = backing && std::any_of(m_backings.begin(), m_backings.end(), [&](const BackingSource& b) {
                return b.stereo && b.originFrame + static_cast<long long>(cursor) < static_cast<long long>(b.stereo->size() / 2);
            });
            if (more) {
                const size_t n = frames - done;
                addOver(n);
                cursor += n;
                taken += n;
            } else {
                m_playing.store(false, std::memory_order_release);
            }
        }
    }
    advance(from, from + taken, cursor);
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
    m_loopStart.store(0);
    m_loopEnd.store(0);
    m_blockEnd.store(0);
    m_blockTimeNs.store(0);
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

void AudioPlayer::beginStream(int sampleRate, int channels, const StreamSetup& setup) {
    m_playing.store(false, std::memory_order_release);
    m_sampleRate = sampleRate;
    m_channels = std::clamp(channels, 1, 2);
    const bool loop = setup.loopEnd > setup.loopStart;
    const size_t cursor = loop && setup.cursor >= setup.loopEnd ? setup.loopStart : setup.cursor;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_streamBuffer.clear();
        m_countInBeat = setup.countInBeat;
        m_countInTotal = m_countInLeft = setup.countInBeat * static_cast<size_t>(std::max(0, setup.countInBeats));
    }
    m_loopStart.store(loop ? setup.loopStart : 0);
    m_loopEnd.store(loop ? setup.loopEnd : 0);
    m_primeFrames = static_cast<size_t>(m_streamPrimeSec * sampleRate);
    m_primed.store(false, std::memory_order_release);
    m_streaming.store(true, std::memory_order_release);
    m_streamOpen.store(true, std::memory_order_release);
    m_blockTimeNs.store(0);
    m_blockStart.store(cursor);
    m_blockEnd.store(cursor);
    m_cursor.store(cursor, std::memory_order_release);
    m_playing.store(true, std::memory_order_release);
}

bool AudioPlayer::startStream(int sampleRate, int channels, const StreamSetup& setup) {
    if (!ensureDevice(sampleRate, channels)) return false;
    beginStream(sampleRate, channels, setup);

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
    m_loopStart.store(0);
    m_loopEnd.store(0);
    m_blockTimeNs.store(0);
    m_blockEnd.store(0);
    m_cursor.store(0, std::memory_order_release);
}

} // namespace utau::audio

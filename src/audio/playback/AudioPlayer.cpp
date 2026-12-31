// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/playback/AudioPlayer.hpp"
#include "audio/playback/BackingAudio.hpp"
#include "miniaudio/miniaudio.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace utau::audio {

struct AudioPlayer::Impl {
    ma_device device{};
    bool initialized = false;
    std::string openedDevice; ///< Device name the open device was created for ("" = default)
};

struct AudioPlayer::Layer {
    /// 16 bits a sample, scaled to the loudest of the block: a peak over 1 is kept, and a quiet
    /// passage loses nothing that could be heard.
    struct Block {
        static constexpr size_t kSize = 1022; ///< 2048 bytes with `step`: the system rounds sizes up
        float step = 0.0f;
        std::array<std::int16_t, kSize> samples;
    };
    static_assert(sizeof(Block) == 2048);
    std::shared_ptr<fx::EffectChain> chain;
    std::atomic<float> left{1.0f}, right{1.0f}; ///< Asked for
    float heardLeft = 1.0f, heardRight = 1.0f;  ///< On their way there
    std::vector<std::unique_ptr<Block>> voice;  ///< The full blocks, so that a long song is never copied; null: silence
    std::array<float, Block::kSize> last{};     ///< The block being filled
    size_t length = 0;                          ///< Of the voice so far
    std::array<float, 512> l{}, r{};

    static std::unique_ptr<Block> pack(const std::array<float, Block::kSize>& in) {
        float peak = 0.0f;
        for (float v : in) peak = std::max(peak, std::isfinite(v) ? std::abs(v) : 0.0f);
        if (peak < 1e-9f) return nullptr;
        auto block = std::make_unique<Block>();
        block->step = peak / 32767.0f;
        for (size_t i = 0; i < in.size(); ++i) {
            block->samples[i] = std::isfinite(in[i]) ? static_cast<std::int16_t>(std::lrint(in[i] / peak * 32767.0f)) : std::int16_t{0};
        }
        return block;
    }
    void append(std::span<const float> samples) {
        while (!samples.empty()) {
            const size_t at = length % Block::kSize;
            const size_t n = std::min(samples.size(), Block::kSize - at);
            std::copy_n(samples.begin(), n, last.begin() + static_cast<std::ptrdiff_t>(at));
            length += n;
            if (at + n == Block::kSize) voice.push_back(pack(last));
            samples = samples.subspan(n);
        }
    }
    void read(float* out, size_t frames, size_t from) const {
        for (size_t done = 0; done < frames;) {
            const size_t at = from + done;
            if (at >= length) return void(std::fill(out + done, out + frames, 0.0f));
            const size_t block = at / Block::kSize, first = at % Block::kSize;
            const size_t n = std::min({frames - done, length - at, Block::kSize - first});
            if (block == voice.size()) std::copy_n(last.data() + first, n, out + done);
            else if (const auto& b = voice[block]) for (size_t i = 0; i < n; ++i) out[done + i] = static_cast<float>(b->samples[first + i]) * b->step;
            else std::fill_n(out + done, n, 0.0f);
            done += n;
        }
    }
    size_t end(int sampleRate) const {
        if (length == 0) return 0;
        return length + (chain ? static_cast<size_t>(std::ceil(chain->tailSeconds() * sampleRate)) : 0);
    }
};

namespace {

/// The gain after `frames` more: a jump would click, so it takes about ten milliseconds.
float approach(float now, float wanted, size_t frames, int sampleRate) {
    const float part = static_cast<float>(frames) / (0.01f * static_cast<float>(sampleRate));
    return part >= 1.0f ? wanted : now + (wanted - now) * part;
}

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

void AudioPlayer::setStreamLayers(std::vector<LayerSource> layers) {
    std::vector<std::unique_ptr<Layer>> made;
    for (auto& source : layers) {
        auto layer = std::make_unique<Layer>();
        layer->left = layer->heardLeft = source.gains.left;
        layer->right = layer->heardRight = source.gains.right;
        if (source.chain && !source.chain->empty()) {
            layer->chain = std::move(source.chain);
            // Silence in its effects, unless an export has them: then they play dry until it is done.
            if (std::unique_lock own(layer->chain->renderMutex(), std::try_to_lock); own) layer->chain->reset();
        }
        made.push_back(std::move(layer));
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    m_layers.swap(made);
    m_layerFrames = 0;
}

void AudioPlayer::setLayerGains(size_t index, const fx::SideGains& gains) {
    if (index >= m_layers.size()) return;
    m_layers[index]->left.store(gains.left, std::memory_order_relaxed);
    m_layers[index]->right.store(gains.right, std::memory_order_relaxed);
}

void AudioPlayer::pushLayerSamples(size_t frames, const std::vector<std::span<const float>>& voices) {
    // A little at a time: the device waits for the lock, and a long rest or a whole layer can come at once.
    constexpr size_t kAtOnce = 1 << 14;
    for (size_t from = 0; from < frames; from += kAtOnce) {
        const size_t n = std::min(kAtOnce, frames - from);
        std::lock_guard<std::mutex> lock(m_mutex);
        for (size_t i = 0; i < m_layers.size() && i < voices.size(); ++i) {
            if (from < voices[i].size()) m_layers[i]->append(voices[i].subspan(from, std::min(n, voices[i].size() - from)));
        }
        m_layerFrames += n;
    }
}

size_t AudioPlayer::layersEnd() const {
    size_t end = m_layerFrames;
    for (const auto& layer : m_layers) end = std::max(end, layer->end(m_sampleRate));
    return end;
}

void AudioPlayer::mixLayers(float* out, size_t frames, size_t at) {
    const bool open = m_streamOpen.load(std::memory_order_acquire);
    for (const auto& layer : m_layers) {
        // One that has ended sounds until its tail does (a vinyl's hiss would go on forever).
        const bool ended = !open || layer->length < m_layerFrames;
        const size_t end = ended ? layer->end(m_sampleRate) : at + frames;
        const size_t count = end > at ? std::min(frames, end - at) : 0;
        const size_t block = layer->chain ? std::min<size_t>(layer->l.size(), static_cast<size_t>(layer->chain->maxBlock())) : layer->l.size();
        std::unique_lock<std::mutex> own;
        if (layer->chain) own = std::unique_lock(layer->chain->renderMutex(), std::try_to_lock);
        for (size_t done = 0; done < count;) {
            const size_t n = std::min(block, count - done);
            layer->read(layer->l.data(), n, at + done);
            std::copy_n(layer->l.data(), n, layer->r.data());
            if (own.owns_lock()) layer->chain->process(layer->l.data(), layer->r.data(), n);
            const float left = approach(layer->heardLeft, layer->left.load(std::memory_order_relaxed), n, m_sampleRate);
            const float right = approach(layer->heardRight, layer->right.load(std::memory_order_relaxed), n, m_sampleRate);
            const float stepLeft = (left - layer->heardLeft) / static_cast<float>(n), stepRight = (right - layer->heardRight) / static_cast<float>(n);
            for (size_t k = 0; k < n; ++k) {
                const float along = static_cast<float>(k + 1);
                if (std::isfinite(layer->l[k])) out[(done + k) * 2] += layer->l[k] * (layer->heardLeft + stepLeft * along);
                if (std::isfinite(layer->r[k])) out[(done + k) * 2 + 1] += layer->r[k] * (layer->heardRight + stepRight * along);
            }
            layer->heardLeft = left;
            layer->heardRight = right;
            done += n;
        }
    }
    for (size_t i = 0; i < frames * 2; ++i) out[i] = std::clamp(out[i], -0.98f, 0.98f); // as an export limits them
}

void AudioPlayer::mixWithEffects(const BackingSource& b, float* out, size_t frames, long long first, float to) {
    if (!b.stereo || (b.heard <= 0.0f && to <= 0.0f)) return;
    std::unique_lock own(b.chain->renderMutex(), std::try_to_lock); // an export may have it
    if (!own.owns_lock()) return;
    const size_t block = std::min(m_fxLeft.size(), static_cast<size_t>(std::max(1, b.chain->maxBlock())));
    const float step = (to - b.heard) / static_cast<float>(frames);
    for (size_t done = 0; done < frames;) {
        const size_t n = std::min(block, frames - done);
        // Past either end of the file this is silence, which lets the effects ring out.
        std::fill_n(m_fxStereo.begin(), n * 2, 0.0f);
        mixBacking(m_fxStereo.data(), n, *b.stereo, first + static_cast<long long>(done), 1.0f);
        for (size_t i = 0; i < n; ++i) {
            m_fxLeft[i] = m_fxStereo[i * 2];
            m_fxRight[i] = m_fxStereo[i * 2 + 1];
        }
        b.chain->process(m_fxLeft.data(), m_fxRight.data(), n);
        for (size_t i = 0; i < n; ++i) {
            const float gain = b.heard + step * static_cast<float>(done + i + 1);
            if (std::isfinite(m_fxLeft[i])) out[(done + i) * 2] += m_fxLeft[i] * gain;
            if (std::isfinite(m_fxRight[i])) out[(done + i) * 2 + 1] += m_fxRight[i] * gain;
        }
        done += n;
    }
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
    const bool layered = !m_layers.empty() && ch == 2;
    const size_t buffered = !layered ? m_streamBuffer.size() / ch : open ? m_layerFrames : layersEnd();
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
            for (auto& b : m_backings) {
                const float next = approach(b.heard, b.gain, count, m_sampleRate);
                const long long first = b.originFrame + static_cast<long long>(cursor);
                if (b.chain) mixWithEffects(b, out + done * ch, count, first, next);
                else if (b.stereo) mixBacking(out + done * ch, count, *b.stereo, first, b.heard, next);
                b.heard = next;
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
        if (layered) {
            mixLayers(out + done * ch, n, cursor);
        } else if (cursor < buffered) {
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
                const long long tail = b.chain ? std::llround(b.chain->tailSeconds() * m_sampleRate) : 0;
                return b.stereo && b.gain > 0.0f && b.originFrame + static_cast<long long>(cursor) < static_cast<long long>(b.stereo->size() / 2) + tail;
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
    setStreamLayers({});
    m_sampleRate = sampleRate;
    m_channels = std::clamp(channels, 1, 2);
    const bool loop = setup.loopEnd > setup.loopStart;
    const size_t cursor = loop && setup.cursor >= setup.loopEnd ? setup.loopStart : setup.cursor;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_streamBuffer.clear();
        for (const BackingSource& b : m_backings) {
            if (!b.chain) continue;
            std::lock_guard own(b.chain->renderMutex());
            b.chain->reset();
        }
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
    for (BackingSource& b : sources) {
        if (b.chain && b.chain->empty()) b.chain = nullptr;
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    for (const BackingSource& b : sources) { // room for the effects, made here and not by the device
        const size_t block = b.chain ? static_cast<size_t>(std::max(1, b.chain->maxBlock())) : 0;
        if (block > m_fxLeft.size()) {
            m_fxLeft.resize(block);
            m_fxRight.resize(block);
            m_fxStereo.resize(block * 2);
        }
    }
    for (BackingSource& b : sources) { // one that is playing goes on from the gain it has
        const auto now = std::find_if(m_backings.begin(), m_backings.end(), [&](const BackingSource& old) { return old.stereo == b.stereo; });
        b.heard = now != m_backings.end() && m_playing.load() ? now->heard : b.gain;
    }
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
    setStreamLayers({}); // the device lets go of the effects before their owner changes them
    m_loopStart.store(0);
    m_loopEnd.store(0);
    m_blockTimeNs.store(0);
    m_blockEnd.store(0);
    m_cursor.store(0, std::memory_order_release);
}

} // namespace utau::audio

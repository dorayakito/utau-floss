// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "audio/fx/EffectChain.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <vector>

namespace utau::audio {

/// How a stream is played. Positions are frames of the stream.
struct StreamSetup {
    size_t cursor = 0;                   ///< Where it starts
    size_t loopStart = 0, loopEnd = 0;   ///< Repeats this stretch; none when loopEnd <= loopStart
    size_t countInBeat = 0;              ///< Frames of a beat of the count-in before it starts
    int countInBeats = 0;
};

/// Low-latency Linux audio playback device using miniaudio (PulseAudio/PipeWire/ALSA).
class AudioPlayer {
public:
    AudioPlayer();
    ~AudioPlayer();

    AudioPlayer(const AudioPlayer&) = delete;
    AudioPlayer& operator=(const AudioPlayer&) = delete;

    /// Names of the playback devices the audio backends report.
    static std::vector<std::string> outputDevices();
    /// Output device to open on the next start. Empty = system default. Takes effect when the device is next opened.
    void setOutputDevice(const std::string& name) { m_deviceName = name; }
    /// Rendered audio required before streaming playback starts (see kDefaultStreamPrimeSec).
    void setStreamPrimeSec(double sec) { m_streamPrimeSec = sec; }

    /// Opens the output device ahead of time, so that the first play does not wait for the audio system.
    bool prepareDevice(int sampleRate, int channels) { return ensureDevice(sampleRate, channels); }

    /// An instrumental that plays along with the stream: its frame `originFrame` sounds with frame 0 of the
    /// stream (negative: it starts later), at a linear `gain`. Interleaved stereo at the device rate.
    struct BackingSource {
        std::shared_ptr<const std::vector<float>> stereo;
        long long originFrame = 0;
        float gain = 1.0f; ///< 0: silent, and it does not keep the playback going
        float heard = -1.0f; ///< The gain on its way to `gain`; the player's own
        std::shared_ptr<fx::EffectChain> chain; ///< Its effects, before the gain (null: none)
    };
    /// The instrumentals to mix in (empty: none). They keep playing after the stream's own audio ends,
    /// until the last of them ends too.
    void setBackings(std::vector<BackingSource> sources);

    /// A layer of the song, mixed as it is heard: its voice comes through pushLayerSamples, goes
    /// through `chain` (may be null) and then takes its gains.
    struct LayerSource {
        std::shared_ptr<fx::EffectChain> chain;
        fx::SideGains gains;
    };
    /// Makes the stream just started one of layers. Stereo only; before the first samples.
    void setStreamLayers(std::vector<LayerSource> layers);
    /// The volume and pan of layer `index`, heard within a few milliseconds. From the thread that starts and stops.
    void setLayerGains(size_t index, const fx::SideGains& gains);
    /// The next `frames` of each layer; a voice that is shorter has ended.
    void pushLayerSamples(size_t frames, const std::vector<std::span<const float>>& voices);

    using StreamSetup = audio::StreamSetup;
    /// A tick of the metronome.
    struct Click {
        size_t frame = 0;
        bool accent = false; ///< The first beat of a bar
    };
    /// The ticks mixed into the stream, sorted by frame (empty: none). May change while it plays.
    void setClicks(std::vector<Click> clicks);

    bool playBuffer(std::vector<float> samples, int sampleRate, int channels = 1);
    bool startStream(int sampleRate, int channels = 1, const StreamSetup& setup = {});
    /// The state of a new stream without the device: startStream uses it, and so do the tests.
    void beginStream(int sampleRate, int channels, const StreamSetup& setup);
    /// The next `frames` of the stream, as the device takes them.
    void readStream(float* out, size_t frames);
    void pushStreamSamples(const std::vector<float>& samples);
    void finishStream();
    void stop();
    /// Fades out what playBuffer plays, over `ms`, and stops it there: no click when a held note is let go.
    void fadeOutBuffer(double ms);

    bool isPlaying() const { return m_playing.load(std::memory_order_acquire); }
    /// Frame being played now. The device takes audio in blocks; between two of them this moves on
    /// with the clock, so that the playhead does not advance in steps.
    double currentFrame() const;
    int sampleRate() const { return m_sampleRate; }
    int channels() const { return m_channels; }

private:
    bool ensureDevice(int sampleRate, int channels);
    /// The device took the frames from..to (counted on through a loop); `next` is read next.
    void advance(size_t from, size_t to, size_t next);
    void addClicks(float* out, size_t frames, size_t at, size_t ch) const;
    /// Adds an instrumental that has effects, its gain going from `heard` to `to`. m_mutex is held.
    void mixWithEffects(const BackingSource& b, float* out, size_t frames, long long first, float to);
    std::vector<float> m_fxLeft, m_fxRight, m_fxStereo; ///< For mixWithEffects

    struct Layer;
    /// Frames of the stream from `at`, all layers together. m_mutex is held.
    void mixLayers(float* out, size_t frames, size_t at);
    /// Where the last layer falls silent, effect tails included.
    size_t layersEnd() const;

    struct Impl;
    std::unique_ptr<Impl> m_impl;

    std::mutex m_mutex;
    std::shared_ptr<const std::vector<float>> m_buffer;
    std::vector<float> m_streamBuffer;
    std::vector<std::unique_ptr<Layer>> m_layers; ///< Replaced with m_mutex held, by the thread that starts and stops
    size_t m_layerFrames = 0;              ///< Rendered of the layers so far. Guarded by m_mutex
    std::vector<BackingSource> m_backings; ///< Guarded by m_mutex
    std::vector<Click> m_clicks;           ///< Guarded by m_mutex
    std::atomic<size_t> m_cursor{0};
    std::atomic<size_t> m_blockEnd{0};
    std::atomic<size_t> m_loopStart{0}, m_loopEnd{0};
    size_t m_countInBeat = 0, m_countInLeft = 0, m_countInTotal = 0; ///< Guarded by m_mutex
    std::atomic<int> m_fadeTotal{0};
    std::atomic<int> m_fadeLeft{-1}; ///< Frames until a fadeOutBuffer ends; -1: none
    std::atomic<size_t> m_blockStart{0};    ///< Last block given to the device, and when
    std::atomic<int64_t> m_blockTimeNs{0};  ///< 0 while the block is being written
    std::atomic<bool> m_playing{false};
    std::atomic<bool> m_streaming{false};
    std::atomic<bool> m_streamOpen{false};
    /// Streaming holds silence and does not advance the cursor until `m_primeFrames` are
    /// rendered, and again after each underrun, so the audio never loses its timing.
    static constexpr double kDefaultStreamPrimeSec = 1.5;
    double m_streamPrimeSec = kDefaultStreamPrimeSec;
    std::string m_deviceName;
    std::atomic<bool> m_primed{false};
    size_t m_primeFrames = 0;
    int m_sampleRate = 44100;
    int m_channels = 1;

    friend void audioCallback(void*, void*, const void*, unsigned int);
};

} // namespace utau::audio

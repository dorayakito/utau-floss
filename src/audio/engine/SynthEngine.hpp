// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "audio/engine/NoteRenderQueue.hpp"
#include "audio/engine/VoicebankCache.hpp"
#include "audio/engine/Wavtool.hpp"
#include "audio/fx/EffectChain.hpp"
#include "core/model/Models.hpp"
#include "core/model/PitchCurve.hpp"

#include <algorithm>
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <vector>

namespace utau::audio {

/// Thread-safe render progress, polled by the UI while a render thread runs.
struct RenderProgress {
    std::atomic<int> done{0};
    std::atomic<int> total{0};

    void reset() {
        done.store(0, std::memory_order_relaxed);
        total.store(0, std::memory_order_relaxed);
        setCurrentAlias("");
    }
    /// Alias (oto alias, or the lyric) of the note being resampled, for the UI.
    void setCurrentAlias(const std::string& alias) {
        std::lock_guard<std::mutex> lock(m_aliasMutex);
        m_currentAlias = alias;
    }
    std::string currentAlias() const {
        std::lock_guard<std::mutex> lock(m_aliasMutex);
        return m_currentAlias;
    }
    mutable std::mutex m_aliasMutex;
    std::string m_currentAlias;
    /// 0..1, or -1 when nothing is being tracked.
    double fraction() const {
        const int t = total.load(std::memory_order_relaxed);
        if (t <= 0) return -1.0;
        return std::clamp(static_cast<double>(done.load(std::memory_order_relaxed)) / t, 0.0, 1.0);
    }
};

/// Vowels and consonants of one item (NoteTiming) as they sound, in project seconds.
struct PhonemeSpan {
    core::PhonemeKind kind = core::PhonemeKind::Vowel;
    std::string label;
    bool lead = false; ///< Tail of the previous note's vowel
    double startSec = 0.0, endSec = 0.0;
};

/// A movable end of a sound. Its length is |timeSec - edgeSec|; `edgeSec` stays where it is.
struct PhonemeHandle {
    core::PhonemeKind kind = core::PhonemeKind::Vowel;
    double timeSec = 0.0, edgeSec = 0.0;
    double naturalMs = 0.0; ///< Length between the two at 100%
    int part = 0;           ///< Which of the note's samples (core::Note::partStretch)
};

/// Where a note really sounds once preutterance and overlap are resolved (project seconds).
struct NoteTiming {
    int noteId = 0;
    double nominalStartSec = 0.0; ///< Grid position of the note
    double actualStartSec = 0.0;  ///< Audio start (nominal - preutterance)
    double actualEndSec = 0.0;    ///< Audio end (extends into the next note's crossfade)
    double preutterSec = 0.0;
    double crossfadeInSec = 0.0;  ///< Crossfade with the previous note (0 = none)
    int prevNoteId = -1;          ///< Note it crossfades from (-1 = none)
    bool explicitOverlap = false; ///< Crossfade length set by the user (VoiceOverlap)
    double overlapSec = 0.0;      ///< Overlap asked for, whether or not there is a note to fade from
    double stretchedLeadMs = 0.0; ///< Part of preutterSec that comes from stretching the sounds
    double stpExtraMs = 0.0;      ///< Head of the sample skipped because the preutterance did not fit
    bool sampled = false;         ///< Sung from a voicebank sample (not the built-in vowel)
    std::string alias;            ///< oto.ini entry used. A note with a VC transition has two timings
    std::string wavFile;          ///< Sample of that entry
    bool ending = false;          ///< After the note's main sample: a final sound, or another syllable (phonemizer formulas)
    int part = 0;                 ///< Which of the note's samples (Note::partStretch); before the main one: a VC transition
    std::vector<int> tiedNoteIds; ///< "+" notes that hold this one
    std::vector<core::EnvelopePoint> envelope; ///< Volume as it is heard, crossfades included. From actualStartSec
    std::vector<PhonemeSpan> phonemes;   ///< Only when asked for
    std::vector<PhonemeHandle> handles;  ///< Only when asked for
};

struct RenderResult {
    int sampleRate = 44100;
    int channels = 1;
    std::vector<float> samples;
};

/// Offline/pre-buffer UTAU synthesizer with proportional timing scaling,
/// pluggable IResampler (Tainah / TD-PSOLA / External), IWavtool, and note-level render cache.
class SynthEngine {
public:
    static constexpr int kDefaultSampleRate = 44100;

    SynthEngine();

    void setResampler(std::shared_ptr<IResampler> resampler);
    std::string resamplerName() const;

    void setWavtool(std::shared_ptr<IWavtool> wavtool);
    std::string wavtoolName() const;

    void setF0Method(int method) { m_f0Method = (method == 1) ? 1 : 2; }
    int f0Method() const { return m_f0Method; }

    /// PSOLA stretch ceiling passed to every note request (0 = no limit). See ResampleRequest::maxStretch.
    void setMaxPsolaStretch(double stretch) { m_maxPsolaStretch = stretch > 0.0 ? stretch : 0.0; }
    double maxPsolaStretch() const { return m_maxPsolaStretch; }
    /// Automatic crossfades follow the overlap of the oto.ini. Above 0, shorter ones are lengthened
    /// up to this many milliseconds.
    void setMinCrossfadeMs(double ms) { m_minCrossfadeSec = std::max(0.0, ms) / 1000.0; }
    double minCrossfadeMs() const { return m_minCrossfadeSec * 1000.0; }
    /// OPT applied while scheduling: each crossfade without a length of its own set on the note gets
    /// one in proportion to its two notes. The notes are not changed, so it follows every edit.
    void setOptimizeCrossfades(bool on) { m_optimizeCrossfades = on; }
    bool optimizeCrossfades() const { return m_optimizeCrossfades; }

    /// Byte budget of the rendered-note cache (least recently used notes are evicted first).
    void setNoteCacheLimitMb(int mb) { m_noteCache.setLimit(size_t(std::max(16, mb)) * 1024 * 1024); }

    void clearCache();
    /// Approximate memory held by the rendered-note cache, in bytes.
    size_t cacheMemoryBytes() const;

    /// The voicebank a layer sings with (core::Track::voiceDir), for projects whose layers use different
    /// singers. Empty: every layer uses the cache given.
    using CacheForTrack = std::function<VoicebankCache&(const core::Track&)>;

    /// Renders an entire project (or from `startTick` onward) into a mono/stereo float buffer.
    /// `cancel`, when set to true, makes the render stop early: the result is then incomplete.
    RenderResult renderProject(const core::Project& project, VoicebankCache& cache,
                               int startTick = 0, RenderProgress* progress = nullptr,
                               const std::atomic<bool>* cancel = nullptr, const CacheForTrack& cacheFor = {},
                               const fx::EffectsForTrack& effectsFor = {}) const;

    /// Progressively renders a project in chunks for low-latency streaming playback.
    /// Returns false if cancelled before completion.
    bool renderProjectStreaming(
        const core::Project& project, VoicebankCache& cache, int startTick,
        const std::atomic<bool>& cancelFlag,
        const std::function<void(std::vector<float>&& stereoSamples)>& onChunk,
        RenderProgress* progress = nullptr, const CacheForTrack& cacheFor = {},
        const fx::EffectsForTrack& effectsFor = {}) const;

    /// The layers that are heard: not muted, soloed when some layer is, with notes.
    static std::vector<const core::Track*> audibleTracks(const core::Project& project);

    /// The voices of the next frames, one per layer of audibleTracks(), before effects, volume and pan.
    /// One that is shorter than `frames` has ended.
    using LayerSink = std::function<void(size_t frames, const std::vector<std::span<const float>>& voices)>;
    /// renderProjectStreaming for a player that mixes the layers itself, so that their controls are
    /// heard at once.
    bool renderLayersStreaming(const core::Project& project, VoicebankCache& cache, int startTick,
                               const std::atomic<bool>& cancelFlag, const LayerSink& onFrames,
                               RenderProgress* progress = nullptr, const CacheForTrack& cacheFor = {}) const;

    /// Resolved timing of every audible note of a track, using exactly the same rules as
    /// rendering. Used by the UI to draw crossfades. `withPhonemes` also locates the vowels and
    /// consonants, which analyzes each sample the first time.
    std::vector<NoteTiming> computeNoteTimings(const core::Project& project,
                                               const std::vector<core::Note>& trackNotes,
                                               VoicebankCache& cache, bool withPhonemes = false,
                                               bool optimized = true) const;

    /// Renders a short preview of a single note for interactive Piano Roll auditioning. It lasts the
    /// note's length, between `minDurationMs` and `maxDurationMs`.
    RenderResult renderNotePreview(const core::Note& note, const core::Project& project,
                                   VoicebankCache& cache, double maxDurationMs = 280.0, double minDurationMs = 0.0,
                                   const std::atomic<bool>* cancel = nullptr) const;

    /// Renders a single oto.ini slice for auditioning in the Oto Editor.
    /// `resampler` null: Tainah. `frq` null: computed from the recording.
    RenderResult renderOtoPreview(const core::OtoEntry& oto, const core::WavData& wav,
                                  int targetNoteNum = 60, double durationMs = 650.0,
                                  const IResampler* resampler = nullptr,
                                  std::shared_ptr<const core::FrqData> frq = nullptr, const std::string& wavPath = {},
                                  const std::atomic<bool>* cancel = nullptr) const;
    std::shared_ptr<IResampler> resampler() const { return m_resampler; }

private:
    /// Renders the tracks side by side. `onVoices` hears of each stretch that is ready in all of them:
    /// everything rendered of each so far, whether it has ended, and up to where all are ready.
    struct Voice {
        std::span<const float> audio;
        bool done = false;
    };
    bool streamTracks(const core::Project& project, VoicebankCache& cache, int startTick, const std::vector<const core::Track*>& tracks,
                      const std::atomic<bool>& cancelFlag, const std::function<void(const std::vector<Voice>&, size_t safe, bool finished)>& onVoices,
                      RenderProgress* progress, const CacheForTrack& cacheFor) const;
    RenderResult renderMix(const core::Project& project, VoicebankCache& cache, int startTick,
                           const std::vector<const core::Track*>& tracks, RenderProgress* progress,
                           const std::atomic<bool>* cancel, const CacheForTrack& cacheFor,
                           const fx::EffectsForTrack& effectsFor) const;
    /// The notes as they are scheduled with optimizeCrossfades() on.
    std::vector<core::Note> withOptimizedCrossfades(const core::Project& project, std::vector<core::Note> notes,
                                                    VoicebankCache& cache) const;
    RenderResult renderTrack(
        const core::Project& project, const std::vector<core::Note>& trackNotes,
        const std::string& trackFlags, VoicebankCache& cache, int startTick,
        const std::atomic<bool>* cancelFlag = nullptr,
        const std::function<void(size_t safeFrames, const std::vector<float>& monoBuf)>* onSafeFrames = nullptr,
        RenderProgress* progress = nullptr) const;

    std::shared_ptr<IResampler> m_resampler;
    std::shared_ptr<IWavtool> m_wavtool;
    // Set from the interface, read by the render threads.
    std::atomic<int> m_f0Method{2};
    std::atomic<double> m_maxPsolaStretch{1.5};
    std::atomic<double> m_minCrossfadeSec{0.0};
    std::atomic<bool> m_optimizeCrossfades{false}; // the program turns it on from its settings

    mutable detail::NoteCache m_noteCache;
};

} // namespace utau::audio

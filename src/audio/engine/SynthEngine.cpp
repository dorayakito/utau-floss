// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/engine/CrossfadeTools.hpp"
#include "audio/engine/DspUtils.hpp"
#include "audio/engine/SynthEngine.hpp"
#include "audio/engine/SynthInternal.hpp"
#include "core/model/Vibrato.hpp"
#include "core/lyrics/JapanesePhonemizer.hpp"
#include "core/model/PitchCurve.hpp"

#include <algorithm>
#include <limits>
#include <array>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <span>
#include <thread>
#include <unordered_set>

namespace utau::audio {

using namespace detail;

namespace {

void applyEdgeFades(std::vector<float>& samples, int sampleRate, double fadeMs = 3.0) {
    if (samples.size() <= 64 || sampleRate <= 0) return;
    const size_t fadeSamples = std::min(
        samples.size() / 4,
        static_cast<size_t>(std::max<int64_t>(1, std::llround((fadeMs / 1000.0) * sampleRate))));
    for (size_t i = 0; i < fadeSamples; ++i) {
        const float g = static_cast<float>(i) / static_cast<float>(fadeSamples);
        samples[i] *= g;
        samples[samples.size() - 1 - i] *= g;
    }
}

// Most tracks are already ordered. Retain rests and all neighbors for portamento.
const std::vector<core::Note>& orderedNotes(const std::vector<core::Note>& notes, std::vector<core::Note>& copy) {
    const auto byTime = [](const auto& a, const auto& b) { return a.startTick < b.startTick; };
    if (std::is_sorted(notes.begin(), notes.end(), byTime)) return notes;
    copy = notes;
    std::stable_sort(copy.begin(), copy.end(), byTime);
    return copy;
}

/// The note whose sound the item `k` is. A sample a phonemizer adds after the main one of a note held
/// by "+" sounds in one of those: it takes that note's flags, intensity and curves.
size_t soundingNote(const std::vector<ScheduledNote>& sched, size_t k) {
    const ScheduledNote& s = sched[k];
    if (!s.tied.empty()) return s.origIdx; // handles its "+" notes itself
    for (size_t j = k; j-- > 0 && sched[j].origIdx == s.origIdx;) {
        for (size_t t = sched[j].tied.size(); t-- > 0;) {
            if (sched[j].tied[t].nominalStartSec <= s.nominalStartSec + 1e-6) return sched[j].tied[t].origIdx;
        }
    }
    return s.origIdx;
}

/// Automation curve of an item, on its first note's timeline: that note's own curve, or, when "+"
/// notes extend it with other values, all of them in sequence with short ramps in between.
std::vector<core::ValuePoint> itemCurve(const std::vector<core::Note>& sorted, const ScheduledNote& s, size_t noteIdx,
                                        double noteStartSec, std::vector<core::ValuePoint> core::Note::*curve,
                                        int core::Note::*value) {
    const core::Note& head = sorted[noteIdx];
    const bool uniform = std::all_of(s.tied.begin(), s.tied.end(), [&](const TiedPart& t) {
        return (head.*curve).empty() && (sorted[t.origIdx].*curve).empty() && sorted[t.origIdx].*value == head.*value;
    });
    if (uniform) return head.*curve;

    constexpr double kHalfRampMs = 10.0;
    std::vector<core::ValuePoint> out;
    for (size_t j = 0; j <= s.tied.size(); ++j) {
        const core::Note& n = j == 0 ? head : sorted[s.tied[j - 1].origIdx];
        const double begin = j == 0 ? 0.0 : (s.tied[j - 1].nominalStartSec - noteStartSec) * 1000.0;
        const double end = j < s.tied.size() ? (s.tied[j].nominalStartSec - noteStartSec) * 1000.0 : (s.nominalEndSec - noteStartSec) * 1000.0;
        const double ramp = std::clamp((end - begin) / 4.0, 0.0, kHalfRampMs);
        const double lo = begin + (j > 0 ? ramp : 0.0);
        const double hi = std::max(lo, end - (j < s.tied.size() ? ramp : 0.0));
        const auto& pts = n.*curve;
        out.push_back({lo, pts.empty() ? static_cast<double>(n.*value) : pts.front().value});
        for (const auto& pt : pts) out.push_back({std::clamp(begin + pt.offsetMs, lo, hi), pt.value});
        out.push_back({hi, pts.empty() ? static_cast<double>(n.*value) : pts.back().value});
    }
    return out;
}

/// The same for a curve that stands for a flag: where a note has no curve, the flag's value.
std::vector<core::ValuePoint> itemFlagCurve(const std::vector<core::Note>& sorted, const ScheduledNote& s, size_t noteIdx,
                                            double noteStartSec, std::vector<core::ValuePoint> core::Note::*curve,
                                            char flag, const std::string& trackFlags) {
    const core::Note& head = sorted[noteIdx];
    const auto valueOf = [&](const core::Note& n) { return core::getFlagValue(trackFlags + n.flags, flag, 0.0); };
    const bool any = !(head.*curve).empty() || std::any_of(s.tied.begin(), s.tied.end(), [&](const TiedPart& t) {
        return !(sorted[t.origIdx].*curve).empty();
    });
    if (!any) return {}; // the flag alone, as before
    if (s.tied.empty()) return head.*curve;
    constexpr double kHalfRampMs = 10.0;
    std::vector<core::ValuePoint> out;
    for (size_t j = 0; j <= s.tied.size(); ++j) {
        const core::Note& n = j == 0 ? head : sorted[s.tied[j - 1].origIdx];
        const double begin = j == 0 ? 0.0 : (s.tied[j - 1].nominalStartSec - noteStartSec) * 1000.0;
        const double end = j < s.tied.size() ? (s.tied[j].nominalStartSec - noteStartSec) * 1000.0 : (s.nominalEndSec - noteStartSec) * 1000.0;
        const double ramp = std::clamp((end - begin) / 4.0, 0.0, kHalfRampMs);
        const double lo = begin + (j > 0 ? ramp : 0.0);
        const double hi = std::max(lo, end - (j < s.tied.size() ? ramp : 0.0));
        const auto& pts = n.*curve;
        out.push_back({lo, pts.empty() ? valueOf(n) : pts.front().value});
        for (const auto& pt : pts) out.push_back({std::clamp(begin + pt.offsetMs, lo, hi), pt.value});
        out.push_back({hi, pts.empty() ? valueOf(n) : pts.back().value});
    }
    return out;
}

/// A point of an envelope: milliseconds from the start and the level in percent.
struct Level { double ms = 0.0, value = 0.0; };

/// The five free points of an envelope, `length` long, as the struct keeps them.
core::Envelope envelopeOf(const std::array<Level, 5>& p, double length) {
    core::Envelope e;
    e.p1 = p[0].ms;            e.v1 = p[0].value;
    e.p2 = p[1].ms - p[0].ms;  e.v2 = p[1].value;
    e.p5 = p[2].ms - p[1].ms;  e.v5 = p[2].value;
    e.p3 = p[4].ms - p[3].ms;  e.v3 = p[3].value;
    e.p4 = length - p[4].ms;   e.v4 = p[4].value;
    return e;
}

/// The stretch `from`..`from + length` of a note's envelope, `noteLength` long, for one of the samples
/// that sing the note. A side that joins another sample of the note gets the crossfade there; an outer
/// side keeps what the note's envelope does.
core::Envelope sliceEnvelope(const core::Envelope& note, double noteLength, double from, double length,
                             bool joinsBefore, double fadeIn, bool joinsAfter, double fadeOut) {
    const auto drawn = core::envelopePoints(note, noteLength);
    std::vector<Level> line; // in order: in a short note the points of an envelope cross
    double last = 0.0;
    for (const auto& pt : drawn) {
        last = std::clamp(pt.timeMs, last, std::max(last, noteLength));
        line.push_back({last, pt.value * 100.0});
    }
    const auto at = [&line](double ms) {
        for (size_t i = 0; i + 1 < line.size(); ++i) {
            const Level& a = line[i];
            const Level& b = line[i + 1];
            if (ms <= b.ms && b.ms > a.ms) return a.value + (b.value - a.value) * std::clamp((ms - a.ms) / (b.ms - a.ms), 0.0, 1.0);
        }
        return line[line.size() - 2].value;
    };
    const double in = joinsBefore ? std::clamp(fadeIn, 0.0, length) : 0.0;
    const double out = joinsAfter ? std::clamp(length - fadeOut, in, length) : length;
    std::vector<Level> points;
    if (joinsBefore) points = {{0.0, 0.0}, {in, at(from + in)}};
    // Where the note's envelope turns, within this sample (its own two ends are the silence).
    for (size_t i = 1; i + 1 < line.size(); ++i) {
        const double ms = line[i].ms - from;
        if (ms >= (joinsBefore ? in : 0.0) && ms <= out) points.push_back({ms, line[i].value});
    }
    if (joinsAfter) {
        points.push_back({out, at(from + out)});
        points.push_back({length, 0.0});
    }
    // Five points: the ones that bend the line least go, or the longest stretch is split.
    const size_t head = joinsBefore ? 2 : 0, tail = joinsAfter ? 2 : 0;
    while (points.size() > 5) {
        size_t drop = head;
        double least = std::numeric_limits<double>::max();
        for (size_t i = head; i + tail < points.size(); ++i) {
            const Level before = i > 0 ? points[i - 1] : Level{0.0, 0.0};
            const Level after = i + 1 < points.size() ? points[i + 1] : Level{length, 0.0};
            const double span = after.ms - before.ms;
            const double straight = span > 0 ? before.value + (after.value - before.value) * (points[i].ms - before.ms) / span : before.value;
            if (std::abs(points[i].value - straight) < least) { least = std::abs(points[i].value - straight); drop = i; }
        }
        points.erase(points.begin() + static_cast<std::ptrdiff_t>(drop));
    }
    while (points.size() < 5) {
        size_t widest = 0;
        double width = -1.0;
        for (size_t i = 0; i + 1 < points.size(); ++i) {
            if (points[i + 1].ms - points[i].ms > width) { width = points[i + 1].ms - points[i].ms; widest = i; }
        }
        if (points.size() < 2) points.push_back(points.empty() ? Level{length, at(from + length)} : points.back());
        else {
            points.insert(points.begin() + static_cast<std::ptrdiff_t>(widest + 1),
                          {0.5 * (points[widest].ms + points[widest + 1].ms), 0.5 * (points[widest].value + points[widest + 1].value)});
        }
    }
    return envelopeOf({points[0], points[1], points[2], points[3], points[4]}, length);
}

/// Envelope of the item `k`: the attack of its first note and the release of its last one. A note sung
/// by several samples (a lead consonant, a release) has one envelope over all of them.
core::Envelope itemEnvelope(const std::vector<core::Note>& sorted, const std::vector<ScheduledNote>& sched, size_t k) {
    const ScheduledNote& s = sched[k];
    const double nextOverlapSec = k + 1 < sched.size() ? sched[k + 1].effOverlapSec : 0.0;
    size_t first = k, last = k;
    while (first > 0 && sched[first].joinsPrevious && sched[first - 1].origIdx == s.origIdx) --first;
    while (last + 1 < sched.size() && sched[last].joinsNext && sched[last + 1].origIdx == s.origIdx) ++last;

    core::Envelope env = sorted[s.origIdx].envelope;
    const std::vector<TiedPart>& tied = sched[last].tied.empty() ? s.tied : sched[last].tied;
    if (!tied.empty()) {
        const core::Envelope& end = sorted[tied.back().origIdx].envelope;
        env.p3 = end.p3;
        env.v3 = end.v3;
        env.p4 = end.p4;
        env.v4 = end.v4;
    }
    if (first != last) {
        const double start = sched[first].actualStartSec;
        const double noteMs = (sched[last].actualEndSec - start) * 1000.0;
        const double from = (s.actualStartSec - start) * 1000.0;
        const double length = (s.actualEndSec - s.actualStartSec) * 1000.0;
        // The note's own ends may still join the notes around it.
        core::Envelope whole = env;
        if (sched[first].joinsPrevious) {
            whole.p1 = whole.v1 = 0.0;
            whole.p2 = sched[first].effOverlapSec * 1000.0;
        }
        if (sched[last].joinsNext) {
            whole.p4 = whole.v4 = 0.0;
            whole.p3 = last + 1 < sched.size() ? sched[last + 1].effOverlapSec * 1000.0 : 0.0;
        }
        return sliceEnvelope(whole, noteMs, from, length, k != first, s.effOverlapSec * 1000.0,
                             k != last || s.joinsNext, nextOverlapSec * 1000.0);
    }
    // Between the samples of one note the crossfade is the whole envelope: the note's own attack
    // and release are for its outer ends.
    if (s.joinsPrevious) {
        env.p1 = env.v1 = 0.0;
        env.p2 = s.effOverlapSec * 1000.0;
    }
    if (s.joinsNext) {
        env.p4 = env.v4 = 0.0;
        env.p3 = nextOverlapSec * 1000.0;
    }
    return env;
}

/// The envelope with the crossfades in it. The built-in wavtool lets them replace an ordinary attack
/// and release (see smoothEnvelope() in Wavtool.cpp); the others only use what is drawn.
std::vector<core::EnvelopePoint> audibleEnvelope(core::Envelope env, double lengthMs, double fadeInMs, double fadeOutMs) {
    if (fadeInMs > 0.0 && env.p1 + env.p2 <= fadeInMs + 1.0) {
        env.p1 = env.v1 = 0.0;
        env.p2 = fadeInMs;
    }
    const bool plainRelease = (env.p4 == 0.0 && env.v4 == 0.0) || (env.p3 == 0.0 && env.v4 == env.v3);
    if (fadeOutMs > 0.0 && plainRelease) {
        env.p4 = env.v4 = 0.0;
        env.p3 = fadeOutMs;
    }
    const auto points = core::envelopePoints(env, lengthMs);
    std::vector<core::EnvelopePoint> out(points.begin(), points.end());
    double from = 0.0;
    for (auto& pt : out) from = pt.timeMs = std::clamp(pt.timeMs, from, std::max(from, lengthMs)); // in a short note they cross
    return out;
}

} // namespace

SynthEngine::SynthEngine()
    : m_resampler(std::make_shared<TainahResampler>()),
      m_wavtool(std::make_shared<BuiltinWavtool>()) {}

void SynthEngine::setResampler(std::shared_ptr<IResampler> resampler) {
    m_resampler = resampler ? std::move(resampler) : std::make_shared<TainahResampler>();
    clearCache();
}

std::string SynthEngine::resamplerName() const {
    return m_resampler ? m_resampler->name() : "None";
}

void SynthEngine::setWavtool(std::shared_ptr<IWavtool> wavtool) {
    m_wavtool = wavtool ? std::move(wavtool) : std::make_shared<BuiltinWavtool>();
}

std::string SynthEngine::wavtoolName() const {
    return m_wavtool ? m_wavtool->name() : "None";
}

void SynthEngine::clearCache() {
    m_noteCache.clear();
}

size_t SynthEngine::cacheMemoryBytes() const {
    return m_noteCache.bytes();
}

namespace {

/// Notes the resampler will process for these tracks (rests excluded, notes ending before
/// `startTick` skipped). Precomputed so multitrack progress never moves backwards.
int countRenderableNotes(const std::vector<const core::Track*>& tracks, int startTick) {
    int count = 0;
    for (const auto* t : tracks) {
        for (const auto& n : t->notes) {
            if (n.lyric == "R" || n.lyric == "r") continue;
            if (n.startTick + n.lengthTicks <= startTick) continue;
            ++count;
        }
    }
    return count;
}

void beginProgress(RenderProgress* progress, const std::vector<const core::Track*>& tracks, int startTick) {
    if (!progress) return;
    progress->done.store(0, std::memory_order_relaxed);
    progress->setCurrentAlias("");
    progress->total.store(countRenderableNotes(tracks, startTick), std::memory_order_relaxed);
}

void finishProgress(RenderProgress* progress) {
    if (progress) progress->done.store(progress->total.load(std::memory_order_relaxed), std::memory_order_relaxed);
}

// Only limit the final sum. Clipping each layer in turn changes the sound when
// a project is reordered and discards cancellations between voices.
void limitMix(std::span<float> dst) {
    for (float& sample : dst) sample = std::isfinite(sample) ? std::clamp(sample, -0.98f, 0.98f) : 0.0f;
}

/// The chain of each layer, held for the whole render: one render at a time runs a chain.
struct HeldChains {
    std::vector<fx::TrackFx> fx;
    std::vector<std::unique_lock<std::mutex>> locks;
    HeldChains(const std::vector<const core::Track*>& tracks, const fx::EffectsForTrack& effectsFor) {
        for (const auto* track : tracks) {
            auto chain = effectsFor ? effectsFor(*track) : nullptr;
            if (chain && !chain->empty()) {
                locks.emplace_back(chain->renderMutex());
                chain->reset();
            } else {
                chain = nullptr;
            }
            fx.emplace_back(std::move(chain), *track);
        }
    }
};

} // namespace

std::vector<const core::Track*> SynthEngine::audibleTracks(const core::Project& project) {
    bool anySolo = false;
    for (const auto& t : project.tracks) anySolo = anySolo || t.solo;
    std::vector<const core::Track*> out;
    for (const auto& t : project.tracks) {
        if (t.muted || (anySolo && !t.solo) || t.notes.empty()) continue;
        out.push_back(&t);
    }
    return out;
}

RenderResult SynthEngine::renderMix(const core::Project& project, VoicebankCache& cache, int startTick,
                                    const std::vector<const core::Track*>& tracks, RenderProgress* progress,
                                    const std::atomic<bool>* cancel, const CacheForTrack& cacheFor,
                                    const fx::EffectsForTrack& effectsFor) const {
    RenderResult master;
    master.channels = 2;
    HeldChains held(tracks, effectsFor);
    for (size_t t = 0; t < tracks.size(); ++t) {
        const auto* track = tracks[t];
        if (cancel && cancel->load()) return {};
        const auto& flags = track->globalFlags.empty() ? project.globalFlags : track->globalFlags;
        VoicebankCache& voice = cacheFor ? cacheFor(*track) : cache;
        const auto sub = renderTrack(project, core::withLayerPhonemizer(track->notes, *track), flags, voice, startTick, cancel, nullptr, progress);
        if (cancel && cancel->load()) return {};
        fx::TrackFx& fx = held.fx[t];
        const size_t frames = sub.samples.empty() ? 0 : sub.samples.size() + fx.tailFrames(master.sampleRate);
        if (frames * 2 > master.samples.size()) master.samples.resize(frames * 2);
        fx.mixInto(master.samples, sub.samples, 0, frames);
    }
    limitMix(master.samples);
    finishProgress(progress);
    return master;
}

RenderResult SynthEngine::renderProject(const core::Project& project, VoicebankCache& cache, int startTick,
                                        RenderProgress* progress, const std::atomic<bool>* cancel,
                                        const CacheForTrack& cacheFor, const fx::EffectsForTrack& effectsFor) const {
    const auto tracks = audibleTracks(project);
    beginProgress(progress, tracks, startTick);
    return renderMix(project, cache, startTick, tracks, progress, cancel, cacheFor, effectsFor);
}

bool SynthEngine::renderProjectStreaming(
    const core::Project& project, VoicebankCache& cache, int startTick,
    const std::atomic<bool>& cancelFlag,
    const std::function<void(std::vector<float>&& stereoSamples)>& onChunk,
    RenderProgress* progress, const CacheForTrack& cacheFor, const fx::EffectsForTrack& effectsFor) const {
    if (!onChunk || cancelFlag.load()) return false;
    const auto tracks = audibleTracks(project);
    HeldChains held(tracks, effectsFor);
    size_t emitted = 0;
    return streamTracks(project, cache, startTick, tracks, cancelFlag, [&](const std::vector<Voice>& voices, size_t safe, bool finished) {
        // A layer that has ended adds only its tail, and stops where the offline mix stops it (a
        // vinyl's hiss would go on forever); one with no voice at all adds nothing.
        const auto end = [&](size_t i) {
            return voices[i].audio.empty() ? 0 : voices[i].audio.size() + held.fx[i].tailFrames(kDefaultSampleRate);
        };
        if (finished) {
            for (size_t i = 0; i < voices.size(); ++i) safe = std::max(safe, end(i));
        }
        if (safe <= emitted) return;
        std::vector<float> stereo((safe - emitted) * 2);
        for (size_t i = 0; i < voices.size(); ++i) {
            if (voices[i].audio.empty()) continue;
            const size_t to = voices[i].done ? std::min(safe, end(i)) : safe;
            if (to > emitted) held.fx[i].mixInto(stereo, voices[i].audio, emitted, to);
        }
        limitMix(stereo);
        emitted = safe;
        onChunk(std::move(stereo));
    }, progress, cacheFor);
}

bool SynthEngine::renderLayersStreaming(const core::Project& project, VoicebankCache& cache, int startTick,
                                        const std::atomic<bool>& cancelFlag, const LayerSink& onFrames,
                                        RenderProgress* progress, const CacheForTrack& cacheFor) const {
    if (!onFrames || cancelFlag.load()) return false;
    size_t emitted = 0;
    return streamTracks(project, cache, startTick, audibleTracks(project), cancelFlag, [&](const std::vector<Voice>& voices, size_t safe, bool) {
        if (safe <= emitted) return;
        std::vector<std::span<const float>> parts;
        for (const Voice& v : voices) {
            const size_t from = std::min(emitted, v.audio.size());
            parts.push_back(v.audio.subspan(from, std::min(safe, v.audio.size()) - from));
        }
        onFrames(safe - emitted, parts);
        emitted = safe;
    }, progress, cacheFor);
}

bool SynthEngine::streamTracks(const core::Project& project, VoicebankCache& cache, int startTick,
                               const std::vector<const core::Track*>& activeTracks, const std::atomic<bool>& cancelFlag,
                               const std::function<void(const std::vector<Voice>&, size_t safe, bool finished)>& onVoices,
                               RenderProgress* progress, const CacheForTrack& cacheFor) const {
    beginProgress(progress, activeTracks, startTick);

    // Every track renders in a thread of its own, but they take turns: the one that is furthest behind
    // goes on, so that the song comes out in order and the first seconds do not wait for the rest.
    struct Part {
        const std::vector<float>* audio = nullptr;
        std::vector<float> result;
        size_t safe = 0;
        bool done = false;
    };
    std::vector<Part> parts(activeTracks.size());
    std::mutex mutex;
    std::condition_variable turn;
    const auto next = [&] { // the lock is held from here on
        size_t best = parts.size();
        for (size_t i = 0; i < parts.size(); ++i) {
            if (!parts[i].done && (best == parts.size() || parts[i].safe < parts[best].safe)) best = i;
        }
        return best;
    };
    const auto emit = [&] {
        if (cancelFlag.load()) return;
        const size_t behind = next();
        std::vector<Voice> voices;
        size_t longest = 0;
        for (const Part& part : parts) {
            voices.push_back({part.audio ? std::span<const float>(*part.audio) : std::span<const float>(), part.done});
            longest = std::max(longest, voices.back().audio.size());
        }
        const bool finished = behind == parts.size();
        onVoices(voices, finished ? longest : parts[behind].safe, finished);
    };
    std::vector<std::thread> threads;
    for (size_t i = 0; i < parts.size(); ++i) {
        threads.emplace_back([&, i] {
            Part& part = parts[i];
            std::unique_lock lock(mutex);
            turn.wait(lock, [&] { return next() == i; });
            const std::function<void(size_t, const std::vector<float>&)> rendered = [&](size_t safe, const std::vector<float>& mono) {
                part.audio = &mono;
                part.safe = std::min(safe, mono.size());
                emit();
                if (next() == i) return;
                turn.notify_all();
                turn.wait(lock, [&] { return next() == i; });
            };
            const core::Track& track = *activeTracks[i];
            if (!cancelFlag.load()) {
                part.result = renderTrack(project, core::withLayerPhonemizer(track.notes, track),
                                          track.globalFlags.empty() ? project.globalFlags : track.globalFlags,
                                          cacheFor ? cacheFor(track) : cache, startTick, &cancelFlag, &rendered, progress).samples;
            }
            part.audio = &part.result;
            part.done = true;
            emit();
            turn.notify_all();
        });
    }
    for (auto& thread : threads) thread.join();
    if (cancelFlag.load()) return false;
    finishProgress(progress);
    return true;
}

RenderResult SynthEngine::renderTrack(
    const core::Project& project, const std::vector<core::Note>& trackNotes,
    const std::string& trackFlags, VoicebankCache& cache, int startTick,
    const std::atomic<bool>* cancelFlag,
    const std::function<void(size_t safeFrames, const std::vector<float>& monoBuf)>* onSafeFrames,
    RenderProgress* progress) const {
    const core::TempoMap tempo = core::tempoMapOf(project);
    RenderResult res;
    res.sampleRate = kDefaultSampleRate;
    if (trackNotes.empty()) return res;

    // Keep sorted unfiltered (retaining "R"/"r" and earlier notes) so Mode2 auto-portamento
    // in core::evaluatePitchAtTime(sorted, origIdx, ...) sees accurate neighbors and rests.
    std::vector<core::Note> copy;
    const auto& sorted = orderedNotes(trackNotes, copy);

    const double originSec = tempo.secondsAt(std::max(0, startTick));

    // Only the timing comes from the optimized copy: pitch and envelopes are the notes' own.
    std::vector<core::Note> optimized;
    if (m_optimizeCrossfades) optimized = withOptimizedCrossfades(project, sorted, cache);
    std::vector<ScheduledNote> sched = buildSchedule(project, m_optimizeCrossfades ? optimized : sorted, cache, startTick,
                                                     originSec, m_minCrossfadeSec);
    if (sched.empty()) return res;

    int maxEndTick = 0;
    for (const auto& n : sorted) {
        maxEndTick = std::max(maxEndTick, n.startTick + n.lengthTicks);
    }
    double maxActualEndSec = 0.0;
    for (const auto& s : sched) {
        maxActualEndSec = std::max(maxActualEndSec, s.actualEndSec);
    }
    const double totalSec = std::max(
        0.5,
        std::max(tempo.secondsAt(maxEndTick) + 0.5 - originSec, maxActualEndSec + 0.5));
    res.samples.assign(static_cast<size_t>(totalSec * res.sampleRate), 0.0f);

    auto fadeOutPrevTail = [&](size_t endSample) {
        const size_t safeEnd = std::min(endSample, res.samples.size());
        const size_t fadeLen = std::min<size_t>(
            safeEnd,
            static_cast<size_t>(std::max<int64_t>(1, std::llround(0.005 * res.sampleRate))));
        if (fadeLen > 0 && safeEnd >= fadeLen) {
            const size_t fadeStart = safeEnd - fadeLen;
            for (size_t i = 0; i < fadeLen; ++i) {
                const double w = static_cast<double>(fadeLen - 1 - i) / static_cast<double>(fadeLen);
                res.samples[fadeStart + i] = static_cast<float>(res.samples[fadeStart + i] * w);
            }
        }
    };

    auto makeRequest = [&](const ScheduledNote& s, double phaseMarginMs) {
        const size_t noteIdx = soundingNote(sched, static_cast<size_t>(&s - sched.data()));
        const auto& note = sorted[noteIdx];
        const double noteStartSec = tempo.secondsAt(note.startTick) - originSec;
        const double neededDurSec = std::max(0.01, s.actualEndSec - s.actualStartSec);
        ResampleRequest req;
        req.cancel = cancelFlag;
        req.wavPath = cache.resolveWavPath(s.oto->wavFile);
        req.wav = cache.getWav(s.oto->wavFile); // only for the notes of the window, not for the whole song
        if (req.wav) {
            req.frq = cache.getFrq(s.oto->wavFile, *req.wav);
        } else { // the file is gone since the schedule was made: the built-in vowel sings the note
            req.wavPath.clear();
            req.wav = std::make_shared<const core::WavData>();
            req.frq = std::make_shared<const core::FrqData>();
        }
        req.oto = *s.oto;
        req.targetNoteNum = sorted[s.origIdx].noteNum; // the pitch line is drawn from there
        req.durationMs = neededDurSec * 1000.0 + phaseMarginMs;
        req.velocity = note.velocity;
        if (s.phonemes) req.phonemeMap = s.phonemes->points();
        req.intensity = note.intensity;
        req.modulation = note.modulation;
        req.intensityCurve = itemCurve(sorted, s, noteIdx, noteStartSec, &core::Note::intensityCurve, &core::Note::intensity);
        req.modulationCurve = itemCurve(sorted, s, noteIdx, noteStartSec, &core::Note::modulationCurve, &core::Note::modulation);
        req.tensionCurve = itemFlagCurve(sorted, s, noteIdx, noteStartSec, &core::Note::tensionCurve, 'T', trackFlags);
        req.nasalityCurve = itemFlagCurve(sorted, s, noteIdx, noteStartSec, &core::Note::nasalityCurve, 'N', trackFlags);
        req.growlCurve = itemFlagCurve(sorted, s, noteIdx, noteStartSec, &core::Note::growlCurve, 'G', trackFlags);
        // Request time 0 is the item's actual start; curve time 0 is the start of its note.
        req.curveOffsetMs = (s.actualStartSec - noteStartSec) * 1000.0;
        req.flags = trackFlags + note.flags;
        req.tempo = s.noteTempo;
        req.stpMs = note.stpMs + s.stpExtraMs;
        req.outSampleRate = res.sampleRate;
        req.f0Method = m_f0Method;
        req.maxStretch = m_maxPsolaStretch;
        req.pitchCurveCents = buildPitchCurveCents(
            sorted, s.origIdx, originSec + s.actualStartSec,
            neededDurSec + phaseMarginMs / 1000.0, tempo, project.mode2);
        return req;
    };
    // Keep a small, ordered window, including on long scores. Predict the phase
    // margin from the schedule and correct only if a resampler returned short audio.
    NoteRenderQueue queue(*m_resampler, m_noteCache, sched.size(), cancelFlag);
    size_t prepared = 0;
    const double marginMs = m_wavtool->needsPhaseMargin() ? 22.0 : 0.0;

    // Pass 2: Synthesis & Stitching
    size_t prevEndSample = 0;
    bool prevTailUnfaded = false;
    size_t lastNotifiedFrame = 0;
    constexpr size_t kStreamNotifyThreshold = 8192; // ~185 ms at 44.1 kHz

    size_t reported = 0; // added up, since tracks can render in turns
    for (size_t k = 0; k < sched.size(); ++k) {
        if (cancelFlag && cancelFlag->load(std::memory_order_acquire)) {
            return res;
        }
        const auto& s = sched[k];
        if (progress) {
            progress->done.fetch_add(static_cast<int>(k - reported), std::memory_order_relaxed);
            reported = k;
            progress->setCurrentAlias(s.oto ? s.oto->alias : sorted[s.origIdx].lyric);
        }
        if (s.actualEndSec <= 0.0) {
            if (prevTailUnfaded && prevEndSample > 0) {
                fadeOutPrevTail(prevEndSample);
                prevTailUnfaded = false;
            }
            continue;
        }

        const auto& note = sorted[s.origIdx];
        const core::Note& sounding = sorted[soundingNote(sched, k)];
        const double neededDurSec = std::max(0.01, s.actualEndSec - s.actualStartSec);
        size_t startSample = (s.actualStartSec < 0.0)
            ? 0
            : static_cast<size_t>(std::llround(s.actualStartSec * res.sampleRate));
        const bool overlapsPrev = (prevEndSample > startSample);
        // After silence, everything up to this note is ready: other tracks need not wait for it.
        if (onSafeFrames && *onSafeFrames && !prevTailUnfaded && !overlapsPrev && startSample >= lastNotifiedFrame + kStreamNotifyThreshold) {
            lastNotifiedFrame = std::min(startSample, res.samples.size());
            (*onSafeFrames)(lastNotifiedFrame, res.samples);
            if (cancelFlag && cancelFlag->load(std::memory_order_acquire)) return res;
        }
        std::vector<float> noteAudio;

        if (!s.isFallback) {
            while (prepared < std::min(sched.size(), k + queue.window())) {
                if (cancelFlag && cancelFlag->load()) return res;
                const size_t index = prepared++;
                const auto& next = sched[index];
                if (next.isFallback || next.actualEndSec <= 0.0) continue;
                const bool overlap = index > 0 && sched[index - 1].actualEndSec > std::max(0.0, next.actualStartSec);
                const double margin = overlap ? marginMs : 0.0;
                queue.prepare(index, makeRequest(next, margin), margin, next.actualStartSec);
            }
            const double margin = overlapsPrev ? marginMs : 0.0;
            auto [req, audio] = queue.take(k, margin);
            if (!req) {
                req = std::make_shared<const ResampleRequest>(makeRequest(s, margin));
                audio = queue.render(*req);
            }
            if (cancelFlag && cancelFlag->load()) return res;
            if (audio) noteAudio = *audio;

            // A "+" with flags of its own: the same sound rendered with those flags, faded in where
            // that note starts. Both versions share timing and pitch, so the voice never breaks.
            const std::string* activeFlags = &sounding.flags;
            const size_t half = static_cast<size_t>(0.015 * res.sampleRate);
            for (const TiedPart& t : s.tied) {
                const std::string& partFlags = sorted[t.origIdx].flags;
                if (partFlags == *activeFlags || noteAudio.empty()) continue;
                activeFlags = &partFlags;
                ResampleRequest partReq = *req;
                partReq.flags = trackFlags + partFlags;
                const auto variant = queue.render(partReq);
                if (!variant) continue;
                const size_t join = static_cast<size_t>(std::max(0.0, t.nominalStartSec - s.actualStartSec) * res.sampleRate);
                const size_t from = join > half ? join - half : 0;
                for (size_t i = from; i < std::min(noteAudio.size(), variant->size()); ++i) {
                    const float w = std::min(1.0f, static_cast<float>(i - from) / static_cast<float>(2 * half));
                    noteAudio[i] += ((*variant)[i] - noteAudio[i]) * w;
                }
            }
        }

        if (noteAudio.empty()) {
            const auto flags = core::parseFlags(trackFlags, note.flags);
            noteAudio = synthFallbackVowel(sorted, s.origIdx, neededDurSec, tempo, project.mode2, flags, res.sampleRate);
        }

        // Vibrato volume (with volume link) is applied per sample here, after the cache, so the
        // cached render stays valid when only the vibrato settings change.
        for (size_t j = 0; j <= s.tied.size(); ++j) {
            const core::Note& part = j == 0 ? sounding : sorted[s.tied[j - 1].origIdx];
            if (!core::hasVibrato(part) || part.vibratoVolLinkPct == 0.0) continue;
            // Of the note, which may have other samples before this one.
            const double partStartSec = tempo.secondsAt(part.startTick) - originSec;
            const double noteDurSec = tempo.secondsBetween(part.startTick, part.lengthTicks);
            const double offsetSec = s.actualStartSec - partStartSec;
            const double rate = static_cast<double>(res.sampleRate);
            const auto indexAt = [&](double sec) {
                return std::min(noteAudio.size(), static_cast<size_t>(std::max(0.0, (sec - s.actualStartSec) * rate)));
            };
            const size_t begin = j == 0 ? 0 : indexAt(partStartSec);
            const size_t end = j < s.tied.size() ? indexAt(s.tied[j].nominalStartSec) : noteAudio.size();
            for (size_t i = begin; i < end; ++i) {
                const double gain = core::evaluateVibrato(part, offsetSec + static_cast<double>(i) / rate, noteDurSec).gain;
                noteAudio[i] = static_cast<float>(noteAudio[i] * gain);
            }
        }

        const double overlapPitch = core::pitchLineAtTime(
            sorted, s.origIdx,
            originSec + std::max(0.0, s.actualStartSec) + 0.5 * s.effOverlapSec,
            tempo, project.mode2);

        WavtoolSegment seg;
        seg.cancel = cancelFlag;
        if (s.actualStartSec < 0.0) {
            const size_t skipSamples = static_cast<size_t>(std::llround(-s.actualStartSec * res.sampleRate));
            if (skipSamples >= noteAudio.size()) {
                if (prevTailUnfaded && prevEndSample > 0) {
                    fadeOutPrevTail(prevEndSample);
                    prevTailUnfaded = false;
                }
                continue;
            }
            startSample = 0;
            seg.audio.assign(noteAudio.begin() + static_cast<ptrdiff_t>(skipSamples), noteAudio.end());
            const size_t targetSamples = static_cast<size_t>(std::llround(s.actualEndSec * res.sampleRate));
            seg.targetSamples = std::min(seg.audio.size(), targetSamples);
        } else {
            seg.audio = std::move(noteAudio);
            const size_t targetSamples = static_cast<size_t>(std::llround(neededDurSec * res.sampleRate));
            seg.targetSamples = std::min(seg.audio.size(), targetSamples);
        }

        if (seg.targetSamples == 0) {
            if (prevTailUnfaded && prevEndSample > 0) {
                fadeOutPrevTail(prevEndSample);
                prevTailUnfaded = false;
            }
            continue;
        }

        seg.startSample = startSample;
        seg.overlapSec = s.effOverlapSec;
        seg.targetF0Hz = midiToFreq(note.noteNum);
        seg.overlapF0Hz = midiToFreq(overlapPitch);
        seg.envelope = itemEnvelope(sorted, sched, k);
        seg.fadeOutTail = !s.hasNextOverlap;

        m_wavtool->appendSegment(res.samples, prevEndSample, res.sampleRate, seg);
        prevTailUnfaded = !seg.fadeOutTail;

        if (onSafeFrames && *onSafeFrames) {
            const size_t safeFrames = std::min(seg.startSample, res.samples.size());
            if (safeFrames >= lastNotifiedFrame + kStreamNotifyThreshold ||
                (lastNotifiedFrame == 0 && safeFrames > 0)) {
                (*onSafeFrames)(safeFrames, res.samples);
                lastNotifiedFrame = safeFrames;
            }
        }
    }

    if (prevTailUnfaded && prevEndSample > 0) {
        fadeOutPrevTail(prevEndSample);
    }
    if (progress) progress->done.fetch_add(static_cast<int>(sched.size() - reported), std::memory_order_relaxed);

    return res;
}

namespace {

/// Places the sounds of an item on the project timeline, with the ends the user can move.
void addPhonemes(NoteTiming& t, const core::Note& note, const ScheduledNote& s, VoicebankCache& cache) {
    const auto sounds = cache.getPhonemes(*s.oto);
    const double velocity = velocityStretch(note);
    const core::PhonemeTiming plain({}, s.oto->consonantMs, velocity, 1.0, 1.0);
    const core::PhonemeTiming& timing = s.phonemes ? *s.phonemes : plain;
    if (sounds->empty()) return;

    const double fixedMs = s.oto->consonantMs;
    const double regionMs = std::max(fixedMs, sounds->back().endMs);
    const double skippedOut = timing.outAt(note.stpMs + s.stpExtraMs);
    const double fixedSec = s.actualStartSec + (timing.outAt(fixedMs) - skippedOut) / 1000.0;
    // After the fixed region the sample plays as recorded, slower if the note needs more.
    const double slow = std::max(1.0, (s.actualEndSec - fixedSec) * 1000.0 / std::max(1.0, regionMs - fixedMs));
    // The main sample keeps its onset on the beat. The others are laid out from their end (the sounds
    // after the note end where it ends, those before it where it begins), so a sound of theirs grows
    // towards its start and the sounds around it stay where they are.
    const bool fromEnd = s.part % 100 != 0;
    const auto at = [&](double sourceMs) {
        if (sourceMs > fixedMs) return fixedSec + (sourceMs - fixedMs) * slow / 1000.0;
        return s.actualStartSec + (timing.outAt(sourceMs) - skippedOut) / 1000.0;
    };
    const auto shown = [&](double sec) { return std::clamp(sec, s.actualStartSec, s.actualEndSec); };

    const double onset = s.oto->preutteranceMs;
    for (const core::PhonemeSegment& sound : *sounds) {
        const PhonemeSpan span{sound.kind, sound.label, sound.lead, shown(at(sound.startMs)), shown(at(sound.endMs))};
        if (span.endSec - span.startSec > 1e-4) t.phonemes.push_back(span);

        if (sound.lead || sound.kind == core::PhonemeKind::Silence) continue;
        // The onset stays on the beat, so a sound grows away from it: what comes before starts
        // earlier, what comes after ends later.
        const double from = sound.startMs, to = std::min(sound.endMs, fixedMs);
        const bool before = fromEnd || onset - from >= to - onset;
        const double edge = fromEnd ? to : before ? std::min(to, onset) : std::max(from, onset);
        const double moving = before ? from : to;
        const double natural = std::abs(moving - edge) * velocity;
        const double where = at(moving);
        if (natural < 8.0 || where > s.actualEndSec || shown(at(edge)) <= s.actualStartSec + 1e-4) continue;
        t.handles.push_back({sound.kind, shown(where), at(edge), natural, s.part});
    }
}

} // namespace

std::vector<NoteTiming> SynthEngine::computeNoteTimings(const core::Project& project,
                                                        const std::vector<core::Note>& trackNotes,
                                                        VoicebankCache& cache, bool withPhonemes,
                                                        bool optimized) const {
    std::vector<core::Note> copy;
    const auto& sorted = orderedNotes(trackNotes, copy);
    const bool optimize = optimized && m_optimizeCrossfades;
    std::vector<core::Note> tuned;
    if (optimize) tuned = withOptimizedCrossfades(project, sorted, cache);
    const std::vector<ScheduledNote> sched =
        buildSchedule(project, optimize ? tuned : sorted, cache, 0, 0.0, m_minCrossfadeSec);

    std::vector<NoteTiming> out;
    out.reserve(sched.size());
    for (size_t k = 0; k < sched.size(); ++k) {
        const auto& s = sched[k];
        NoteTiming t;
        t.noteId = sorted[s.origIdx].id;
        t.nominalStartSec = s.nominalStartSec;
        t.actualStartSec = s.actualStartSec;
        t.actualEndSec = s.actualEndSec;
        t.preutterSec = s.preutterSec;
        t.explicitOverlap = s.overlapExplicit && sorted[s.origIdx].voiceOverlapOverrideMs.has_value();
        t.overlapSec = s.overlapSec;
        t.stpExtraMs = s.stpExtraMs;
        t.stretchedLeadMs = s.stretchedLeadMs;
        t.ending = s.ending;
        t.part = s.part;
        t.sampled = !s.isFallback;
        if (s.oto) {
            t.alias = s.oto->alias;
            t.wavFile = s.oto->wavFile;
        }
        for (const TiedPart& part : s.tied) t.tiedNoteIds.push_back(sorted[part.origIdx].id);
        if (k > 0 && sched[k - 1].hasNextOverlap) {
            t.crossfadeInSec = s.effOverlapSec;
            // With "+" notes the fade-out belongs to the last of them.
            const ScheduledNote& p = sched[k - 1];
            t.prevNoteId = sorted[p.tied.empty() ? p.origIdx : p.tied.back().origIdx].id;
        }
        const double nextFade = s.hasNextOverlap && k + 1 < sched.size() ? sched[k + 1].effOverlapSec : 0.0;
        const bool fades = m_wavtool->needsPhaseMargin();
        t.envelope = audibleEnvelope(itemEnvelope(sorted, sched, k), (s.actualEndSec - s.actualStartSec) * 1000.0,
                                     fades ? t.crossfadeInSec * 1000.0 : 0.0, fades ? nextFade * 1000.0 : 0.0);
        if (withPhonemes && t.sampled) addPhonemes(t, sorted[s.origIdx], s, cache);
        out.push_back(std::move(t));
    }
    return out;
}

std::vector<core::Note> SynthEngine::withOptimizedCrossfades(const core::Project& project,
                                                             std::vector<core::Note> notes,
                                                             VoicebankCache& cache) const {
    // A length set on the note (by hand, ACPT or the UST) stays as it is.
    std::unordered_set<int> free;
    for (const auto& n : notes) {
        if (!n.voiceOverlapOverrideMs) free.insert(n.id);
    }
    if (free.empty()) return notes; // an empty set would mean every note
    const auto timings = computeNoteTimings(project, notes, cache, false, false);
    setCrossfadeLengths(notes, timings, CrossfadeLength::Balanced, 0.0, free);
    return notes;
}

RenderResult SynthEngine::renderNotePreview(const core::Note& note, const core::Project& project,
                                            VoicebankCache& cache, double maxDurationMs, double minDurationMs,
                                            const std::atomic<bool>* cancel) const {
    RenderResult res;
    res.sampleRate = kDefaultSampleRate;

    core::Note previewNote = note;
    previewNote.startTick = 0;
    // The preview is not on the timeline: it uses the tempo at the note.
    const double noteBpm = core::tempoMapOf(project).bpmAt(note.startTick);
    const core::TempoMap tempo(noteBpm);
    const double durSec = std::min(maxDurationMs / 1000.0,
                                   std::max({0.12, minDurationMs / 1000.0, tempo.secondsBetween(0, note.lengthTicks)}));
    const std::vector<core::Note> single{previewNote};
    const core::ParsedFlags flags = core::parseFlags(project.globalFlags, note.flags);

    const core::OtoEntry* oto = nullptr;
    if (const auto phonemizer = cache.phonemizerFor(note.phonemizer)) {
        const auto sounds = phonemizer->sing(nullptr, phonemizer->read(note.lyric).front(), nullptr,
                                             [&](const std::string& a) { return cache.findAlias(a, core::aliasPitch(note), note.voiceColor) != nullptr; });
        oto = cache.findAlias(sounds.note.empty() ? note.lyric : sounds.note.back().alias, core::aliasPitch(note), note.voiceColor);
    } else {
        oto = cache.findOto(note.lyric, core::aliasPitch(note), {}, note.voiceColor);
    }
    if (oto) {
        if (const auto wav = cache.getWav(oto->wavFile)) {
            ResampleRequest req;
            req.cancel = cancel;
            req.wavPath = cache.resolveWavPath(oto->wavFile);
            req.wav = wav;
            req.frq = cache.getFrq(oto->wavFile, *wav);
            req.oto = *oto;
            req.targetNoteNum = note.noteNum;
            req.durationMs = durSec * 1000.0;
            req.velocity = note.velocity;
            if (const auto timing = phonemeTiming(note, *oto, cache)) req.phonemeMap = timing->points();
            req.intensity = note.intensity;
            req.modulation = note.modulation;
            req.intensityCurve = note.intensityCurve;
            req.modulationCurve = note.modulationCurve;
            req.tensionCurve = note.tensionCurve;
            req.nasalityCurve = note.nasalityCurve;
            req.growlCurve = note.growlCurve;
            req.flags = project.globalFlags + note.flags;
            req.tempo = noteBpm;
            req.stpMs = note.stpMs;
            req.outSampleRate = res.sampleRate;
            req.f0Method = m_f0Method;
            req.maxStretch = m_maxPsolaStretch;
            res.samples = m_resampler->resample(req);
            applyEdgeFades(res.samples, res.sampleRate);
            return res;
        }
    }

    res.samples = synthFallbackVowel(single, 0, durSec, tempo, false, flags, res.sampleRate);
    applyEdgeFades(res.samples, res.sampleRate);
    return res;
}

RenderResult SynthEngine::renderOtoPreview(const core::OtoEntry& oto, const core::WavData& wav,
                                           int targetNoteNum, double durationMs, const IResampler* resampler,
                                           std::shared_ptr<const core::FrqData> frq, const std::string& wavPath,
                                           const std::atomic<bool>* cancel) const {
    RenderResult res;
    res.sampleRate = kDefaultSampleRate;

    ResampleRequest req;
    req.cancel = cancel;
    req.wav = std::make_shared<core::WavData>(wav);
    req.wavPath = wavPath;
    req.frq = frq ? std::move(frq) : std::make_shared<core::FrqData>(core::generateFrq(wav));
    req.oto = oto;
    req.targetNoteNum = targetNoteNum;
    req.durationMs = durationMs;
    req.outSampleRate = res.sampleRate;
    req.tempo = 120.0;

    TainahResampler tainah;
    res.samples = (resampler ? *resampler : static_cast<const IResampler&>(tainah)).resample(req);
    applyEdgeFades(res.samples, res.sampleRate);
    return res;
}

} // namespace utau::audio

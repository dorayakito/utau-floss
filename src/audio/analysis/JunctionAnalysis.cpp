// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/analysis/JunctionAnalysis.hpp"

#include "core/model/PitchCurve.hpp"

#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>
#include <optional>
#include <unordered_map>

namespace utau::audio {

namespace {

constexpr double kTimbreLimitDb = 7.0;
constexpr double kPitchLimitCents = 150.0;
constexpr double kVolumeLimitDb = 6.0;
constexpr double kFrameSec = 0.030; ///< Analysis window
constexpr double kStepSec = 0.030;  ///< The change is measured between frames this far apart
constexpr size_t kFftSize = 2048;

using Cplx = std::complex<double>;
using Envelope = std::array<double, kSpectrumPoints>;

void fft(std::vector<Cplx>& a) {
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const double ang = -2.0 * std::numbers::pi / static_cast<double>(len);
        const Cplx wl(std::cos(ang), std::sin(ang));
        for (size_t i = 0; i < n; i += len) {
            Cplx w(1.0);
            for (size_t k = 0; k < len / 2; ++k) {
                const Cplx u = a[i + k];
                const Cplx v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
                w *= wl;
            }
        }
    }
}

/// The render, read by project time. Outside it there is silence.
struct Audio {
    const std::vector<float>& x;
    double rate;
    double origin;

    std::vector<double> slice(double fromSec, double toSec) const {
        const auto from = static_cast<long long>(std::llround((fromSec - origin) * rate));
        const auto count = static_cast<size_t>(std::max(0.0, (toSec - fromSec) * rate));
        std::vector<double> out(count, 0.0);
        for (size_t i = 0; i < count; ++i) {
            const long long k = from + static_cast<long long>(i);
            if (k >= 0 && k < static_cast<long long>(x.size())) out[i] = x[static_cast<size_t>(k)];
        }
        return out;
    }
    double levelDb(double fromSec, double toSec) const {
        double sum = 0.0;
        const auto s = slice(fromSec, toSec);
        for (double v : s) sum += v * v;
        return s.empty() ? -120.0 : 10.0 * std::log10(std::max(1e-12, sum / static_cast<double>(s.size())));
    }
};

/// Spectral envelope around `sec`: the power spectrum smoothed over the harmonics, in dB.
Envelope envelopeAt(const Audio& audio, double sec) {
    const auto win = audio.slice(sec - kFrameSec / 2.0, sec + kFrameSec / 2.0);
    std::vector<Cplx> buf(kFftSize);
    const size_t n = std::min(win.size(), kFftSize);
    for (size_t i = 0; i < n; ++i) {
        const double w = 0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * static_cast<double>(i) / static_cast<double>(n));
        buf[i] = win[i] * w;
    }
    fft(buf);
    const double binHz = audio.rate / static_cast<double>(kFftSize);
    constexpr double kSmoothHz = 220.0; // wider than the distance between the harmonics of most voices
    Envelope env{};
    for (int p = 0; p < kSpectrumPoints; ++p) {
        const double hz = kSpectrumMaxHz * p / (kSpectrumPoints - 1);
        const int lo = std::max(1, static_cast<int>((hz - 2.5 * kSmoothHz) / binHz));
        const int hi = std::min(static_cast<int>(kFftSize / 2) - 1, static_cast<int>((hz + 2.5 * kSmoothHz) / binHz));
        double sum = 0.0, weight = 0.0;
        for (int b = lo; b <= hi; ++b) {
            const double d = (b * binHz - hz) / kSmoothHz;
            const double w = std::exp(-0.5 * d * d);
            sum += w * std::norm(buf[static_cast<size_t>(b)]);
            weight += w;
        }
        env[static_cast<size_t>(p)] = 10.0 * std::log10(std::max(1e-9, weight > 0.0 ? sum / weight : 0.0));
    }
    return env;
}

/// Difference in shape between two envelopes, dB: their levels are matched first, and what is far
/// below the peaks of both, where there is mostly noise, hardly counts.
double envelopeDistance(const Envelope& a, const Envelope& b) {
    const double topA = *std::max_element(a.begin(), a.end());
    const double topB = *std::max_element(b.begin(), b.end());
    if (topA < -70.0 || topB < -70.0) return 0.0; // silence
    Envelope weight{};
    double total = 0.0, mean = 0.0;
    for (size_t i = 0; i < a.size(); ++i) {
        weight[i] = std::clamp((std::max(a[i] - topA, b[i] - topB) + 45.0) / 45.0, 0.0, 1.0);
        total += weight[i];
        mean += weight[i] * (a[i] - b[i]);
    }
    if (total <= 0.0) return 0.0;
    mean /= total;
    double sum = 0.0;
    for (size_t i = 0; i < a.size(); ++i) sum += weight[i] * (a[i] - b[i] - mean) * (a[i] - b[i] - mean);
    return std::sqrt(sum / total);
}

/// Fundamental by normalized autocorrelation, or 0 when there is no clear one.
double fundamental(const std::vector<double>& s, double rate) {
    const auto minLag = static_cast<size_t>(rate / 900.0);
    const size_t maxLag = std::min(static_cast<size_t>(rate / 75.0), s.size() / 2);
    if (maxLag <= minLag + 2) return 0.0;
    std::vector<double> r(maxLag + 1, 0.0);
    double best = 0.0;
    for (size_t lag = minLag; lag <= maxLag; ++lag) {
        double num = 0.0, d1 = 0.0, d2 = 0.0;
        for (size_t i = 0; i + lag < s.size(); ++i) {
            num += s[i] * s[i + lag];
            d1 += s[i] * s[i];
            d2 += s[i + lag] * s[i + lag];
        }
        r[lag] = d1 > 1e-9 && d2 > 1e-9 ? num / std::sqrt(d1 * d2) : 0.0;
        best = std::max(best, r[lag]);
    }
    if (best < 0.7) return 0.0;
    // Every multiple of the period matches as well: the first good peak is the period.
    for (size_t lag = minLag + 1; lag < maxLag; ++lag) {
        if (r[lag] < 0.92 * best || r[lag] < r[lag - 1] || r[lag] < r[lag + 1]) continue;
        const double curve = r[lag - 1] - 2.0 * r[lag] + r[lag + 1];
        const double shift = std::abs(curve) > 1e-12 ? 0.5 * (r[lag - 1] - r[lag + 1]) / curve : 0.0;
        return rate / (static_cast<double>(lag) + shift);
    }
    return 0.0;
}

JunctionReport measure(const Audio& audio, const JunctionInput& in) {
    JunctionReport r;
    r.input = in;
    r.timbre.limit = kTimbreLimitDb;
    r.pitch.limit = kPitchLimitCents;
    r.volume.limit = kVolumeLimitDb;
    if (!in.sampled) {
        r.kind = JunctionKind::Missing;
        return r;
    }
    const double fadeEnd = in.startSec + in.crossfadeSec;
    const double leftAt = in.startSec - kFrameSec / 2.0;
    // With a vowel in front ("a ka"), both samples hold the same sound at the crossfade.
    const bool hasLead = in.leadEndSec > in.startSec + 0.02;
    const double rightAt = hasLead ? std::max(in.startSec + kFrameSec / 2.0, std::min(fadeEnd, in.leadEndSec) + (in.leadEndSec > fadeEnd ? kFrameSec / 2.0 : -kFrameSec / 2.0))
                         : in.vowelEndSec > in.vowelStartSec ? std::min(in.vowelStartSec + 0.04, (in.vowelStartSec + in.vowelEndSec) / 2.0)
                                                             : fadeEnd + kFrameSec / 2.0;
    const Envelope left = envelopeAt(audio, leftAt), right = envelopeAt(audio, rightAt);
    for (size_t i = 0; i < left.size(); ++i) {
        r.spectrumLeft[i] = static_cast<float>(left[i]);
        r.spectrumRight[i] = static_cast<float>(right[i]);
    }

    if (hasLead) {
        const double from = in.startSec - 0.5 * kStepSec;
        const double to = std::max(from, std::min(fadeEnd + 0.5 * kStepSec, in.leadEndSec - 0.5 * kStepSec));
        for (double t = from; t <= to + 1e-9; t += 0.005) {
            r.timbre.value = std::max(r.timbre.value, envelopeDistance(envelopeAt(audio, t - kStepSec / 2.0),
                                                                       envelopeAt(audio, t + kStepSec / 2.0)));
        }
        r.timbre.measured = true;
    }

    r.pitch.value = in.pitchStepCents;
    r.pitch.measured = true;

    if (in.prevVowelEndSec > in.prevVowelStartSec && in.vowelEndSec > in.vowelStartSec) {
        const double leftEnd = std::min(in.prevVowelEndSec, in.startSec);
        const double leftStart = std::max(in.prevVowelStartSec, leftEnd - 0.08);
        const double rightStart = in.vowelStartSec + std::min(0.03, (in.vowelEndSec - in.vowelStartSec) / 4.0);
        const double rightEnd = std::min(in.vowelEndSec, rightStart + 0.08);
        if (leftEnd - leftStart > 0.02 && rightEnd - rightStart > 0.02) {
            r.volumeDb = std::clamp(audio.levelDb(rightStart, rightEnd) - audio.levelDb(leftStart, leftEnd), -60.0, 60.0);
            r.volume.value = std::abs(r.volumeDb);
            r.volume.measured = true;
        }
    }

    double worst = 1.0;
    for (const auto& [metric, kind] : {std::pair(r.timbre, JunctionKind::Timbre), std::pair(r.volume, JunctionKind::Volume),
                                       std::pair(r.pitch, JunctionKind::Pitch)}) {
        if (metric.ratio() <= worst) continue;
        worst = metric.ratio();
        r.kind = kind;
    }
    return r;
}

double score(const JunctionReport& r) {
    return std::max({r.timbre.ratio(), r.pitch.ratio(), r.volume.ratio()});
}

std::vector<core::Note> sortedByStart(std::vector<core::Note> notes) {
    std::stable_sort(notes.begin(), notes.end(),
                     [](const core::Note& a, const core::Note& b) { return a.startTick < b.startTick; });
    return notes;
}

} // namespace

std::vector<JunctionInput> junctionInputs(const std::vector<NoteTiming>& timings, const std::vector<core::Note>& notes,
                                          const core::TempoMap& tempo, bool mode2) {
    const auto sorted = sortedByStart(notes);
    std::unordered_map<int, size_t> indexOf;
    for (size_t i = 0; i < sorted.size(); ++i) indexOf[sorted[i].id] = i;

    // The vowel each note holds: the last one of its own. A note can have several items.
    struct Held { double start = 0.0, end = 0.0; std::string alias; };
    std::unordered_map<int, Held> held;
    for (const auto& t : timings) {
        auto& h = held[t.noteId];
        if (t.sampled) h.alias = t.alias;
        for (const auto& p : t.phonemes) {
            if (p.kind == core::PhonemeKind::Vowel && !p.lead) h.start = p.startSec, h.end = p.endSec;
        }
        for (int id : t.tiedNoteIds) held[id] = h;
    }

    std::vector<JunctionInput> out;
    std::optional<int> lastMissing;
    for (size_t k = 0; k < timings.size(); ++k) {
        const auto& t = timings[k];
        const bool joins = t.prevNoteId >= 0 && t.prevNoteId != t.noteId && t.crossfadeInSec > 0.0;
        const bool missing = !t.sampled && lastMissing != t.noteId;
        if (!joins && !missing) continue;
        const auto at = indexOf.find(t.noteId);
        if (at == indexOf.end()) continue;
        if (!t.sampled) lastMissing = t.noteId;

        JunctionInput in;
        in.noteId = t.noteId;
        in.prevNoteId = joins ? t.prevNoteId : -1;
        in.sampled = t.sampled;
        in.alias = t.sampled ? t.alias : sorted[at->second].lyric;
        in.noteSec = t.nominalStartSec;
        in.startSec = t.actualStartSec;
        in.crossfadeSec = t.crossfadeInSec;
        in.overlapMs = (t.crossfadeInSec > 0.0 ? t.crossfadeInSec : t.overlapSec) * 1000.0;
        in.preutterMs = t.preutterSec * 1000.0 - t.stretchedLeadMs;
        if (joins) {
            const auto& h = held[t.prevNoteId];
            in.prevAlias = h.alias;
            in.prevVowelStartSec = h.start;
            in.prevVowelEndSec = h.end;
        }
        for (const auto& p : t.phonemes) {
            if (p.lead && p.kind == core::PhonemeKind::Vowel) in.leadEndSec = p.endSec;
        }
        // Its first own vowel, which may be in the item after a transition ("a k", then "ka").
        for (size_t j = k; j < timings.size() && timings[j].noteId == t.noteId && in.vowelEndSec <= in.vowelStartSec; ++j) {
            for (const auto& p : timings[j].phonemes) {
                if (p.lead || p.kind != core::PhonemeKind::Vowel) continue;
                in.vowelStartSec = p.startSec;
                in.vowelEndSec = p.endSec;
                break;
            }
        }
        if (joins) {
            double previous = 0.0;
            for (int step = -12; step <= 12; ++step) {
                const double pitch = core::pitchLineAtTime(sorted, at->second, t.nominalStartSec + step * 0.010, tempo, mode2);
                if (step > -12) in.pitchStepCents = std::max(in.pitchStepCents, std::abs(pitch - previous) * 100.0);
                previous = pitch;
            }
        }
        out.push_back(std::move(in));
    }
    return out;
}

std::vector<JunctionReport> analyzeJunctions(const std::vector<float>& mono, int sampleRate, double originSec,
                                             const std::vector<JunctionInput>& inputs) {
    const Audio audio{mono, static_cast<double>(sampleRate), originSec};
    std::vector<JunctionReport> out;
    out.reserve(inputs.size());
    for (const auto& in : inputs) {
        JunctionReport r = measure(audio, in);
        if (in.sampled && in.startSec - 0.04 >= originSec) {
            // What the samples themselves do: a recording sung off its note jumps even when the line does not.
            const double leftEnd = in.startSec;
            const double rightStart = in.leadEndSec > in.startSec + in.crossfadeSec + 0.04 ? in.startSec + in.crossfadeSec : 0.0;
            if (rightStart > 0.0 && in.pitchStepCents < 20.0) {
                const double a = fundamental(audio.slice(leftEnd - 0.04, leftEnd), audio.rate);
                const double b = fundamental(audio.slice(rightStart, rightStart + 0.04), audio.rate);
                // Twice or half the pitch is a mistake of the measure.
                const double jump = a > 0.0 && b > 0.0 ? std::abs(1200.0 * std::log2(b / a)) : 0.0;
                if (jump < 900.0 && jump > r.pitch.value) {
                    r.pitch.value = jump;
                    if (r.pitch.ratio() > std::max({1.0, r.timbre.ratio(), r.volume.ratio()})) r.kind = JunctionKind::Pitch;
                }
            }
        }
        out.push_back(std::move(r));
    }
    return out;
}

JunctionFix findJunctionFix(const SynthEngine& synth, VoicebankCache& cache, core::Project project, int noteId,
                            const std::atomic<bool>& cancel) {
    JunctionFix fix;
    auto notes = sortedByStart(project.activeTrack().notes);
    const auto it = std::find_if(notes.begin(), notes.end(), [&](const core::Note& n) { return n.id == noteId; });
    if (it == notes.end()) return fix;
    // The neighbours are enough: they decide the aliases, the timing and the pitch of the junction.
    const auto index = static_cast<size_t>(it - notes.begin());
    const size_t first = index >= 3 ? index - 3 : 0;
    const size_t last = std::min(notes.size(), index + 4);
    core::Track track = project.activeTrack();
    track.muted = track.solo = false;
    track.notes.assign(notes.begin() + static_cast<std::ptrdiff_t>(first), notes.begin() + static_cast<std::ptrdiff_t>(last));
    project.tracks = {std::move(track)};
    project.activeTrackIndex = 0;
    auto& target = project.tracks[0].notes[index - first];
    const int startTick = project.tracks[0].notes.front().startTick;
    const core::TempoMap tempo = core::tempoMapOf(project);

    struct Trial { std::optional<JunctionReport> report; std::vector<float> audio; };
    const auto render = [&]() {
        Trial trial;
        const auto& trackNotes = project.tracks[0].notes;
        const auto inputs = junctionInputs(synth.computeNoteTimings(project, trackNotes, cache, true), trackNotes, tempo, project.mode2);
        const auto in = std::find_if(inputs.begin(), inputs.end(), [&](const JunctionInput& j) { return j.noteId == noteId; });
        if (in == inputs.end()) return trial;
        std::vector<float> mono;
        synth.renderProjectStreaming(project, cache, startTick, cancel, [&](std::vector<float>&& stereo) {
            for (size_t i = 0; i + 1 < stereo.size(); i += 2) mono.push_back((stereo[i] + stereo[i + 1]) * 0.5f);
        });
        if (cancel.load()) return trial;
        const double origin = tempo.secondsAt(startTick);
        trial.report = analyzeJunctions(mono, SynthEngine::kDefaultSampleRate, origin, {*in}).front();
        const double center = in->startSec + in->crossfadeSec / 2.0;
        const auto sampleAt = [&](double sec) {
            return static_cast<size_t>(std::clamp((sec - origin) * SynthEngine::kDefaultSampleRate, 0.0, static_cast<double>(mono.size())));
        };
        trial.audio.assign(mono.begin() + static_cast<std::ptrdiff_t>(sampleAt(center - 0.55)),
                           mono.begin() + static_cast<std::ptrdiff_t>(sampleAt(center + 0.65)));
        const size_t fade = std::min<size_t>(trial.audio.size() / 4, 900);
        for (size_t i = 0; i < fade; ++i) {
            const float w = static_cast<float>(i) / static_cast<float>(fade);
            trial.audio[i] *= w;
            trial.audio[trial.audio.size() - 1 - i] *= w;
        }
        return trial;
    };

    fix.before = target;
    Trial current = render();
    if (!current.report) return fix;
    const JunctionReport& now = *current.report;
    fix.fromOverlapMs = fix.toOverlapMs = now.input.overlapMs;
    fix.fromPreutterMs = fix.toPreutterMs = now.input.preutterMs;
    fix.audioBefore = std::move(current.audio);
    if (now.kind == JunctionKind::Good || now.kind == JunctionKind::Missing) return fix;

    std::vector<core::Note> candidates;
    if (now.kind == JunctionKind::Volume) {
        core::Note n = target;
        const double gain = std::pow(10.0, -now.volumeDb / 20.0);
        n.intensity = std::clamp(static_cast<int>(std::lround(n.intensity * gain)), 0, 200);
        for (auto& p : n.intensityCurve) p.value = std::clamp(p.value * gain, 0.0, 200.0);
        candidates.push_back(n);
    } else if (now.kind == JunctionKind::Pitch && target.pitchPoints.size() <= 1 && now.input.pitchStepCents > kPitchLimitCents) {
        for (double ms : {60.0, 90.0, 130.0}) {
            if (ms <= target.portamentoMs) continue;
            core::Note n = target;
            n.portamentoMs = ms;
            if (!n.pitchPoints.empty()) {
                n.pbsTimeMs = -ms * 0.5;
                n.pitchPoints[0].widthMs = ms;
            }
            candidates.push_back(n);
        }
    } else {
        const double longest = tempo.secondsBetween(target.startTick, target.lengthTicks) * 750.0;
        for (double factor : {1.25, 1.55, 2.0, 0.6}) {
            const double overlap = std::min(longest, std::round(std::max(15.0, now.input.overlapMs) * factor));
            for (double shift : {0.0, 0.5}) {
                if (factor < 1.0 && shift > 0.0) continue;
                core::Note n = target;
                n.voiceOverlapOverrideMs = overlap;
                if (shift > 0.0) n.preUtteranceOverrideMs = std::round(now.input.preutterMs + shift * (overlap - now.input.overlapMs));
                candidates.push_back(n);
            }
        }
    }

    double best = score(now) * 0.9; // less than this is not worth a change
    for (const auto& candidate : candidates) {
        if (cancel.load()) return fix;
        target = candidate;
        Trial trial = render();
        if (!trial.report || score(*trial.report) >= best) continue;
        best = score(*trial.report);
        fix.found = true;
        fix.after = candidate;
        fix.toOverlapMs = trial.report->input.overlapMs;
        fix.toPreutterMs = trial.report->input.preutterMs;
        fix.audioAfter = std::move(trial.audio);
    }
    return fix;
}

} // namespace utau::audio

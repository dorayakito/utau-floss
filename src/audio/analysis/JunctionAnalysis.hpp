// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Junctions: how well each note joins the one before it, measured on the rendered audio.

#include "audio/engine/SynthEngine.hpp"
#include "core/model/TempoMap.hpp"

#include <array>
#include <atomic>
#include <string>
#include <vector>

namespace utau::audio {

/// Where to listen for one junction. All times in project seconds.
struct JunctionInput {
    int noteId = 0;
    int prevNoteId = -1;
    bool sampled = true;          ///< False when the note sings the built-in vowel (no sample)
    std::string alias, prevAlias; ///< oto.ini entries on each side
    double noteSec = 0.0;         ///< Nominal start of the note
    double startSec = 0.0;        ///< Start of the crossfade
    double crossfadeSec = 0.0;
    double leadEndSec = 0.0;      ///< End of the previous vowel inside the new sample; 0 = it has none
    double prevVowelStartSec = 0.0, prevVowelEndSec = 0.0; ///< Equal = not known
    double vowelStartSec = 0.0, vowelEndSec = 0.0;
    double pitchStepCents = 0.0;  ///< Largest step of the pitch line in 10 ms around the junction
    double overlapMs = 0.0, preutterMs = 0.0; ///< As they would be written in the note
};

struct JunctionMetric {
    double value = 0.0;
    double limit = 1.0;
    bool measured = false; ///< False when the two sides cannot be compared
    double ratio() const { return measured ? value / limit : 0.0; }
    bool bad() const { return ratio() > 1.0; }
};

enum class JunctionKind { Good, Timbre, Volume, Pitch, Missing };

constexpr int kSpectrumPoints = 64;
constexpr double kSpectrumMaxHz = 6000.0;

struct JunctionReport {
    JunctionInput input;
    JunctionMetric timbre; ///< Largest change of the spectral envelope in 30 ms, dB
    JunctionMetric pitch;  ///< Cents
    JunctionMetric volume; ///< Level of one vowel against the other, dB (absolute)
    double volumeDb = 0.0; ///< The same with its sign: negative = the new note is quieter
    std::array<float, kSpectrumPoints> spectrumLeft{}, spectrumRight{}; ///< Envelopes, dB, 0..kSpectrumMaxHz
    JunctionKind kind = JunctionKind::Good; ///< The worst problem
};

/// Junctions of a track from its timings, which must include the phonemes.
std::vector<JunctionInput> junctionInputs(const std::vector<NoteTiming>& timings, const std::vector<core::Note>& notes,
                                          const core::TempoMap& tempo, bool mode2);

/// Measures junctions on a mono render whose first sample is at `originSec`.
std::vector<JunctionReport> analyzeJunctions(const std::vector<float>& mono, int sampleRate, double originSec,
                                             const std::vector<JunctionInput>& inputs);

/// Change to one note that makes its junction measure better, found by rendering and measuring.
struct JunctionFix {
    bool found = false;
    core::Note before, after;
    double fromOverlapMs = 0.0, toOverlapMs = 0.0;
    double fromPreutterMs = 0.0, toPreutterMs = 0.0;
    std::vector<float> audioBefore, audioAfter; ///< The junction and its surroundings, mono
    int sampleRate = SynthEngine::kDefaultSampleRate;
};
/// `project` is reduced to its active track. Returns early, with nothing found, when cancelled.
JunctionFix findJunctionFix(const SynthEngine& synth, VoicebankCache& cache, core::Project project, int noteId,
                            const std::atomic<bool>& cancel);

} // namespace utau::audio

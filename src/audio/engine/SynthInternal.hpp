// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Internal pieces of the synthesis engine shared between SynthEngine.cpp (rendering),
// SynthSchedule.cpp (note timing) and SynthFallback.cpp (built-in vowel). Not a public API.
#include "audio/resamplers/Resampler.hpp"
#include "audio/engine/VoicebankCache.hpp"
#include "core/model/PitchCurve.hpp"
#include "core/model/Models.hpp"
#include "core/model/TempoMap.hpp"

#include <memory>
#include <string>
#include <vector>

namespace utau::audio::detail {

/// Pitch offsets (cents, 5 ms steps) for the item of note `noteIndex`, from `startSec` for
/// `durationSec`: pitch bends, portamento into the next note and the note's own vibrato.
std::vector<int> buildPitchCurveCents(const std::vector<core::Note>& sortedNotes, size_t noteIndex,
                                      double startSec, double durationSec, const core::TempoMap& tempo, bool mode2);

/// Formant-synthesized vowel used when no voicebank sample is available for a note.
std::vector<float> synthFallbackVowel(const std::vector<core::Note>& sortedNotes, size_t noteIndex,
                                      double durationSec, const core::TempoMap& tempo, bool mode2,
                                      const core::ParsedFlags& flags, int sampleRate);

/// A "+" note sung as part of the item of the note it extends.
struct TiedPart {
    size_t origIdx = 0;
    double nominalStartSec = 0.0;
};

struct ScheduledNote {
    size_t origIdx = 0;
    std::vector<TiedPart> tied; ///< Notes that extend this one, in order; durSec covers them
    int startTick = 0;
    int endTick = 0;            ///< End of the last note covered
    std::string phoneme;        ///< Lyric being sung: what the next note's transition comes from
    double noteTempo = 120.0; ///< Tempo at the note (the resampler's !tempo flag)
    double nominalStartSec = 0.0;
    double durSec = 0.0;
    double nominalEndSec = 0.0;
    double preutterSec = 0.0;
    double overlapSec = 0.0;
    double effOverlapSec = 0.0;
    double stpExtraMs = 0.0;
    double stretchedLeadMs = 0.0; ///< Preutterance added (or removed) by stretching the sounds
    double actualStartSec = 0.0;
    double actualEndSec = 0.0;
    bool hasNextOverlap = false;
    const core::OtoEntry* oto = nullptr;
    std::shared_ptr<const core::WavData> wav;
    /// Set when the note stretches its consonants or vowel; velocity alone otherwise.
    std::shared_ptr<const core::PhonemeTiming> phonemes;
    bool isFallback = false;
    /// Placed by a phonemizer, with other samples of the same note before or after it.
    bool joinsPrevious = false, joinsNext = false;
    bool ending = false;          ///< Comes after the note's main sample: not the one its timing parameters are for
    int part = 0;                 ///< Which of the note's samples this is: its key in Note::partStretch (0 = main)
    /// A later syllable of a word: on a "+" note, or (`inner`) in the same note as the one before.
    bool continues = false, inner = false;
    bool overlapExplicit = false; ///< VoiceOverlap set on the note (user-defined crossfade)
};

/// Speed of the fixed region from the consonant velocity (2 = twice as long).
double velocityStretch(const core::Note& note);
/// Timing of an entry sung by `note`. Null when the note leaves the sounds at their own length.
/// `part`: which of the note's samples (Note::partStretch), so that each keeps its own lengths.
std::shared_ptr<const core::PhonemeTiming> phonemeTiming(const core::Note& note, const core::OtoEntry& oto,
                                                         VoicebankCache& cache, int part = 0);

/// Pass 1 + 2 of rendering: resolves aliases, preutterance/overlap and the actual
/// start/end of every audible note. Shared by rendering and the UI's transition view.
std::vector<ScheduledNote> buildSchedule(const core::Project& project, const std::vector<core::Note>& sorted,
                                         VoicebankCache& cache, int startTick, double originSec, double minCrossfadeSec);

} // namespace utau::audio::detail

// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/formats/FrqFile.hpp"
#include "core/model/Models.hpp"

#include <string>
#include <vector>

namespace utau::core {

/// How the notes are read from a reference recording.
struct ReferenceOptions {
    int sensitivityPct = 60;     ///< 0..100; higher counts quieter frames as voiced
    double smoothMs = 20.0;      ///< Pitch is taken as the median over this window
    int quantizeTicks = kTicksPerBeat / 4; ///< Note starts and lengths snap to this grid
    int minTicks = kTicksPerBeat / 8;      ///< Shorter notes are discarded
    int octaveShift = 0;         ///< Added to every note, in octaves
};

/// The notes proposed from a reference, not yet in the project.
struct ReferenceResult {
    std::vector<Note> notes;     ///< Sorted by start; lyrics are "a" until assigned
    int pitchPoints = 0;         ///< Voiced frames
    int silentGaps = 0;          ///< Unvoiced stretches of 50 ms or more between notes
    int discarded = 0;           ///< Voiced stretches shorter than minTicks
};

/// Notes from a per-frame F0 track. `bpm` converts the frames to ticks.
ReferenceResult extractReferenceNotes(const FrqData& frq, int sampleRate, double bpm,
                                      const ReferenceOptions& options);

/// The syllables of a lyric line: words split by spaces, or each character when there are no spaces
/// (kana, one syllable each).
std::vector<std::string> splitLyricSyllables(const std::string& text);

} // namespace utau::core

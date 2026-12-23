// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/model/Models.hpp"
#include "core/formats/WavFile.hpp"

#include <string>
#include <vector>

namespace utau::core {

enum class PhonemeKind { Vowel, Consonant, Silence };

/// A sound named by an alias ("a k" = vowel "a", consonant "k").
struct PhonemeName {
    PhonemeKind kind = PhonemeKind::Vowel;
    std::string label;
    bool operator==(const PhonemeName&) const = default;
};

/// Sounds of an alias, in order, from its spelling: romaji, kana and Latin phonemes ("s an", "a か",
/// "dja", "- ka"). Neighbouring consonants are one sound. Empty when the spelling is not understood.
std::vector<PhonemeName> phonemesOfAlias(const std::string& alias);

/// The alias without the voicebank's own marks: the longest of `prefixes` it starts with and the longest of
/// `suffixes` it ends with ("S_a ts" with the prefix "S_" is "a ts"). A mark that would leave nothing stays.
std::string aliasWithoutAffixes(const std::string& alias, const std::vector<std::string>& prefixes,
                                const std::vector<std::string>& suffixes);

/// A sound located in a sample.
struct PhonemeSegment {
    PhonemeKind kind = PhonemeKind::Vowel;
    std::string label;
    double startMs = 0.0; ///< From the oto.ini offset
    double endMs = 0.0;
    bool lead = false;    ///< Vowel of the previous note ("a" in "a ka")
};

/// Locates the vowels and consonants of an oto.ini entry in its recording. The alias says which
/// sounds to expect, the audio where they change, and the preutterance is a hint of where the note
/// begins (`usePreutterance`; the boundary still moves to where the sound changes).
std::vector<PhonemeSegment> detectPhonemes(const WavData& wav, const OtoEntry& oto, bool usePreutterance = true);

/// Output time of each point of a sample whose sounds are stretched separately.
class PhonemeTiming {
public:
    struct Point { double outMs = 0.0, sourceMs = 0.0; };

    /// `velocityStretch` applies to the whole fixed region. `consonant` and `vowel` (1 = as recorded)
    /// multiply it in the sounds of their kind; the previous note's vowel keeps its own length.
    PhonemeTiming(const std::vector<PhonemeSegment>& segments, double fixedMs, double velocityStretch,
                  double consonant, double vowel);

    double outAt(double sourceMs) const;
    double sourceAt(double outMs) const;
    /// From (0, 0) to the end of the fixed region, both coordinates increasing.
    const std::vector<Point>& points() const { return m_points; }

private:
    std::vector<Point> m_points;
    double m_velocityStretch = 1.0;
};

} // namespace utau::core

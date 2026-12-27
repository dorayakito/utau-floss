// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// A phonemizer file split into the parts the phonemizer builder edits: name, sounds, spellings and
// formulas. What the builder does not show (other sections, other heading lines) is kept as text,
// so a file read and written again sings the same.

#include <string>
#include <utility>
#include <vector>

namespace utau::core {

struct PhonemizerDraft {
    /// A formula line of [note] or [end], with the comment lines written above it.
    struct Rule {
        std::string line;
        std::string comment; ///< Without the "# ", one line per row; empty when there is none
    };
    std::string name, language, author;
    std::vector<std::string> vowels, consonants;
    struct Letter {
        std::string from, to; ///< "c q" = "k"
        std::string comment;
    };
    std::vector<Letter> letters;
    std::vector<Rule> note, end;
    std::string heading; ///< Other lines before the first section (comments, "dictionary = ...")
    std::string vowelsComment, consonantsComment; ///< Their comment lines, without "# "
    std::string other;    ///< The other sections, as written
    bool portuguese = false; ///< Section names in Portuguese ([vogais], [nota]...)
};

PhonemizerDraft readPhonemizerDraft(const std::string& text);
std::string writePhonemizerDraft(const PhonemizerDraft& draft);

/// The vowels and consonants the aliases of a voicebank seem to use, for the builder to suggest:
/// "a ka", "- k", "ka" give a as a vowel and k as a consonant. Only Latin letters are read.
struct SoundGuess {
    std::vector<std::string> vowels, consonants;
};
SoundGuess guessSounds(const std::vector<std::string>& aliases);

/// The formulas of a ready-made method ("CV", "VCV", "CVVC", "CVC", "VCCV", "VCV+CVVC").
struct PhonemizerMethod {
    std::vector<std::string> note, end;
};
PhonemizerMethod phonemizerMethod(const std::string& id);

} // namespace utau::core

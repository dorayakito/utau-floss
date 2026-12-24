// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Phonemizers written as plain text files: lists of sounds, spellings and formulas that say which
// oto.ini aliases sing a note. The format is documented in docs/phonemizers.md.

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace utau::core {

struct PhonemizerError {
    int line = 0; ///< 1-based; 0 when it is about the whole file
    enum class Kind {
        NoVowels, NoNoteFormulas, UnknownSection, OutsideSection, MissingEquals, EmptySide,
        UnknownPhoneme, UnknownVariable, UnknownCondition, UnknownMap, Brackets, EmptyFormula, LastOptional, TooLarge,
        UnknownDictionary, Repeat
    } kind = Kind::NoVowels;
    std::string text; ///< The piece of the line that was not understood
};

/// How a language's words sound: "hello = hh ah l ow", one per line. Also reads the CMUdict layout
/// ("HELLO  HH AH0 L OW1").
class PhonemizerDictionary {
public:
    explicit PhonemizerDictionary(std::string text);
    PhonemizerDictionary(const PhonemizerDictionary&) = delete;
    PhonemizerDictionary& operator=(const PhonemizerDictionary&) = delete;
    /// Sounds of a word in lower case; empty if it is not there.
    std::string_view find(const std::string& word) const;

private:
    std::string m_text;
    std::vector<std::pair<std::string_view, std::string_view>> m_words; ///< Into m_text, sorted
};

class Phonemizer {
public:
    /// A syllable separated into sounds.
    struct Syllable {
        std::string lyric;
        std::string literal;             ///< "?alias": sung with exactly that alias
        std::vector<std::string> start;  ///< Consonants before the vowel
        std::string vowel;
        std::vector<std::string> finals; ///< Everything after the vowel
        bool endsInVowel = false;
        bool part = false;               ///< One of several syllables of the lyric
        bool empty() const { return start.empty() && vowel.empty(); }
        const std::string& last() const;
    };
    /// A sample to sing. Length 0 takes the timing of the oto.ini.
    struct Sound {
        std::string alias;
        double length = 0.0;
        bool percent = false;  ///< `length` is a percentage of the note, not milliseconds
        bool intoNext = false; ///< Leads into the next note's first sound
    };
    struct Result {
        std::vector<Sound> note; ///< The last one holds the vowel, on the beat
        std::vector<Sound> end;  ///< After the held vowel
        bool hold = false;       ///< No new sample: the previous note goes on through this one
    };
    using Dictionaries = std::function<std::shared_ptr<const PhonemizerDictionary>(const std::string& name)>;

    /// Null if the text has errors, all of them listed in `errors`.
    /// `dictionaries` finds the one named in the file.
    static std::shared_ptr<const Phonemizer> parse(const std::string& text, std::vector<PhonemizerError>& errors,
                                                   const Dictionaries& dictionaries = {});

    const std::string& name() const { return m_name; }

    /// The "language = pt-BR" (or "idioma = pt-BR") line of the file's heading, without reading the
    /// rest: empty when there is none. Menus group the phonemizers by it.
    static std::string languageOf(const std::string& text);

    /// The syllables of a lyric, at least one (which is empty if the lyric is not understood).
    std::vector<Syllable> read(const std::string& lyric) const;
    /// Aliases for `cur`. `prev` and `next` are null when there is silence on that side. `exists`
    /// tells if the voicebank has an alias. An empty Result::note means that no formula fits.
    Result sing(const Syllable* prev, const Syllable& cur, const Syllable* next,
                const std::function<bool(const std::string&)>& exists) const;

private:
    using Strings = std::vector<std::string>;
    using Values = std::unordered_map<std::string, std::string>;
    struct Piece { std::string text; bool variable = false; std::string map; };
    using Alias = std::vector<Piece>;
    struct Item {
        std::vector<Alias> options;
        bool optional = false;
        bool repeat = false; ///< Again for {c2}, {c3}... until a piece is empty
        double length = 0.0;
        bool percent = false;
    };
    struct Condition { std::string variable; bool negated = false; bool hasValues = false; std::set<std::string> values; Strings sameAs; };
    struct Formula { std::vector<Condition> when; std::vector<Item> items; bool hold = false; };
    /// Letters and what must be around them: '_' the edge of the word, '~' a vowel, 0 anything.
    struct Spelling { char before = 0, after = 0; Strings sounds; };

    bool parseFormula(const std::string& line, Formula& out, const std::function<void(PhonemizerError::Kind, std::string)>& fail) const;
    /// Spelling of the letters at `at`; `beforeVowel[i]` tells if a vowel sound starts at byte i.
    const Strings* spellingAt(const std::string& word, size_t at, char before, const std::vector<char>& beforeVowel, size_t& length) const;
    bool spell(const std::string& word, Strings& out) const;
    bool look(const std::string& word, Strings& out) const;
    void readPiece(const std::string& piece, bool alone, Strings& out, bool& understood) const;
    bool isSound(const std::string& s) const { return m_vowels.count(s) || m_consonants.count(s); }
    std::optional<std::vector<Sound>> apply(const std::vector<Formula>& formulas, const Values& values, bool first, bool last,
                             const std::function<bool(const std::string&)>& exists) const;

    std::string m_name;
    std::set<std::string> m_vowels, m_consonants;
    bool m_anyConsonant = false; ///< "*" in [consonants]
    bool m_spacedAliases = false; ///< "spaces = alias": a lyric with a space is an alias already
    std::unordered_map<std::string, std::vector<Spelling>> m_letters;
    std::unordered_map<std::string, Strings> m_words, m_soundNames; ///< m_soundNames: sounds and spellings that need nothing around them
    std::shared_ptr<const PhonemizerDictionary> m_dictionary;
    std::unordered_map<std::string, Strings> m_groups;
    std::map<std::string, std::unordered_map<std::string, std::string>> m_maps;
    size_t m_longest = 0; ///< Longest spelling, in bytes
    std::vector<Formula> m_note, m_end;
};

/// Sounds a phonemizer adds where a phrase ends, by their alias. A breath: "a BR", "a_hh", "a br", "息".
bool isBreathAlias(const std::string& alias);
/// A release into silence: "a R", "a_R", "aR", "a -", "a-". After a closed syllable such an alias
/// also carries the final consonant ("as-"), so it is only a release after an open one.
bool isReleaseAlias(const std::string& alias);
/// A lead-in from silence into a phrase's first consonant: "- k", "-k", "- kl".
bool isPhraseStartAlias(const std::string& alias);

} // namespace utau::core

// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Conversions of a note's lyric for the note menu: kana, romaji, pinyin and hanzi. Lyrics are UTF-8.
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace utau::core {

/// The characters of a UTF-8 text, one string per character.
std::vector<std::string> utf8Characters(std::string_view text);

/// True for hiragana, the long vowel mark and the iteration marks, which a Japanese lyric may use.
bool isHiragana(std::string_view character);

/// The text without what is not hiragana (letters, digits, spaces, katakana, kanji).
std::string keepHiragana(std::string_view text);

/// Hiragana to romaji, syllable by syllable ("きゃ" -> "kya"). Other characters stay.
std::string hiraganaToRomaji(std::string_view text);

/// The readings of the pinyin dictionary (one most common reading per character), both ways.
struct PinyinDictionary {
    std::unordered_map<std::string, std::string> readings; ///< character -> pinyin without tones ("ni")
    std::unordered_map<std::string, std::string> characters; ///< pinyin -> a character with that reading
};

/// Reads the dictionary text: one "character = initial final" line per character, "v" for ü.
PinyinDictionary parsePinyinDictionary(std::string_view text);

/// Characters to pinyin without tones, syllables separated by a space ("你好" -> "ni hao").
/// Characters the dictionary does not know stay.
std::string hanziToPinyin(std::string_view text, const PinyinDictionary& dict);

/// Pinyin to characters: the lyric as one syllable ("ni") gives its character ("你").
/// Accepts "lü" and "lv". Empty if the dictionary has no character for it. Several characters share a
/// reading, so the one the dictionary lists first is used.
std::string pinyinToHanzi(std::string_view text, const PinyinDictionary& dict);

} // namespace utau::core

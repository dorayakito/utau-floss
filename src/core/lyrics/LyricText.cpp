// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/lyrics/LyricText.hpp"

#include "core/lyrics/JapanesePhonemizer.hpp"

#include <algorithm>
#include <cctype>
#include <set>
#include <sstream>

namespace utau::core {

namespace {

/// Length in bytes of the UTF-8 character that starts with `lead`.
size_t utf8Length(unsigned char lead) {
    if (lead < 0x80) return 1;
    if ((lead >> 5) == 0x6) return 2;
    if ((lead >> 4) == 0xE) return 3;
    if ((lead >> 3) == 0x1E) return 4;
    return 1;
}

/// Small kana that join the kana before them into one syllable ("きゃ", "しゅ").
bool isSmallKana(std::string_view character) {
    static const std::set<std::string> small{"ゃ", "ゅ", "ょ", "ぁ", "ぃ", "ぅ", "ぇ", "ぉ"};
    return small.count(std::string(character)) > 0;
}

std::string lowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

} // namespace

std::vector<std::string> utf8Characters(std::string_view text) {
    std::vector<std::string> out;
    for (size_t i = 0; i < text.size();) {
        const size_t len = std::min(utf8Length(static_cast<unsigned char>(text[i])), text.size() - i);
        out.emplace_back(text.substr(i, len));
        i += len;
    }
    return out;
}

bool isHiragana(std::string_view character) {
    // U+3041..U+3096 (hiragana), U+309D..U+309E (iteration marks), U+30FC (long vowel mark, as in ー).
    if (character.size() != 3) return false;
    const auto b0 = static_cast<unsigned char>(character[0]);
    const auto b1 = static_cast<unsigned char>(character[1]);
    const auto b2 = static_cast<unsigned char>(character[2]);
    const unsigned cp = ((b0 & 0x0Fu) << 12) | ((b1 & 0x3Fu) << 6) | (b2 & 0x3Fu);
    return (cp >= 0x3041 && cp <= 0x3096) || (cp >= 0x309D && cp <= 0x309E) || cp == 0x30FC;
}

std::string keepHiragana(std::string_view text) {
    std::string out;
    for (const auto& c : utf8Characters(text)) {
        if (isHiragana(c)) out += c;
    }
    return out;
}

std::string hiraganaToRomaji(std::string_view text) {
    const auto chars = utf8Characters(text);
    std::string out;
    for (size_t i = 0; i < chars.size();) {
        // A syllable can be two characters ("きゃ"): try that first.
        if (i + 1 < chars.size() && isSmallKana(chars[i + 1])) {
            const std::string romaji = kanaToRomaji(chars[i] + chars[i + 1]);
            if (!romaji.empty()) {
                out += romaji;
                i += 2;
                continue;
            }
        }
        const std::string romaji = kanaToRomaji(chars[i]);
        out += romaji.empty() ? chars[i] : romaji;
        ++i;
    }
    return out;
}

PinyinDictionary parsePinyinDictionary(std::string_view text) {
    PinyinDictionary dict;
    std::istringstream in{std::string(text)};
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        const auto eq = line.find(" = ");
        if (eq == std::string::npos) continue;
        const std::string character = line.substr(0, eq);
        // "n v" is initial + final; "ai" has no initial. Without spaces: "nv".
        std::string reading;
        std::istringstream parts(line.substr(eq + 3));
        std::string part;
        while (parts >> part) reading += part;
        if (reading.empty()) continue;
        dict.readings.emplace(character, reading); // the first line of a character wins
        // Pinyin that writes ü as u after j, q, x and y ("xu") and as v ("xv") both find it.
        const std::string key = lowerAscii(reading);
        dict.characters.emplace(key, character);
        if (key.size() >= 2 && std::string("jqxy").find(key[0]) != std::string::npos) {
            std::string alt = key;
            for (char& c : alt) if (c == 'v') c = 'u';
            dict.characters.emplace(alt, character);
        }
    }
    return dict;
}

std::string hanziToPinyin(std::string_view text, const PinyinDictionary& dict) {
    std::string out;
    for (const auto& c : utf8Characters(text)) {
        const auto it = dict.readings.find(c);
        if (it == dict.readings.end()) {
            out += c;
            continue;
        }
        if (!out.empty()) out += ' ';
        out += it->second; // "v" for ü, as the phonemizers read it
    }
    return out;
}

std::string pinyinToHanzi(std::string_view text, const PinyinDictionary& dict) {
    std::string key = lowerAscii(std::string(text));
    // "lü" and "lv" are the same syllable.
    std::string normal;
    for (const auto& c : utf8Characters(key)) normal += (c == "ü" ? std::string("v") : c);
    const auto it = dict.characters.find(normal);
    return it == dict.characters.end() ? std::string() : it->second;
}

} // namespace utau::core

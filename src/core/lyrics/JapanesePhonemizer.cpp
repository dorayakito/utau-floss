// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/lyrics/JapanesePhonemizer.hpp"
#include "core/system/StringUtils.hpp"

#include <unordered_map>
#include <unordered_set>

namespace utau::core {

namespace {

const std::unordered_map<std::string, std::string>& romajiTable() {
    static const std::unordered_map<std::string, std::string> kMap = {
        {"a", "あ"}, {"i", "い"}, {"u", "う"}, {"e", "え"}, {"o", "お"},
        {"ka", "か"}, {"ki", "き"}, {"ku", "く"}, {"ke", "け"}, {"ko", "こ"},
        {"kya", "きゃ"}, {"kyu", "きゅ"}, {"kyo", "きょ"}, {"kye", "きぇ"},
        {"ga", "が"}, {"gi", "ぎ"}, {"gu", "ぐ"}, {"ge", "げ"}, {"go", "ご"},
        {"gya", "ぎゃ"}, {"gyu", "ぎゅ"}, {"gyo", "ぎょ"}, {"gye", "ぎぇ"},
        {"sa", "さ"}, {"si", "し"}, {"shi", "し"}, {"su", "す"}, {"se", "せ"}, {"so", "そ"},
        {"sha", "しゃ"}, {"shu", "しゅ"}, {"sho", "しょ"}, {"she", "しぇ"},
        {"za", "ざ"}, {"zi", "じ"}, {"ji", "じ"}, {"zu", "ず"}, {"ze", "ぜ"}, {"zo", "ぞ"},
        {"ja", "じゃ"}, {"ju", "じゅ"}, {"jo", "じょ"}, {"je", "じぇ"},
        {"jya", "じゃ"}, {"jyu", "じゅ"}, {"jyo", "じょ"},
        {"ta", "た"}, {"ti", "ち"}, {"chi", "ち"}, {"tu", "つ"}, {"tsu", "つ"}, {"te", "て"}, {"to", "と"},
        {"cha", "ちゃ"}, {"chu", "ちゅ"}, {"cho", "ちょ"}, {"che", "ちぇ"},
        {"tsa", "つぁ"}, {"tsi", "つぃ"}, {"tse", "つぇ"}, {"tso", "つぉ"},
        {"da", "だ"}, {"di", "ぢ"}, {"du", "づ"}, {"de", "で"}, {"do", "ど"},
        {"na", "な"}, {"ni", "に"}, {"nu", "ぬ"}, {"ne", "ね"}, {"no", "の"},
        {"nya", "にゃ"}, {"nyu", "にゅ"}, {"nyo", "にょ"}, {"nye", "にぇ"},
        {"ha", "は"}, {"hi", "ひ"}, {"hu", "ふ"}, {"fu", "ふ"}, {"he", "へ"}, {"ho", "ほ"},
        {"hya", "ひゃ"}, {"hyu", "ひゅ"}, {"hyo", "ひょ"}, {"hye", "ひぇ"},
        {"fa", "ふぁ"}, {"fi", "ふぃ"}, {"fe", "ふぇ"}, {"fo", "ふぉ"},
        {"fya", "ふゃ"}, {"fyu", "ふゅ"}, {"fyo", "ふょ"}, {"fye", "ふぇ"},
        {"ba", "ば"}, {"bi", "び"}, {"bu", "ぶ"}, {"be", "べ"}, {"bo", "ぼ"},
        {"bya", "びゃ"}, {"byu", "びゅ"}, {"byo", "びょ"}, {"bye", "びぇ"},
        {"pa", "ぱ"}, {"pi", "ぴ"}, {"pu", "ぷ"}, {"pe", "ぺ"}, {"po", "ぽ"},
        {"pya", "ぴゃ"}, {"pyu", "ぴゅ"}, {"pyo", "ぴょ"}, {"pye", "ぴぇ"},
        {"ma", "ま"}, {"mi", "み"}, {"mu", "む"}, {"me", "め"}, {"mo", "も"},
        {"mya", "みゃ"}, {"myu", "みゅ"}, {"myo", "みょ"}, {"mye", "みぇ"},
        {"ya", "や"}, {"yu", "ゆ"}, {"ye", "いぇ"}, {"yo", "よ"},
        {"ra", "ら"}, {"ri", "り"}, {"ru", "る"}, {"re", "れ"}, {"ro", "ろ"},
        {"rya", "りゃ"}, {"ryu", "りゅ"}, {"ryo", "りょ"}, {"rye", "りぇ"},
        {"wa", "わ"}, {"wi", "うぃ"}, {"we", "うぇ"}, {"wo", "を"},
        {"n", "ん"}, {"nn", "ん"},
        {"va", "ヴぁ"}, {"vi", "ヴぃ"}, {"vu", "ヴ"}, {"ve", "ヴぇ"}, {"vo", "ヴぉ"}
    };
    return kMap;
}

} // namespace

std::string romajiToHiragana(const std::string& input) {
    if (input.empty()) return {};

    // Preserve any existing prefix like "- " or "a "
    std::string prefix;
    std::string core = input;
    const size_t spacePos = input.find(' ');
    if (spacePos != std::string::npos) {
        prefix = input.substr(0, spacePos + 1);
        core = input.substr(spacePos + 1);
    }

    const std::string lower = toLowerAscii(core);
    const auto& tbl = romajiTable();
    if (const auto it = tbl.find(lower); it != tbl.end()) {
        return prefix + it->second;
    }
    return input;
}

std::string kanaToRomaji(const std::string& kana) {
    static const auto table = [] {
        std::unordered_map<std::string, std::string> out;
        for (const auto& [romaji, hira] : romajiTable()) {
            // Other spellings of syllables that are in the table under their usual one.
            static const std::unordered_set<std::string> other{"si", "zi", "ti", "tu", "hu", "jya", "jyu", "jyo", "fye", "nn"};
            if (!other.count(romaji)) out[hira] = romaji;
        }
        // Sounds of foreign words, and kana that sound like another one.
        for (const auto& [hira, romaji] : std::initializer_list<std::pair<const char*, const char*>>{
                 {"ぢ", "ji"}, {"づ", "zu"}, {"てぃ", "tyi"}, {"てぇ", "tye"}, {"てゃ", "tya"}, {"てゅ", "tyu"}, {"てょ", "tyo"},
                 {"でぃ", "dyi"}, {"でぇ", "dye"}, {"でゃ", "dya"}, {"でゅ", "dyu"}, {"でょ", "dyo"}, {"とぅ", "tu"}, {"どぅ", "du"},
                 {"すぃ", "si"}, {"ずぃ", "zi"}, {"うぅ", "wu"}, {"うぉ", "wo"}, {"いぃ", "yi"}, {"ゐ", "wi"}, {"ゑ", "we"}}) {
            out[hira] = romaji;
        }
        return out;
    }();
    std::string hira;
    for (size_t i = 0; i < kana.size(); i += 3) {
        if (i + 2 >= kana.size() || static_cast<unsigned char>(kana[i]) != 0xE3) return {};
        unsigned code = 0x3000u | (static_cast<unsigned char>(kana[i + 1]) & 0x3Fu) << 6 | (static_cast<unsigned char>(kana[i + 2]) & 0x3Fu);
        if (code >= 0x30A1 && code <= 0x30F3) code -= 0x60;
        hira += static_cast<char>(0xE3);
        hira += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
        hira += static_cast<char>(0x80 | (code & 0x3F));
    }
    const auto it = table.find(hira);
    return it == table.end() ? std::string() : it->second;
}

std::string extractTrailingVowel(const std::string& lyric) {
    if (lyric.empty() || lyric == "R" || lyric == "r" || lyric == "-") return {};

    const char last = static_cast<char>(std::tolower(static_cast<unsigned char>(lyric.back())));
    if (last == 'a' || last == 'i' || last == 'u' || last == 'e' || last == 'o' || last == 'n') {
        return std::string(1, last);
    }

    auto endsWith = [&](const char* suf) {
        const size_t len = std::char_traits<char>::length(suf);
        return lyric.size() >= len && lyric.compare(lyric.size() - len, len, suf) == 0;
    };

    for (const char* v : {"ぁ","あ","か","が","さ","ざ","た","だ","な","は","ば","ぱ","ま","ゃ","や","ら","わ","ァ","ア","カ","ガ","サ","ザ","タ","ダ","ナ","ハ","バ","パ","マ","ャ","ヤ","ラ","ワ"}) {
        if (endsWith(v)) return "a";
    }
    for (const char* v : {"ぃ","い","き","ぎ","し","じ","ち","ぢ","に","ひ","び","ぴ","み","り","ゐ","ィ","イ","キ","ギ","シ","ジ","チ","ヂ","ニ","ヒ","ビ","ピ","ミ","リ","ヰ"}) {
        if (endsWith(v)) return "i";
    }
    for (const char* v : {"ぅ","う","く","ぐ","す","ず","つ","づ","ぬ","ふ","ぶ","ぷ","む","ゅ","ゆ","る","ゥ","ウ","ク","グ","ス","ズ","ツ","ヅ","ヌ","フ","ブ","プ","ム","ュ","ユ","ル","ヴ"}) {
        if (endsWith(v)) return "u";
    }
    for (const char* v : {"ぇ","え","け","げ","せ","ぜ","て","で","ね","へ","べ","ぺ","め","れ","ゑ","ェ","エ","ケ","ゲ","セ","ゼ","テ","デ","ネ","ヘ","ベ","ペ","メ","レ","ヱ"}) {
        if (endsWith(v)) return "e";
    }
    for (const char* v : {"ぉ","お","こ","ご","そ","ぞ","と","ど","の","ほ","ぼ","ぽ","も","ょ","よ","ろ","を","ォ","オ","コ","ゴ","ソ","ゾ","ト","ド","ノ","ホ","ボ","ポ","モ","ョ","ヨ","ロ","ヲ"}) {
        if (endsWith(v)) return "o";
    }
    if (endsWith("ん") || endsWith("ン")) return "n";
    return {};
}

std::string syllableConsonant(const std::string& lyric) {
    std::string core = lyric;
    if (core.rfind("- ", 0) == 0) core = core.substr(2);
    if (core.empty() || core == "R" || core == "r" || core == "+" || core == "-") return {};

    std::string romaji = toLowerAscii(core);
    if (romaji.find_first_not_of("abcdefghijklmnopqrstuvwxyz") != std::string::npos) {
        // Hiragana: reverse lookup, preferring the longer Hepburn-style spelling ("shi" over "si").
        romaji.clear();
        for (const auto& [rom, hira] : romajiTable()) {
            if (hira == core && rom.size() > romaji.size()) romaji = rom;
        }
        if (romaji.empty()) return {};
    }

    if (romaji.size() < 2 || romaji == "nn") return {};
    const char last = romaji.back();
    if (last == 'a' || last == 'i' || last == 'u' || last == 'e' || last == 'o') {
        romaji.pop_back();
    } else {
        return {};
    }
    if (romaji.empty() || romaji == "n") return {};
    return romaji;
}

std::vector<std::string> buildJapaneseAliasCandidates(const std::string& lyric,
                                                      const std::string& prevLyric) {
    std::vector<std::string> candidates;
    if (lyric.empty()) return candidates;

    const std::string hira = romajiToHiragana(lyric);
    const std::string prevVow = extractTrailingVowel(prevLyric);

    auto pushUnique = [&](const std::string& s) {
        if (s.empty()) return;
        for (const auto& existing : candidates) {
            if (existing == s) return;
        }
        candidates.push_back(s);
    };

    if (lyric.find(' ') == std::string::npos) {
        if (!prevVow.empty()) {
            // VCV with previous vowel (Hiragana first, then Romaji)
            pushUnique(prevVow + " " + hira);
            pushUnique(prevVow + " " + lyric);
            pushUnique("* " + hira);
            pushUnique("* " + lyric);
        } else {
            // Phrase-start VCV
            pushUnique("- " + hira);
            pushUnique("- " + lyric);
        }
    }

    // Direct CV / explicit alias (Hiragana first, then raw)
    pushUnique(hira);
    pushUnique(lyric);

    if (lyric.rfind("- ", 0) == 0) {
        const std::string stripped = lyric.substr(2);
        pushUnique(romajiToHiragana(stripped));
        pushUnique(stripped);
    }

    return candidates;
}

} // namespace utau::core

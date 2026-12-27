// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// LRC lyrics and SRT subtitles: words and times become notes to be tuned, all at the same pitch.
#include "core/formats/ProjectImport.hpp"
#include "core/formats/import/ImportCommon.hpp"

#include "core/formats/Encoding.hpp"
#include "core/lyrics/LyricText.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace utau::core {

using namespace importdetail;

namespace {

constexpr double kLongestGuess = 1.0; ///< Seconds a syllable may last when the file does not say where the line ends

struct Cue {
    double start = 0.0;
    std::optional<double> end; ///< As the file says; none: up to the next cue, within kLongestGuess a syllable
    std::string text;
};

std::string trimmed(const std::string& s) {
    const auto a = s.find_first_not_of(" \t\r\n");
    return a == std::string::npos ? std::string() : s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}

std::vector<std::string> linesOf(const std::string& text) {
    std::vector<std::string> out{""};
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\r' && i + 1 < text.size() && text[i + 1] == '\n') continue;
        if (text[i] == '\n' || text[i] == '\r') out.emplace_back();
        else out.back() += text[i];
    }
    return out;
}

/// "mm:ss.xx", "hh:mm:ss,mmm" and the like in seconds; none when it is not a time.
std::optional<double> clockOf(const std::string& raw) {
    const std::string s = trimmed(raw);
    double total = 0.0, field = 0.0, unit = 0.0; // unit > 0: inside the decimals
    int colons = 0, digits = 0;
    for (char c : s) {
        if (c >= '0' && c <= '9') {
            ++digits;
            if (unit > 0.0) { field += (c - '0') * unit; unit /= 10.0; }
            else field = field * 10.0 + (c - '0');
        } else if (c == ':' && digits > 0 && unit == 0.0) {
            total = (total + field) * 60.0;
            field = 0.0;
            digits = 0;
            ++colons;
        } else if ((c == '.' || c == ',') && digits > 0 && unit == 0.0) {
            unit = 0.1;
        } else {
            return std::nullopt;
        }
    }
    if (colons < 1 || colons > 2 || digits == 0) return std::nullopt;
    return total + field;
}

bool isOneOf(std::string_view c, std::initializer_list<const char*> list) {
    return std::any_of(list.begin(), list.end(), [c](const char* x) { return c == x; });
}

/// Kana, kanji and hangul: written without spaces, each character is a syllable.
bool standsAlone(std::string_view c) {
    if (c.size() < 3) return false;
    const auto b = [c](size_t i) { return static_cast<unsigned char>(c[i]); };
    if (c.size() == 4) return b(0) == 0xF0 && b(1) >= 0xA0; // the rarer kanji
    const int code = (b(0) & 0x0F) << 12 | (b(1) & 0x3F) << 6 | (b(2) & 0x3F);
    return (code >= 0x3041 && code <= 0x30FF) || (code >= 0x3400 && code <= 0x9FFF) || (code >= 0xAC00 && code <= 0xD7A3);
}

/// What is sung in a line, a note each: words as written, CJK by character (small kana with the one before,
/// the long mark as a held note).
std::vector<std::string> syllablesOf(const std::string& line) {
    std::vector<std::string> out;
    std::string word;
    const auto flush = [&] {
        while (!word.empty() && (word.front() == '\'' || word.front() == '-')) word.erase(0, 1);
        while (!word.empty() && (word.back() == '\'' || word.back() == '-')) word.pop_back();
        // "R" alone would be a rest.
        if (!word.empty()) out.push_back(word == "R" || word == "r" ? "a" : word);
        word.clear();
    };
    for (const std::string& c : utf8Characters(line)) {
        const bool mark = c.size() == 1 && !std::isalnum(static_cast<unsigned char>(c[0])) && c[0] != '\'' && c[0] != '-';
        if (mark || isOneOf(c, {"\u00A0", "\u3000", "、", "。", "・", "「", "」", "『", "』", "！", "？", "，", "：", "（", "）", "〜", "～",
                                "…", "♪", "♫", "“", "”", "‘", "–", "—", "¿", "¡", "«", "»"})) {
            flush();
        } else if (c == "’") {
            word += '\'';
        } else if (standsAlone(c)) {
            flush();
            if (isOneOf(c, {"ゃ", "ゅ", "ょ", "ぁ", "ぃ", "ぅ", "ぇ", "ぉ", "ャ", "ュ", "ョ", "ァ", "ィ", "ゥ", "ェ", "ォ"}) && !out.empty()) out.back() += c;
            else if (c == "ー" && !out.empty()) out.push_back("+");
            else if (c != "ー") out.push_back(c);
        } else {
            word += c;
        }
    }
    flush();
    return out;
}

std::string withoutTags(const std::string& s) {
    std::string out;
    char closing = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        if (closing) { if (s[i] == closing) closing = 0; }
        else if (s[i] == '<' && s.find('>', i) != std::string::npos) closing = '>';
        else if (s[i] == '{' && i + 1 < s.size() && s[i + 1] == '\\' && s.find('}', i) != std::string::npos) closing = '}';
        else out += s[i];
    }
    return out;
}

bool finishLyrics(const std::string& filePath, std::vector<Cue> cues, ProjectImport& out, std::string& error) {
    std::stable_sort(cues.begin(), cues.end(), [](const Cue& a, const Cue& b) { return a.start < b.start; });
    constexpr double kTicksPerSecond = kTicksPerBeat * 2.0; // 120 bpm
    std::vector<JsonLayer> layers(1);
    layers[0].name = "Lyrics";
    layers[0].ownGlide = true;
    bool sameTime = false;
    double lastStart = -1.0;
    for (size_t i = 0; i < cues.size(); ++i) {
        const auto syllables = syllablesOf(cues[i].text);
        if (syllables.empty()) continue;
        if (cues[i].start == lastStart) { sameTime = true; continue; } // a translation under the line
        lastStart = cues[i].start;
        const double count = static_cast<double>(syllables.size());
        double end = cues[i].end.value_or(cues[i].start + kLongestGuess * count);
        for (size_t k = i + 1; k < cues.size(); ++k) {
            if (cues[k].start == cues[i].start) continue;
            // A mark with no text is where the line ends.
            end = cues[k].text.empty() && !cues[i].end ? cues[k].start : std::min(end, cues[k].start);
            break;
        }
        const double each = (end - cues[i].start) / count;
        for (size_t s = 0; s < syllables.size(); ++s) {
            const int from = tickOf((cues[i].start + each * static_cast<double>(s)) * kTicksPerSecond);
            const int to = tickOf((cues[i].start + each * static_cast<double>(s + 1)) * kTicksPerSecond);
            layers[0].notes.push_back(jsonNote(from, to - from, 60, syllables[s]));
        }
    }
    if (!finishJsonImport(filePath, {{0.0, 120.0}}, layers, out, error)) {
        error = "The file has no lyrics with times";
        return false;
    }
    out.warnings.push_back("Lyric files have no melody: every note is a C4, at 120 bpm, and each line's time is shared equally by its words.");
    if (sameTime) out.warnings.push_back("Of the lines at the same time, only the first was imported.");
    return true;
}

} // namespace

bool importLrc(const std::string& filePath, ProjectImport& out, std::string& error) {
    std::string raw;
    if (!readFile(filePath, raw, error)) return false;
    std::vector<Cue> cues;
    double offset = 0.0;
    for (const std::string& full : linesOf(toUtf8(raw))) {
        std::string line = trimmed(full);
        std::vector<double> times;
        while (!line.empty() && line.front() == '[') {
            const size_t close = line.find(']');
            if (close == std::string::npos) break;
            const std::string tag = line.substr(1, close - 1);
            const auto time = clockOf(tag);
            if (time) times.push_back(*time);
            else if (tag.rfind("offset:", 0) == 0) offset = numberOf(tag.substr(tag.find_first_not_of("+ ", 7) == std::string::npos ? tag.size() : tag.find_first_not_of("+ ", 7)), 0.0) / 1000.0;
            else if (times.empty()) { line.clear(); break; } // [ar:...], [ti:...]
            else break;
            line = trimmed(line.substr(close + 1));
        }
        if (times.empty()) continue;
        // Enhanced LRC: "<mm:ss.xx>" before each word.
        std::vector<Cue> words{{times.front(), std::nullopt, ""}};
        bool timed = false;
        for (size_t i = 0; i < line.size(); ++i) {
            const size_t close = line[i] == '<' ? line.find('>', i) : std::string::npos;
            const auto time = close == std::string::npos ? std::nullopt : clockOf(line.substr(i + 1, close - i - 1));
            if (!time) { words.back().text += line[i]; continue; }
            timed = true;
            if (trimmed(words.back().text).empty()) words.back().start = *time;
            else words.push_back({*time, std::nullopt, ""});
            i = close;
        }
        for (const double t : times) {
            for (const Cue& w : words) {
                cues.push_back({timed ? w.start + (t - times.front()) : t, std::nullopt, trimmed(w.text)});
            }
        }
    }
    // A positive offset shows the lyrics sooner.
    for (Cue& c : cues) c.start = std::max(0.0, c.start - offset);
    return finishLyrics(filePath, std::move(cues), out, error);
}

bool importSrt(const std::string& filePath, ProjectImport& out, std::string& error) {
    std::string raw;
    if (!readFile(filePath, raw, error)) return false;
    std::vector<Cue> cues;
    bool inside = false;
    for (const std::string& full : linesOf(toUtf8(raw))) {
        const std::string line = trimmed(full);
        const size_t arrow = line.find("-->");
        if (arrow != std::string::npos) {
            // Some files put the position after the end time.
            const std::string right = trimmed(line.substr(arrow + 3));
            const auto start = clockOf(line.substr(0, arrow)), end = clockOf(right.substr(0, right.find(' ')));
            inside = start && end && *end > *start;
            if (inside) cues.push_back({*start, *end, ""});
        } else if (line.empty()) {
            inside = false;
        } else if (inside) {
            cues.back().text += (cues.back().text.empty() ? "" : " ") + withoutTags(line);
        }
    }
    return finishLyrics(filePath, std::move(cues), out, error);
}

} // namespace utau::core

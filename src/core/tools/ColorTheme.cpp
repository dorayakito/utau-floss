// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/tools/ColorTheme.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace utau::core {

namespace {

std::string trim(const std::string& s) {
    size_t b = 0, e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

bool isAscii(const std::string& s) {
    return std::all_of(s.begin(), s.end(), [](char c) { return static_cast<unsigned char>(c) < 0x80; });
}

std::vector<std::string> splitLines(const std::string& text) {
    std::vector<std::string> lines;
    std::string cur;
    for (char c : text) {
        if (c == '\n') {
            if (!cur.empty() && cur.back() == '\r') cur.pop_back();
            lines.push_back(cur);
            cur.clear();
        } else {
            cur += c;
        }
    }
    if (!cur.empty()) {
        if (cur.back() == '\r') cur.pop_back();
        lines.push_back(cur);
    }
    return lines;
}

bool isKnownKey(const std::string& key) {
    for (const auto& k : utauColorKeys()) if (key == k.key) return true;
    for (const auto& k : extensionColorKeys()) if (key == k.key) return true;
    for (const auto& k : interfaceColorKeys()) if (key == k.key) return true;
    return false;
}

ColorTheme themeFromTable(const std::string& name, std::initializer_list<std::pair<const char*, uint32_t>> table) {
    ColorTheme t;
    t.name = name;
    for (const auto& [key, rgb] : table) t.colors[key] = rgb;
    return t;
}

/// The colors a built-in theme is made of. What is missing is worked out from them.
struct ThemeSeed {
    const char* name;
    uint32_t window, toolbar, panel, text, dim, accent;
    uint32_t row, blackRow, blackKey;
    uint32_t note, selected, pitch;
    uint32_t bar, beat;
};

ColorTheme fromSeed(const ThemeSeed& s) {
    const bool dark = contrastRatio(s.window, 0xFFFFFF) > contrastRatio(s.window, 0x000000);
    const uint32_t rest = blend(s.dim, s.row, 0.4);
    ColorTheme t = themeFromTable(s.name, {
        {"COLOR_PIANO1", dark ? blend(s.panel, 0xFFFFFF, 0.14) : s.row}, {"COLOR_PIANO2", s.blackKey},
        {"COLOR_ROLL1", s.row}, {"COLOR_ROLL2", s.blackRow}, {"COLOR_SHADOW", blend(s.blackRow, s.text, 0.08)},
        {"COLOR_SEPA1", s.bar}, {"COLOR_SEPA2", s.beat},
        {"COLOR_BACK", s.window}, {"COLOR_FORE", s.text},
        {"COLOR_NOTE_NOR", s.note}, {"COLOR_NOTE_TOP", s.selected}, {"COLOR_NOTE_SEL", s.selected},
        {"COLOR_NOTE_TNOR", s.text}, {"COLOR_NOTE_TTOP", s.text}, {"COLOR_NOTE_TSEL", s.text},
        {"COLOR_NOTE_RNOR", rest}, {"COLOR_NOTE_RTOP", blend(rest, s.selected, 0.5)}, {"COLOR_NOTE_RSEL", blend(rest, s.selected, 0.4)},
        {"COLOR_PTCH_NOR", s.pitch}, {"COLOR_PTCH_SEL", s.pitch},
        {"COLOR_TEMPO_ALL", s.accent}, {"COLOR_TEMPO_NOR", s.accent},
        {"UTAURT_CANVAS", blend(s.window, s.panel, 0.5)}, {"UTAURT_PANEL", s.panel},
        {"UTAURT_LANE_BACK", blend(s.row, s.panel, 0.25)}, {"UTAURT_LANE_LINE", blend(s.panel, s.text, 0.1)},
        {"UTAURT_WINDOW", s.window}, {"UTAURT_TOOLBAR", s.toolbar},
        {"UTAURT_TEXT", s.text}, {"UTAURT_DIM_TEXT", s.dim}, {"UTAURT_ACCENT", s.accent},
    });
    t.darkInterface = dark;
    return t;
}

} // namespace

const std::vector<ColorKeyInfo>& utauColorKeys() {
    // Defaults are legacy UTAU's standard colors (標準配色), converted to 0xRRGGBB.
    static const std::vector<ColorKeyInfo> keys = {
        {"COLOR_PIANO1", "White key", 0xFFFFFF},
        {"COLOR_PIANO2", "Black key", 0x404040},
        {"COLOR_ROLL1", "Piano roll row (white key)", 0xFFFFFF},
        {"COLOR_ROLL2", "Piano roll row (black key)", 0xE0E0E0},
        {"COLOR_SHADOW", "Piano roll row divider", 0x808080},
        {"COLOR_SEPA1", "Measure line", 0xFF40FF},
        {"COLOR_SEPA2", "Quarter note line", 0x8080FF},
        {"COLOR_BACK", "Measure background", 0xFFFFFF},
        {"COLOR_FORE", "Measure / octave text", 0x000000},
        {"COLOR_NOTE_NOR", "Note", 0x00C0FF},
        {"COLOR_NOTE_TOP", "Note (first of selection)", 0xFF80FF},
        {"COLOR_NOTE_SEL", "Note (selected)", 0xFF40FF},
        {"COLOR_NOTE_TNOR", "Note text", 0x000000},
        {"COLOR_NOTE_TTOP", "Note text (first of selection)", 0x000080},
        {"COLOR_NOTE_TSEL", "Note text (selected)", 0x000080},
        {"COLOR_NOTE_RNOR", "Rest", 0xFFFFFF},
        {"COLOR_NOTE_RTOP", "Rest (first of selection)", 0xC0C0C0},
        {"COLOR_NOTE_RSEL", "Rest (selected)", 0x808080},
        {"COLOR_PTCH_NOR", "Pitch line", 0x0000FF},
        {"COLOR_PTCH_SEL", "Pitch line (selected)", 0xFF0000},
        {"COLOR_TEMPO_ALL", "Initial tempo text", 0x0000FF},
        {"COLOR_TEMPO_NOR", "Tempo change text", 0xFF0000},
    };
    return keys;
}

const std::vector<ColorKeyInfo>& extensionColorKeys() {
    // Defaults follow a light UTAU look, so an imported UTAU theme gets sensible lanes.
    static const std::vector<ColorKeyInfo> keys = {
        {"UTAURT_CANVAS", "Window canvas", 0xEBEEF2},
        {"UTAURT_PANEL", "Lane label panel", 0xE4E7EC},
        {"UTAURT_LANE_BACK", "Parameter lane background", 0xF0F3F7},
        {"UTAURT_LANE_LINE", "Parameter lane guide lines", 0xD0D7E0},
        {"UTAURT_LANE_TEXT", "Parameter lane text", 0x28303A},
        {"UTAURT_LANE_VALUE", "Parameter lane values", 0x007FAE},
        {"UTAURT_CROSSFADE", "Crossfades", 0x33698A},
        {"UTAURT_VOWEL", "Vowels", 0xA9D8EA},
        {"UTAURT_CONSONANT", "Consonants", 0xF2C27A},
        {"UTAURT_WAVE", "Waveform", 0x2386A8},
        {"UTAURT_WAVE_SEL", "Waveform (selected)", 0xB0278C},
    };
    return keys;
}

const std::vector<ColorKeyInfo>& interfaceColorKeys() {
    static const std::vector<ColorKeyInfo> keys = {
        {"UTAURT_WINDOW", "Window and menus", 0xF6F8FA},
        {"UTAURT_TOOLBAR", "Toolbar", 0xE0E0E0},
        {"UTAURT_CONTROL", "Buttons", 0xFBFCFD},
        {"UTAURT_FIELD", "Text fields and lists", 0xFFFFFF},
        {"UTAURT_TEXT", "Window text", 0x232832},
        {"UTAURT_DIM_TEXT", "Secondary text", 0x56606E},
        {"UTAURT_ACCENT", "Highlight", 0x2855BE},
    };
    return keys;
}

uint32_t blend(uint32_t a, uint32_t b, double t) {
    uint32_t out = 0;
    for (int shift : {16, 8, 0}) {
        const double x = (a >> shift) & 0xFF, y = (b >> shift) & 0xFF;
        out |= static_cast<uint32_t>(std::lround(x + (y - x) * t)) << shift;
    }
    return out;
}

double colorDistance(uint32_t a, uint32_t b) {
    double sum = 0.0;
    for (int shift : {16, 8, 0}) {
        const double d = static_cast<double>((a >> shift) & 0xFF) - static_cast<double>((b >> shift) & 0xFF);
        sum += d * d;
    }
    return std::sqrt(sum);
}

double contrastRatio(uint32_t a, uint32_t b) {
    const auto luminance = [](uint32_t rgb) {
        const auto channel = [&](int shift) {
            const double v = ((rgb >> shift) & 0xFF) / 255.0;
            return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
        };
        return 0.2126 * channel(16) + 0.7152 * channel(8) + 0.0722 * channel(0);
    };
    const double x = luminance(a) + 0.05, y = luminance(b) + 0.05;
    return std::max(x, y) / std::min(x, y);
}

uint32_t readableOn(uint32_t color, uint32_t back, double ratio) {
    const uint32_t end = contrastRatio(0xFFFFFF, back) > contrastRatio(0x000000, back) ? 0xFFFFFF : 0x000000;
    for (int step = 0; step < 20; ++step) {
        const uint32_t c = blend(color, end, step / 20.0);
        if (contrastRatio(c, back) >= ratio) return c;
    }
    return end;
}

uint32_t ColorTheme::color(const std::string& key) const {
    if (const auto v = find(key)) return *v;
    for (const auto& k : utauColorKeys()) if (key == k.key) return k.utauDefault;
    const auto isDark = [](uint32_t c) { return contrastRatio(c, 0xFFFFFF) > contrastRatio(c, 0x000000); };
    // The window follows the ruler, and the lanes the rows of the piano roll.
    const uint32_t window = key == "UTAURT_WINDOW" ? color("COLOR_BACK") : color("UTAURT_WINDOW");
    if (key == "UTAURT_WINDOW") return window;
    if (key == "UTAURT_TEXT") return readableOn(color("COLOR_FORE"), window, 7.0);
    if (key == "UTAURT_DIM_TEXT") return readableOn(blend(color("UTAURT_TEXT"), window, 0.25), window, 5.0);
    if (key == "UTAURT_ACCENT") return readableOn(color("COLOR_TEMPO_ALL"), window, 3.0);
    if (key == "UTAURT_CONTROL") return blend(window, 0xFFFFFF, isDark(window) ? 0.08 : 0.6);
    if (key == "UTAURT_FIELD") return isDark(window) ? blend(window, 0x000000, 0.25) : blend(window, 0xFFFFFF, 0.85);
    if (key == "UTAURT_PANEL") return blend(window, color("UTAURT_TEXT"), 0.08);
    if (key == "UTAURT_TOOLBAR") return blend(color("UTAURT_PANEL"), color("COLOR_NOTE_NOR"), 0.2);

    if (key == "UTAURT_CANVAS") return color("COLOR_ROLL2");
    if (key == "UTAURT_LANE_LINE") return color("COLOR_SHADOW");
    const uint32_t lane = key == "UTAURT_LANE_BACK" ? color("COLOR_ROLL1") : color("UTAURT_LANE_BACK");
    if (key == "UTAURT_LANE_BACK") return lane;
    const uint32_t far = isDark(lane) ? 0xFFFFFF : 0x000000;
    if (key == "UTAURT_LANE_TEXT") return readableOn(color("COLOR_FORE"), lane, 4.5);
    if (key == "UTAURT_LANE_VALUE") return readableOn(blend(color("COLOR_NOTE_NOR"), far, 0.15), lane, 3.0);
    if (key == "UTAURT_CROSSFADE") return readableOn(blend(color("UTAURT_LANE_VALUE"), color("UTAURT_LANE_TEXT"), 0.3), lane, 3.0);
    if (key == "UTAURT_VOWEL") return blend(color("COLOR_NOTE_NOR"), lane, 0.62);
    if (key == "UTAURT_CONSONANT") {
        // Orange, unless the notes (and so the vowels) already are.
        const uint32_t orange = isDark(lane) ? 0x8A6230 : 0xF2C27A;
        return colorDistance(orange, color("UTAURT_VOWEL")) >= 70.0 ? orange : blend(color("COLOR_NOTE_SEL"), lane, 0.5);
    }
    if (key == "UTAURT_WAVE") return blend(color("COLOR_NOTE_NOR"), far, 0.2);
    if (key == "UTAURT_WAVE_SEL") return blend(color("COLOR_NOTE_SEL"), far, 0.2);
    return 0;
}

bool ColorTheme::isDark() const {
    const uint32_t window = color("UTAURT_WINDOW");
    return contrastRatio(window, 0xFFFFFF) > contrastRatio(window, 0x000000);
}

std::optional<uint32_t> ColorTheme::find(const std::string& key) const {
    const auto it = colors.find(key);
    if (it == colors.end()) return std::nullopt;
    return it->second;
}

std::optional<uint32_t> parseVbColor(const std::string& raw) {
    const std::string text = trim(raw);
    bool bgr = true;
    std::string digits;
    if (text.size() > 2 && text[0] == '&' && (text[1] == 'H' || text[1] == 'h')) {
        digits = text.substr(2);
    } else if (text.size() > 1 && text[0] == '#') {
        digits = text.substr(1);
        bgr = false;
    } else {
        return std::nullopt;
    }
    if (digits.empty() || digits.size() > 6) return std::nullopt;
    for (char c : digits) if (!std::isxdigit(static_cast<unsigned char>(c))) return std::nullopt;
    const uint32_t v = static_cast<uint32_t>(std::stoul(digits, nullptr, 16));
    if (!bgr) return v;
    // VB colors are 0x00BBGGRR: swap to 0xRRGGBB.
    return ((v & 0xFF) << 16) | (v & 0xFF00) | ((v >> 16) & 0xFF);
}

std::string formatVbColor(uint32_t rgb) {
    const uint32_t bgr = ((rgb & 0xFF) << 16) | (rgb & 0xFF00) | ((rgb >> 16) & 0xFF);
    char buf[16];
    std::snprintf(buf, sizeof(buf), "&H%06X", bgr & 0xFFFFFF);
    return buf;
}

std::vector<ColorTheme> builtinColorThemes() {
    ColorTheme utauRt = themeFromTable("UTAU-RT", {
        {"COLOR_PIANO1", 0xF8F9FB}, {"COLOR_PIANO2", 0x444A52},
        {"COLOR_ROLL1", 0xF8FAFC}, {"COLOR_ROLL2", 0xE8ECF1}, {"COLOR_SHADOW", 0xDCE2E8},
        {"COLOR_SEPA1", 0xE141C8}, {"COLOR_SEPA2", 0xA8BEE2},
        {"COLOR_BACK", 0xF6F8FA}, {"COLOR_FORE", 0x232832},
        {"COLOR_NOTE_NOR", 0x00A5E1}, {"COLOR_NOTE_TOP", 0xE11EAF}, {"COLOR_NOTE_SEL", 0xE11EAF},
        {"COLOR_NOTE_TNOR", 0x0F1928}, {"COLOR_NOTE_TTOP", 0x0F1928}, {"COLOR_NOTE_TSEL", 0x0F1928},
        {"COLOR_NOTE_RNOR", 0x96A0AF}, {"COLOR_NOTE_RTOP", 0xBE78AA}, {"COLOR_NOTE_RSEL", 0xBE78AA},
        {"COLOR_PTCH_NOR", 0xD7412D}, {"COLOR_PTCH_SEL", 0xD7412D},
        {"COLOR_TEMPO_ALL", 0x2855BE}, {"COLOR_TEMPO_NOR", 0x2855BE},
        {"UTAURT_CANVAS", 0xEBEEF2}, {"UTAURT_PANEL", 0xE4E7EC},
        {"UTAURT_LANE_BACK", 0xF0F3F7}, {"UTAURT_LANE_LINE", 0xD0D7E0}, {"UTAURT_LANE_TEXT", 0x28303A},
    });
    for (const auto* keys : {&extensionColorKeys(), &interfaceColorKeys()}) {
        for (const auto& k : *keys) utauRt.colors[k.key] = k.utauDefault;
    }

    ColorTheme standard;
    standard.name = "UTAU Standard";
    for (const auto& k : utauColorKeys()) standard.colors[k.key] = k.utauDefault;
    for (const auto& [key, rgb] : std::initializer_list<std::pair<const char*, uint32_t>>{
             {"UTAURT_WINDOW", 0xF0F0F0}, {"UTAURT_PANEL", 0xE2E2E2}, {"UTAURT_TOOLBAR", 0xC3D3EA},
             {"UTAURT_ACCENT", 0x1F4FD0}, {"UTAURT_LANE_LINE", 0xD0D0D0}}) {
        standard.colors[key] = rgb;
    }

    ColorTheme dark = themeFromTable("Dark", {
        {"COLOR_PIANO1", 0x3A3E46}, {"COLOR_PIANO2", 0x1C1E23},
        {"COLOR_ROLL1", 0x282B31}, {"COLOR_ROLL2", 0x212429}, {"COLOR_SHADOW", 0x32363D},
        {"COLOR_SEPA1", 0xC850BE}, {"COLOR_SEPA2", 0x464E5C},
        {"COLOR_BACK", 0x1E2025}, {"COLOR_FORE", 0xD2D7DE},
        {"COLOR_NOTE_NOR", 0x40AAEB}, {"COLOR_NOTE_TOP", 0xFF78D2}, {"COLOR_NOTE_SEL", 0xEB5ABE},
        {"COLOR_NOTE_TNOR", 0xEBF0F5}, {"COLOR_NOTE_TTOP", 0xFFFFFF}, {"COLOR_NOTE_TSEL", 0xFFFFFF},
        {"COLOR_NOTE_RNOR", 0x5A5F69}, {"COLOR_NOTE_RTOP", 0x8C8C96}, {"COLOR_NOTE_RSEL", 0x787882},
        {"COLOR_PTCH_NOR", 0xFF6E5A}, {"COLOR_PTCH_SEL", 0xFFC850},
        {"COLOR_TEMPO_ALL", 0x78AAFF}, {"COLOR_TEMPO_NOR", 0xFFAA50},
        {"UTAURT_CANVAS", 0x181A1E}, {"UTAURT_PANEL", 0x24272D},
        {"UTAURT_LANE_BACK", 0x1E2126}, {"UTAURT_LANE_LINE", 0x3A3F48}, {"UTAURT_LANE_TEXT", 0xC8CED6},
    });
    for (const auto& [key, rgb] : std::initializer_list<std::pair<const char*, uint32_t>>{
             {"UTAURT_WINDOW", 0x22252A}, {"UTAURT_TOOLBAR", 0x363A42}, {"UTAURT_CONTROL", 0x32363D},
             {"UTAURT_FIELD", 0x1A1C20}, {"UTAURT_TEXT", 0xDDE2E8}, {"UTAURT_DIM_TEXT", 0xA3ABB6}, {"UTAURT_ACCENT", 0x5B9BFF}}) {
        dark.colors[key] = rgb;
    }
    dark.darkInterface = true;

    // Light themes first, then the dark ones: the lists show them in two groups.
    std::vector<ColorTheme> themes = {utauRt, standard};
    static constexpr ThemeSeed kSeeds[] = {
        // name, window, toolbar, panel, text, dim, accent, | rows, keys, | note, selected, pitch, | bar, beat
        {"Sakura",        0xFFF6F9, 0xF6C3D5, 0xFBE3EB, 0x3B1F2B, 0x7A4F61, 0xC2306E, 0xFFFBFC, 0xFBEAF0, 0x6B4454, 0xF06C9B, 0x8A4FD0, 0x7A2E9E, 0xD63C7C, 0xF0B4CB},
        {"Matcha",        0xF6FAF1, 0xC2DBA9, 0xE2EDD5, 0x22301C, 0x52643F, 0x3F7A2E, 0xFBFDF8, 0xEBF3E2, 0x45543A, 0x6DB33F, 0xD9822B, 0xB5442A, 0x4F8F3A, 0xB9D6A3},
        {"Lavender",      0xF8F6FE, 0xCFC4F0, 0xE7E1F8, 0x2A2440, 0x5E5580, 0x6A48C8, 0xFCFBFF, 0xEFEBFB, 0x4C4468, 0x8F72E8, 0xE0559B, 0xC93A5B, 0x7A52D9, 0xC6B8EF},
        {"Sky",           0xF3F9FE, 0xAFD6F2, 0xDCEBF7, 0x16293A, 0x46607A, 0x1769B5, 0xFAFDFF, 0xE6F1FA, 0x3B5268, 0x2E9BE6, 0xF0803C, 0xD0402E, 0x1F7FCB, 0xA9CFEC},
        {"Paper",         0xFAF5E9, 0xDFCDA6, 0xEFE5CE, 0x3A2E1E, 0x6E5B40, 0x9A5518, 0xFDFAF2, 0xF3EBDA, 0x584A38, 0xC98A3C, 0x3F7F93, 0xA83A26, 0xB0692A, 0xDCC79E},
        {"Peach",         0xFFF7F1, 0xF7CDAE, 0xFBE7D8, 0x3A2418, 0x74533F, 0xB8501A, 0xFFFCF9, 0xF8ECE2, 0x64483A, 0xF28C52, 0x4C8FD6, 0x9A3D8C, 0xD4632A, 0xEFC3A3},
        {"Mint",          0xF2FBF8, 0xA9E2D2, 0xD9F1EA, 0x13302A, 0x3F6359, 0x0F7F6A, 0xF9FEFC, 0xE3F5EF, 0x37574F, 0x2FBF9C, 0xE2668A, 0x7A4FC2, 0x1E9A80, 0xA6DCCB},
        {"Lemon",         0xFFFCEB, 0xF1E08A, 0xF8F0C4, 0x2F2A10, 0x66592A, 0x8A6D00, 0xFFFEF6, 0xF7F1D4, 0x554B24, 0xE3B81C, 0x3F86D9, 0xB03A48, 0xB8920E, 0xE8D88E},
        {"Frost",         0xF4F6F8, 0xC9D1DA, 0xE4E8ED, 0x1E252D, 0x4E5A67, 0x3A62A8, 0xFBFCFD, 0xECEFF3, 0x46505C, 0x6F93C8, 0xD9534F, 0x2F8F6E, 0x5B7BAF, 0xC7D0DB},
        {"High Contrast Light", 0xFFFFFF, 0xE6E6E6, 0xF2F2F2, 0x000000, 0x1F1F1F, 0x0033CC, 0xFFFFFF, 0xEDEDED, 0x000000, 0x0077DD, 0xD6007A, 0xC81E00, 0x000000, 0x9A9A9A},
    };
    for (const ThemeSeed& seed : kSeeds) themes.push_back(fromSeed(seed));
    themes.push_back(dark);
    static constexpr ThemeSeed kDarkSeeds[] = {
        {"Midnight",      0x141B2E, 0x24345C, 0x1B2540, 0xDCE5F7, 0x9DB0D4, 0x6EA2FF, 0x18213A, 0x121A2E, 0x0B1120, 0x4B8DFF, 0xFF9F5A, 0xFF7A8A, 0x6C7FE0, 0x2F4170},
        {"Forest",        0x17211B, 0x2A4534, 0x1E2C24, 0xDDEBE0, 0x9DB8A6, 0x5CC98A, 0x1B2720, 0x151F19, 0x0D1510, 0x43B581, 0xF2C14E, 0xFF8360, 0x5FA777, 0x31493B},
        {"Neon",          0x17122A, 0x3A1F63, 0x211A3B, 0xEBE4FF, 0xB5A6DC, 0xFF5FC4, 0x1B1533, 0x140F27, 0x0B0818, 0x22D3EE, 0xFF4FB8, 0xFFE14D, 0xC04BFF, 0x3E3068},
        {"Mocha",         0x2A211C, 0x4D3A2E, 0x352A23, 0xF1E5DA, 0xC2AB98, 0xE5A165, 0x2F2520, 0x261D19, 0x181210, 0xD08C54, 0x7FC0B0, 0xFF7F6A, 0xA8714A, 0x503E33},
        {"Ocean",         0x0F1E24, 0x1C3E4A, 0x152A32, 0xD8ECF0, 0x97B9C2, 0x4FD1C5, 0x12242B, 0x0D1A20, 0x08141A, 0x2BB3C0, 0xFF8A65, 0xFFD166, 0x3BA7B5, 0x26444F},
        {"Plum",          0x22161F, 0x46283F, 0x2C1D29, 0xF2E3EE, 0xC3A6BA, 0xE57CC0, 0x271A24, 0x1E141B, 0x120B10, 0xC056A8, 0x7FD1AE, 0xFFB454, 0xB0539A, 0x4A3044},
        {"Graphite",      0x1C1C1E, 0x333336, 0x252527, 0xE6E6E8, 0xABABB0, 0x8AB4F8, 0x202022, 0x19191B, 0x0F0F10, 0x7A9CC6, 0xF2A65A, 0xFF6B6B, 0x8A8A90, 0x3A3A3E},
        {"Ember",         0x221613, 0x4A2A1E, 0x2D1D18, 0xF5E6DE, 0xC9A99B, 0xFF8A4C, 0x271A16, 0x1E1411, 0x120B09, 0xE2683A, 0x5BC0EB, 0xFFD15C, 0xC8552E, 0x4A3128},
        {"Aurora",        0x0E1626, 0x1D3346, 0x15223A, 0xDDF3EE, 0x9FC3BE, 0x5EE0B0, 0x121B2E, 0x0C1322, 0x060B16, 0x3FC9A0, 0xB48CFF, 0xFF8FA3, 0x4FB0C6, 0x25354F},
        {"High Contrast", 0x000000, 0x1C1C1C, 0x101010, 0xFFFFFF, 0xE0E0E0, 0xFFD800, 0x0C0C0C, 0x000000, 0x000000, 0x00C8FF, 0xFFD800, 0xFF6B5E, 0xFFFFFF, 0x6A6A6A},
    };
    for (const ThemeSeed& seed : kDarkSeeds) themes.push_back(fromSeed(seed));
    return themes;
}

bool isBuiltinColorTheme(const std::string& name) {
    for (const auto& t : builtinColorThemes()) if (t.name == name) return true;
    return false;
}

std::vector<ColorTheme> parseColorThemeList(const std::string& text) {
    std::vector<ColorTheme> themes;
    ColorTheme* cur = nullptr;
    for (const std::string& rawLine : splitLines(text)) {
        std::string line = trim(rawLine);
        if (line.size() >= 3 && static_cast<unsigned char>(line[0]) == 0xEF) line = line.substr(3); // UTF-8 BOM
        if (line.empty() || line[0] == ';') continue;
        if (line.front() == '[' && line.back() == ']') {
            const std::string name = trim(line.substr(1, line.size() - 2));
            auto it = std::find_if(themes.begin(), themes.end(), [&](const ColorTheme& t) { return t.name == name; });
            if (it == themes.end()) {
                themes.push_back(ColorTheme{});
                themes.back().name = name;
                cur = &themes.back();
            } else {
                cur = &*it;
            }
            continue;
        }
        if (!cur) continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = trim(line.substr(0, eq));
        const std::string val = trim(line.substr(eq + 1));
        if (key == "TransformTitle") {
            cur->transformTitle = val;
        } else if (key == "UTAURT_DARK_UI") {
            cur->darkInterface = (val == "1" || val == "True" || val == "true");
        } else if (isKnownKey(key)) {
            if (const auto rgb = parseVbColor(val)) cur->colors[key] = *rgb;
        }
    }
    themes.erase(std::remove_if(themes.begin(), themes.end(), [](const ColorTheme& t) {
        return t.name.empty() || t.colors.empty();
    }), themes.end());
    return themes;
}

std::string writeColorThemeList(const std::vector<ColorTheme>& themes) {
    std::ostringstream out;
    for (const auto& t : themes) {
        out << '[' << t.name << "]\r\n";
        for (const auto& k : utauColorKeys()) out << k.key << '=' << formatVbColor(t.color(k.key)) << "\r\n";
        out << "TransformTitle=" << t.transformTitle << "\r\n";
        for (const auto* keys : {&extensionColorKeys(), &interfaceColorKeys()}) {
            for (const auto& k : *keys) {
                if (const auto v = t.find(k.key)) out << k.key << '=' << formatVbColor(*v) << "\r\n";
            }
        }
        if (t.darkInterface) out << "UTAURT_DARK_UI=1\r\n";
    }
    return out.str();
}

ColorTheme colorThemeFromSettingIni(const std::string& text, const std::string& name) {
    ColorTheme t;
    t.name = name;
    for (const std::string& rawLine : splitLines(text)) {
        const std::string line = trim(rawLine);
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = trim(line.substr(0, eq));
        if (key.rfind("COLOR_", 0) != 0 || !isKnownKey(key)) continue;
        if (const auto rgb = parseVbColor(line.substr(eq + 1))) t.colors[key] = *rgb;
    }
    return t;
}

std::string applyColorThemeToSettingIni(const std::string& settingIni, const ColorTheme& theme) {
    std::map<std::string, std::string> wanted;
    for (const auto& k : utauColorKeys()) wanted[k.key] = formatVbColor(theme.color(k.key));
    // UTAU reads setting.ini as Shift-JIS: only write an ASCII title, never mis-encoded text.
    if (!theme.transformTitle.empty() && isAscii(theme.transformTitle)) wanted["TransformTitle"] = theme.transformTitle;

    const bool crlf = settingIni.find("\r\n") != std::string::npos || settingIni.empty();
    const char* eol = crlf ? "\r\n" : "\n";
    std::string out;
    for (const std::string& line : splitLines(settingIni)) {
        const size_t eq = line.find('=');
        const std::string key = eq == std::string::npos ? std::string() : trim(line.substr(0, eq));
        const auto it = wanted.find(key);
        if (it != wanted.end()) {
            out += key + "=" + it->second + eol;
            wanted.erase(it);
        } else {
            out += line + eol;
        }
    }
    for (const auto& k : utauColorKeys()) {
        if (const auto it = wanted.find(k.key); it != wanted.end()) out += it->first + "=" + it->second + eol;
    }
    if (const auto it = wanted.find("TransformTitle"); it != wanted.end()) out += "TransformTitle=" + it->second + eol;
    return out;
}

} // namespace utau::core

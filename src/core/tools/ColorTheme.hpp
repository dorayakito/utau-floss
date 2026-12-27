// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Piano roll color themes, compatible with legacy UTAU and UTAU Colours.
//
// Legacy UTAU keeps its colors in setting.ini as `COLOR_xxx=&HBBGGRR` (a Visual Basic hex
// literal, bytes in blue-green-red order). utaucolors (Ameya-P) and UTAU Colours 2023
// (HowlingFoxRouko) store a list of themes as an .ini file with one section per theme and
// the same keys, plus `TransformTitle`. This module reads and writes both, independently of
// those programs' code. Keys prefixed `UTAURT_` are UTAU-RT extensions other tools ignore.

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace utau::core {

/// One color slot of a theme.
struct ColorKeyInfo {
    const char* key;      ///< setting.ini key, e.g. "COLOR_NOTE_NOR"
    const char* label;    ///< English description for the editor
    uint32_t utauDefault; ///< Legacy UTAU standard color, 0xRRGGBB
};

/// The 22 color keys legacy UTAU reads from setting.ini, in editor order.
const std::vector<ColorKeyInfo>& utauColorKeys();
/// UTAU-RT extension keys (footer lanes and canvas); optional in a theme.
const std::vector<ColorKeyInfo>& extensionColorKeys();
/// More extension keys: the rest of the window (menus, toolbar, side panel); optional too.
const std::vector<ColorKeyInfo>& interfaceColorKeys();

struct ColorTheme {
    std::string name;
    std::map<std::string, uint32_t> colors; ///< key -> 0xRRGGBB
    std::string transformTitle;             ///< UTAU window title text (kept for round-trips)
    bool darkInterface = false;             ///< UTAU-RT: also darken the rest of the window

    /// Color for `key`: the theme's own value, else the legacy UTAU standard one. The keys UTAU does
    /// not have are worked out from those it has, so that its themes also color the window.
    uint32_t color(const std::string& key) const;
    std::optional<uint32_t> find(const std::string& key) const;
    /// A dark window (light text), as the theme lists group it.
    bool isDark() const;
};

/// "&HBBGGRR" (also "&H" + up to 6 digits, or "#RRGGBB") -> 0xRRGGBB.
std::optional<uint32_t> parseVbColor(const std::string& text);
/// 0xRRGGBB -> "&HBBGGRR" (upper case, 6 digits).
std::string formatVbColor(uint32_t rgb);

/// a*(1-t) + b*t, per channel.
uint32_t blend(uint32_t a, uint32_t b, double t);
/// WCAG contrast ratio, from 1 (same) to 21 (black on white).
double contrastRatio(uint32_t a, uint32_t b);
/// `color`, moved towards black or white only as far as it takes to reach `ratio` on `back`.
uint32_t readableOn(uint32_t color, uint32_t back, double ratio);

/// How far apart two colors are, from 0 to about 441.
double colorDistance(uint32_t a, uint32_t b);

/// Built-in themes: UTAU-RT (default look), UTAU Standard (legacy colors) and the other light ones, then Dark
/// and the other dark ones.
std::vector<ColorTheme> builtinColorThemes();
bool isBuiltinColorTheme(const std::string& name);

/// Theme list .ini (UTAU Colours format): one [section] per theme. `text` is UTF-8.
std::vector<ColorTheme> parseColorThemeList(const std::string& text);
std::string writeColorThemeList(const std::vector<ColorTheme>& themes);

/// Colors found in a UTAU setting.ini (no sections). Empty `colors` if it has none.
ColorTheme colorThemeFromSettingIni(const std::string& text, const std::string& name);
/// `settingIni` with the theme's COLOR_ keys (and TransformTitle) replaced or appended;
/// every other line is kept byte for byte. Works on raw (Shift-JIS) bytes.
std::string applyColorThemeToSettingIni(const std::string& settingIni, const ColorTheme& theme);

} // namespace utau::core

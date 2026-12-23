// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/tools/ColorTheme.hpp"

#include <iostream>
#include <set>

using namespace utau::core;

namespace {

int failures = 0;

void check(bool ok, const std::string& what) {
    if (ok) return;
    std::cerr << "Color theme test failed: " << what << '\n';
    ++failures;
}

void checkReadable(const ColorTheme& t, const std::string& text, uint32_t back, const std::string& where, double ratio) {
    const double contrast = contrastRatio(t.color(text), back);
    check(contrast >= ratio, t.name + ": " + text + " on " + where + " has contrast " + std::to_string(contrast));
}

void checkWindow(const ColorTheme& t) {
    for (const char* back : {"UTAURT_WINDOW", "UTAURT_PANEL", "UTAURT_CONTROL", "UTAURT_FIELD", "UTAURT_TOOLBAR"}) {
        checkReadable(t, "UTAURT_TEXT", t.color(back), back, 4.5);
    }
    checkReadable(t, "UTAURT_DIM_TEXT", t.color("UTAURT_WINDOW"), "window", 4.5);
    checkReadable(t, "UTAURT_DIM_TEXT", t.color("UTAURT_PANEL"), "panel", 4.0);
    checkReadable(t, "UTAURT_ACCENT", t.color("UTAURT_WINDOW"), "window", 3.0);
    checkReadable(t, "UTAURT_LANE_TEXT", t.color("UTAURT_LANE_BACK"), "lane", 4.5);
    check(colorDistance(t.color("UTAURT_VOWEL"), t.color("UTAURT_CONSONANT")) >= 50.0, t.name + ": vowels and consonants look alike");
    checkReadable(t, "UTAURT_LANE_VALUE", t.color("UTAURT_LANE_BACK"), "lane", 3.0);
}

} // namespace

int main() {
    std::set<std::string> names;
    std::set<uint32_t> toolbars;
    const auto themes = builtinColorThemes();
    for (const auto& t : themes) {
        check(names.insert(t.name).second, t.name + " appears twice");
        check(toolbars.insert(t.color("UTAURT_TOOLBAR")).second, t.name + " has the toolbar of another theme");
        for (const auto& k : utauColorKeys()) check(t.find(k.key).has_value(), t.name + " has no " + k.key);
        checkWindow(t);
        // The lyric is over the note, which is the note color over the row (as noteFill()).
        for (const char* row : {"COLOR_ROLL1"}) {
            checkReadable(t, "COLOR_NOTE_TNOR", blend(t.color(row), t.color("COLOR_NOTE_NOR"), 0.365), "note", 4.5);
            checkReadable(t, "COLOR_NOTE_TSEL", blend(t.color(row), t.color("COLOR_NOTE_SEL"), 0.365), "selected note", 4.5);
        }
        checkReadable(t, "COLOR_PTCH_NOR", blend(t.color("COLOR_ROLL1"), t.color("COLOR_NOTE_NOR"), 0.365), "note", 2.0);
    }

    // The keys of the window survive a round trip.
    const auto back = parseColorThemeList(writeColorThemeList(themes));
    check(back.size() == themes.size(), "all themes are read back");
    for (size_t i = 0; i < back.size(); ++i) {
        for (const auto& k : interfaceColorKeys()) check(back[i].color(k.key) == themes[i].color(k.key), themes[i].name + ": " + k.key + " after a round trip");
    }

    // UTAU themes know nothing of the window: it takes its colors from theirs.
    ColorTheme pink;
    pink.name = "pink";
    pink.colors = {{"COLOR_BACK", 0xFFD0E0}, {"COLOR_FORE", 0xC06080}, {"COLOR_NOTE_NOR", 0xFF60A0}, {"COLOR_TEMPO_ALL", 0xFFA0C0}};
    checkWindow(pink);
    check(pink.color("UTAURT_WINDOW") == 0xFFD0E0, "the window of a UTAU theme");
    ColorTheme night;
    night.name = "night";
    night.colors = {{"COLOR_BACK", 0x101020}, {"COLOR_FORE", 0x8080A0}, {"COLOR_ROLL1", 0x202030}, {"COLOR_ROLL2", 0x181828}, {"COLOR_NOTE_NOR", 0x4060FF}, {"COLOR_TEMPO_ALL", 0x0000FF}};
    checkWindow(night);
    check(pink.color("UTAURT_TOOLBAR") != night.color("UTAURT_TOOLBAR"), "each theme has its own toolbar");

    if (failures == 0) std::cout << "Color theme tests passed\n";
    return failures == 0 ? 0 : 1;
}

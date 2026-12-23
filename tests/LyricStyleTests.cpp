// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// Lyrics written for another kind of voicebank (Note menu > Lyric): CV, VCV and CVVC, both ways.
#include "core/lyrics/LyricStyle.hpp"

#include <cstdlib>
#include <iostream>

using namespace utau::core;

namespace {

void check(bool pass, const char* label) {
    if (pass) return;
    std::cerr << "LyricStyle test failed: " << label << '\n';
    std::exit(1);
}

std::vector<Note> phrase(std::initializer_list<const char*> lyrics, int gapAfter = -1) {
    std::vector<Note> notes;
    int tick = 0, id = 1;
    for (const char* l : lyrics) {
        Note n;
        n.id = id++;
        n.startTick = tick;
        n.lengthTicks = 480;
        n.lyric = l;
        notes.push_back(n);
        tick += 480;
        if (id - 1 == gapAfter) tick += 960;
    }
    return notes;
}

std::set<int> all(const std::vector<Note>& notes) {
    std::set<int> ids;
    for (const auto& n : notes) ids.insert(n.id);
    return ids;
}

std::string lyrics(const std::vector<Note>& notes) {
    std::string out;
    for (const auto& n : notes) out += (out.empty() ? "" : "|") + n.lyric;
    return out;
}

} // namespace

int main() {
    check(stripVcvPrefix("a か") == "か" && stripVcvPrefix("- ka") == "ka" && stripVcvPrefix("か") == "か", "prefix");
    check(stripVcvPrefix("a k") == "a k" && isVcLyric("a k") && isVcLyric("n ch") && !isVcLyric("a か") && !isVcLyric("- ka"), "VC notes");

    // CV -> VCV: the vowel of the note before; "-" at the start and after a pause.
    auto cv = phrase({"か", "さ", "R", "た", "な"}, 3);
    auto vcv = convertLyricStyle(cv, all(cv), LyricStyle::CV, LyricStyle::VCV, 100);
    check(lyrics(vcv) == "- か|a さ|R|- た|a な", "CV to VCV");
    check(lyrics(convertLyricStyle(vcv, all(vcv), LyricStyle::VCV, LyricStyle::CV, 100)) == "か|さ|R|た|な", "VCV to CV");

    // Romaji works the same way, and only the chosen notes change.
    auto ro = phrase({"ka", "ki", "ku"});
    check(lyrics(convertLyricStyle(ro, {2}, LyricStyle::CV, LyricStyle::VCV, 100)) == "ka|a ki|ku", "only the selection");

    // CV -> CVVC: a VC note before each consonant, cut from the end of the note.
    auto cvvc = convertLyricStyle(phrase({"か", "さ", "あ"}), {1, 2, 3}, LyricStyle::CV, LyricStyle::CVVC, 100);
    check(lyrics(cvvc) == "か|a s|さ|あ", "CV to CVVC");
    check(cvvc[0].lengthTicks + cvvc[1].lengthTicks == 480 && cvvc[1].startTick == cvvc[0].startTick + cvvc[0].lengthTicks, "the VC note fills the end");
    check(cvvc[1].id == 100, "new notes get new ids");
    int changed = 0;
    auto back = convertLyricStyle(cvvc, all(cvvc), LyricStyle::CVVC, LyricStyle::CV, 200, &changed);
    check(lyrics(back) == "か|さ|あ" && back[0].lengthTicks == 480 && changed == 1, "CVVC to CV gives the length back");

    // VCV -> CVVC in one step, and CVVC -> VCV.
    auto fromVcv = convertLyricStyle(vcv, all(vcv), LyricStyle::VCV, LyricStyle::CVVC, 100);
    check(lyrics(fromVcv) == "か|a s|さ|R|た|a n|な", "VCV to CVVC");
    check(lyrics(convertLyricStyle(fromVcv, all(fromVcv), LyricStyle::CVVC, LyricStyle::VCV, 300)) == "- か|a さ|R|- た|a な", "CVVC to VCV");
    std::cout << "LyricStyle tests passed\n";
    return 0;
}

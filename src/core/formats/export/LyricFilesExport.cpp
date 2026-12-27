// SPDX-License-Identifier: GPL-3.0-or-later
// LRC lyrics and SRT subtitles.
#include "core/formats/export/ExportCommon.hpp"

#include "core/model/PitchCurve.hpp"
#include "core/model/TempoMap.hpp"
#include "core/tools/Showcase.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <sstream>

namespace utau::core::exportdetail {

namespace {

std::vector<ShowcasePhrase> lyricLines(const Project& project) {
    const TempoMap tempo = tempoMapOf(project);
    std::vector<ShowcaseSyllable> syllables;
    // The layer with the most sung notes carries the lyrics.
    const Track* best = nullptr;
    size_t most = 0;
    for (const Track& t : project.tracks) {
        size_t sung = 0;
        for (const Note& n : t.notes) sung += showcaseLyric(n.lyric).empty() ? 0 : 1;
        if (sung > most) { most = sung; best = &t; }
    }
    if (!best) return {};
    std::vector<Note> sorted = best->notes;
    std::stable_sort(sorted.begin(), sorted.end(), [](const Note& a, const Note& b) { return a.startTick < b.startTick; });
    for (const Note& n : sorted) {
        const double start = tempo.secondsAt(n.startTick), end = tempo.secondsAt(n.startTick + n.lengthTicks);
        if (isContinuationLyric(n.lyric) && !syllables.empty()) { syllables.back().end = end; continue; }
        const std::string text = showcaseLyric(n.lyric);
        if (text.empty()) continue;
        syllables.push_back({start, end, text});
    }
    return groupShowcasePhrases(syllables, 0.6, 40);
}

std::string clock(double sec, bool srt) {
    const long ms = std::max(0L, std::lround(sec * 1000.0));
    char buf[32];
    if (srt) std::snprintf(buf, sizeof buf, "%02ld:%02ld:%02ld,%03ld", ms / 3600000, ms / 60000 % 60, ms / 1000 % 60, ms % 1000);
    else std::snprintf(buf, sizeof buf, "%02ld:%02ld.%02ld", ms / 60000, ms / 1000 % 60, ms % 1000 / 10);
    return buf;
}

} // namespace

std::string writeLrc(const Project& project, ExportReport& report) {
    std::ostringstream o;
    o << "[ti:" << project.name << "]\n";
    for (const auto& p : lyricLines(project)) {
        o << "[" << clock(p.start, false) << "]" << showcasePhraseText(p) << "\n";
        o << "[" << clock(p.end, false) << "]\n";
    }
    report.notes.push_back("Only the lyrics and their times are written, from the layer with the most notes.");
    return o.str();
}

std::string writeSrt(const Project& project, ExportReport& report) {
    std::ostringstream o;
    int i = 0;
    for (const auto& p : lyricLines(project)) {
        o << ++i << "\n" << clock(p.start, true) << " --> " << clock(p.end, true) << "\n" << showcasePhraseText(p) << "\n\n";
    }
    report.notes.push_back("Only the lyrics and their times are written, from the layer with the most notes.");
    return o.str();
}

} // namespace utau::core::exportdetail

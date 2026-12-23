// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/lyrics/LyricStyle.hpp"
#include "core/lyrics/JapanesePhonemizer.hpp"

#include <algorithm>

namespace utau::core {

namespace {

constexpr int kTouchTicks = 5; ///< Notes closer than this sing one after the other

bool isRest(const std::string& lyric) { return lyric.empty() || lyric == "R" || lyric == "r" || lyric == "-"; }

bool isVowelWord(const std::string& w) {
    return w == "a" || w == "i" || w == "u" || w == "e" || w == "o" || w == "n" || w == "N" || w == "-";
}

/// The note sung right before / after `i` in notes sorted by start, or -1.
int touchingPrevious(const std::vector<Note>& sorted, size_t i) {
    for (size_t k = i; k-- > 0;) {
        const int end = sorted[k].startTick + sorted[k].lengthTicks;
        if (end < sorted[i].startTick - kTouchTicks) return -1;
        if (end <= sorted[i].startTick + kTouchTicks) return static_cast<int>(k);
    }
    return -1;
}

int touchingNext(const std::vector<Note>& sorted, size_t i) {
    const int end = sorted[i].startTick + sorted[i].lengthTicks;
    for (size_t k = i + 1; k < sorted.size(); ++k) {
        if (sorted[k].startTick > end + kTouchTicks) return -1;
        if (sorted[k].startTick >= end - kTouchTicks) return static_cast<int>(k);
    }
    return -1;
}

/// The consonant a syllable starts with, in romaji ("さ" -> "s", "na" -> "n", "しゃ" -> "sh"); empty for
/// vowels and ん. (syllableConsonant leaves out the n of な, which reads the same as ん there.)
std::string consonantOf(const std::string& lyric) {
    std::string romaji = kanaToRomaji(lyric);
    if (romaji.empty()) {
        if (lyric.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ") != std::string::npos) return {};
        for (char c : lyric) romaji += static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    }
    if (romaji.size() < 2) return {};
    const char last = romaji.back();
    if (last != 'a' && last != 'i' && last != 'u' && last != 'e' && last != 'o') return {};
    romaji.pop_back();
    return romaji;
}

void sortByStart(std::vector<Note>& notes) {
    std::stable_sort(notes.begin(), notes.end(), [](const Note& a, const Note& b) { return a.startTick < b.startTick; });
}

/// CVVC -> CV: each VC note goes, and the note before takes its length back.
std::vector<Note> removeVcNotes(std::vector<Note> sorted, const std::set<int>& ids, int& changed) {
    std::vector<bool> drop(sorted.size(), false);
    for (size_t i = 0; i < sorted.size(); ++i) {
        if (!ids.count(sorted[i].id) || !isVcLyric(sorted[i].lyric)) continue;
        const int prev = touchingPrevious(sorted, i);
        if (prev >= 0 && !drop[static_cast<size_t>(prev)]) {
            auto& p = sorted[static_cast<size_t>(prev)];
            p.lengthTicks = sorted[i].startTick + sorted[i].lengthTicks - p.startTick;
        }
        drop[i] = true;
        ++changed;
    }
    std::vector<Note> out;
    for (size_t i = 0; i < sorted.size(); ++i) {
        if (!drop[i]) out.push_back(std::move(sorted[i]));
    }
    return out;
}

/// CV -> CVVC: a VC note at the end of each note sung right before a syllable that has a consonant.
std::vector<Note> addVcNotes(std::vector<Note> sorted, const std::set<int>& ids, int& nextId, int& changed) {
    std::vector<Note> added;
    for (size_t i = 0; i < sorted.size(); ++i) {
        Note& n = sorted[i];
        if (!ids.count(n.id) || isRest(n.lyric) || isVcLyric(n.lyric)) continue;
        const int next = touchingNext(sorted, i);
        if (next < 0) continue;
        const Note& after = sorted[static_cast<size_t>(next)];
        if (isVcLyric(after.lyric)) continue; // it has one already
        const std::string vowel = extractTrailingVowel(n.lyric);
        const std::string consonant = consonantOf(stripVcvPrefix(after.lyric));
        if (vowel.empty() || consonant.empty()) continue;
        // A short piece of the note: an eighth of a beat at most, never more than a third of the note.
        const int vcLength = std::min(kTicksPerBeat / 4, n.lengthTicks / 3);
        if (vcLength < 15) continue;
        n.lengthTicks -= vcLength;
        Note vc = n;
        vc.id = nextId++;
        vc.startTick = n.startTick + n.lengthTicks;
        vc.lengthTicks = vcLength;
        vc.lyric = vowel + " " + consonant;
        vc.pitchBend.clear();
        vc.pitchPoints.clear();
        vc.transitionAlias.clear();
        added.push_back(std::move(vc));
        ++changed;
    }
    sorted.insert(sorted.end(), std::make_move_iterator(added.begin()), std::make_move_iterator(added.end()));
    sortByStart(sorted);
    return sorted;
}

} // namespace

std::string stripVcvPrefix(const std::string& lyric) {
    const size_t space = lyric.find(' ');
    if (space == std::string::npos || space + 1 >= lyric.size()) return lyric;
    if (!isVowelWord(lyric.substr(0, space))) return lyric;
    const std::string rest = lyric.substr(space + 1);
    // "a k" is a VC note, not a VCV syllable.
    return isVcLyric(lyric) ? lyric : rest;
}

bool isVcLyric(const std::string& lyric) {
    const size_t space = lyric.find(' ');
    if (space == std::string::npos) return false;
    const std::string v = lyric.substr(0, space), c = lyric.substr(space + 1);
    if (!isVowelWord(v) || v == "-" || c.empty()) return false;
    if (c.find_first_not_of("bcdfghjklmnpqrstvwxyz") != std::string::npos) return false;
    return true; // "a n" too: the vowel going into ん
}

std::vector<Note> convertLyricStyle(std::vector<Note> notes, const std::set<int>& ids, LyricStyle from, LyricStyle to,
                                    int nextId, int* changed) {
    int count = 0;
    sortByStart(notes);
    std::set<int> wanted = ids;
    if (from == LyricStyle::CVVC && to != LyricStyle::CVVC) notes = removeVcNotes(std::move(notes), wanted, count);
    // Down to CV first: every style is built from it.
    if (from == LyricStyle::VCV) {
        for (auto& n : notes) {
            if (!wanted.count(n.id) || isVcLyric(n.lyric)) continue;
            const std::string cv = stripVcvPrefix(n.lyric);
            if (cv != n.lyric) {
                n.lyric = cv;
                ++count;
            }
        }
    }
    if (to == LyricStyle::VCV) {
        // The vowel of the note sung right before, or "-" after a rest or a pause. The lyric before is
        // read as it was, so the vowel comes from the syllable and not from a prefix just written.
        const std::vector<Note> before = notes;
        for (size_t i = 0; i < notes.size(); ++i) {
            Note& n = notes[i];
            if (!wanted.count(n.id) || isRest(n.lyric) || isVcLyric(n.lyric)) continue;
            const std::string cv = stripVcvPrefix(n.lyric);
            const int prev = touchingPrevious(before, i);
            std::string vowel = prev >= 0 ? extractTrailingVowel(stripVcvPrefix(before[static_cast<size_t>(prev)].lyric)) : std::string();
            if (vowel.empty()) vowel = "-";
            const std::string vcv = vowel + " " + cv;
            if (vcv != n.lyric) {
                n.lyric = vcv;
                ++count;
            }
        }
    } else if (to == LyricStyle::CVVC && from != LyricStyle::CVVC) {
        notes = addVcNotes(std::move(notes), wanted, nextId, count);
    }
    if (changed) *changed = count;
    return notes;
}

} // namespace utau::core

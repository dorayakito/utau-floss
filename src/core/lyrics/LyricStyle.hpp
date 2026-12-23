// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/model/Models.hpp"

#include <set>
#include <string>
#include <vector>

namespace utau::core {

/// How the lyrics of Japanese notes are written for a kind of voicebank:
///   CV    "か"           one sound per note
///   VCV   "a か", "- か"  the vowel before the syllable
///   CVVC  "か" + "a k"   a short note with the vowel and the next consonant before the next syllable
enum class LyricStyle { CV, VCV, CVVC };

/// "a か" -> "か", "- か" -> "か"; any other lyric as it is.
std::string stripVcvPrefix(const std::string& lyric);

/// True for the VC notes of CVVC ("a k", "n ch"): a vowel, a space, a consonant in romaji.
bool isVcLyric(const std::string& lyric);

/// The notes, with the lyrics of those in `ids` written from one style to the other. Notes are added
/// (CV -> CVVC: a VC note cut from the end of the note before a consonant) or removed (CVVC -> CV:
/// the VC note, its length going back to the note before) as the style needs; new notes get ids
/// from `nextId` up. Rests and lyrics that are not Japanese syllables are left as they are.
/// `changed` (optional) counts the notes that changed.
std::vector<Note> convertLyricStyle(std::vector<Note> notes, const std::set<int>& ids, LyricStyle from, LyricStyle to,
                                    int nextId, int* changed = nullptr);

} // namespace utau::core

// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "core/model/Models.hpp"

#include <vector>

/// Blocks of the arrangement: the stretches a layer sings, moved and copied whole. They are not stored,
/// they are read from the notes. A layer sings one note at a time, so nothing is put over notes.
namespace utau::core {

/// A longer silence than this splits two blocks.
inline constexpr int kPhraseGapTicks = kTicksPerBeat * 4;

/// Notes of one layer, by id.
struct NoteGroup {
    int layer = 0;
    std::vector<int> ids;
};

/// The notes of `groups` as they are, each group with its layer: what a copy keeps.
std::vector<std::vector<Note>> takeNotes(const Project& project, const std::vector<NoteGroup>& groups);

/// Whether `groups` can go `ticks` later and `layers` down (moved, or copied): every layer exists, no note
/// starts before the song, and none falls on a note that stays.
bool canMoveNotes(const Project& project, const std::vector<NoteGroup>& groups, int ticks, int layers, bool copy);

/// Does it, and says where the notes are now (copies get new ids). Nothing changes when it cannot.
bool moveNotes(Project& project, std::vector<NoteGroup>& groups, int ticks, int layers, bool copy);

void removeNotes(Project& project, const std::vector<NoteGroup>& groups);

/// Puts `clip` in the layers from `layer` on, its earliest note at `tick`. The clip's rows keep their
/// distance in time. `placed` gets the new notes.
bool pasteNotes(Project& project, const std::vector<std::vector<Note>>& clip, int layer, int tick,
                std::vector<NoteGroup>& placed);

} // namespace utau::core

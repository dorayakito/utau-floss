// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/tools/Phrases.hpp"

#include <algorithm>
#include <climits>
#include <set>

namespace utau::core {

namespace {

bool isRest(const Note& n) { return n.lyric == "R" || n.lyric == "r"; }

bool overlap(const Note& a, const Note& b) {
    return a.startTick < b.startTick + b.lengthTicks && b.startTick < a.startTick + a.lengthTicks;
}

bool validLayer(const Project& p, int layer) { return layer >= 0 && layer < static_cast<int>(p.tracks.size()); }

/// Whether `notes` fit in the layer, ignoring the ids in `leaving`.
bool fits(const Track& track, const std::vector<Note>& notes, const std::set<int>& leaving) {
    return std::none_of(notes.begin(), notes.end(), [&](const Note& n) {
        return n.startTick < 0 || std::any_of(track.notes.begin(), track.notes.end(), [&](const Note& other) {
            return !isRest(other) && !leaving.count(other.id) && overlap(n, other);
        });
    });
}

/// Adds the notes to the layer: the rests under them go, and an id already taken is changed.
std::vector<int> insert(Track& track, std::vector<Note> notes) {
    std::erase_if(track.notes, [&](const Note& rest) {
        return isRest(rest) && std::any_of(notes.begin(), notes.end(), [&](const Note& n) { return overlap(n, rest); });
    });
    std::set<int> taken;
    int next = 1;
    for (const Note& n : track.notes) {
        taken.insert(n.id);
        next = std::max(next, n.id + 1);
    }
    for (const Note& n : notes) next = std::max(next, n.id + 1);
    std::vector<int> ids;
    for (Note& n : notes) {
        if (!taken.insert(n.id).second) {
            n.id = next++;
            taken.insert(n.id);
        }
        ids.push_back(n.id);
        track.notes.push_back(std::move(n));
    }
    std::stable_sort(track.notes.begin(), track.notes.end(), [](const Note& a, const Note& b) { return a.startTick < b.startTick; });
    return ids;
}

} // namespace

std::vector<std::vector<Note>> takeNotes(const Project& project, const std::vector<NoteGroup>& groups) {
    std::vector<std::vector<Note>> out(project.tracks.size());
    for (const NoteGroup& g : groups) {
        if (!validLayer(project, g.layer)) continue;
        const std::set<int> ids(g.ids.begin(), g.ids.end());
        for (const Note& n : project.tracks[static_cast<size_t>(g.layer)].notes) {
            if (ids.count(n.id)) out[static_cast<size_t>(g.layer)].push_back(n);
        }
    }
    return out;
}

bool canMoveNotes(const Project& project, const std::vector<NoteGroup>& groups, int ticks, int layers, bool copy) {
    const auto original = takeNotes(project, groups);
    auto taken = original;
    for (int from = 0; from < static_cast<int>(taken.size()); ++from) {
        auto& notes = taken[static_cast<size_t>(from)];
        if (notes.empty()) continue;
        const int to = from + layers;
        if (!validLayer(project, to)) return false;
        std::set<int> leaving; // what moves out of the destination makes room
        if (!copy) {
            for (const Note& n : original[static_cast<size_t>(to)]) leaving.insert(n.id);
        }
        for (Note& n : notes) n.startTick += ticks;
        if (!fits(project.tracks[static_cast<size_t>(to)], notes, leaving)) return false;
    }
    return true;
}

bool moveNotes(Project& project, std::vector<NoteGroup>& groups, int ticks, int layers, bool copy) {
    if ((ticks == 0 && layers == 0) || !canMoveNotes(project, groups, ticks, layers, copy)) return false;
    auto taken = takeNotes(project, groups);
    if (!copy) removeNotes(project, groups);
    std::vector<NoteGroup> placed;
    for (int from = 0; from < static_cast<int>(taken.size()); ++from) {
        auto& notes = taken[static_cast<size_t>(from)];
        if (notes.empty()) continue;
        for (Note& n : notes) n.startTick += ticks;
        const int to = from + layers;
        placed.push_back({to, insert(project.tracks[static_cast<size_t>(to)], std::move(notes))});
    }
    groups = std::move(placed);
    return true;
}

void removeNotes(Project& project, const std::vector<NoteGroup>& groups) {
    for (const NoteGroup& g : groups) {
        if (!validLayer(project, g.layer)) continue;
        const std::set<int> ids(g.ids.begin(), g.ids.end());
        std::erase_if(project.tracks[static_cast<size_t>(g.layer)].notes, [&](const Note& n) { return ids.count(n.id) > 0; });
    }
}

bool pasteNotes(Project& project, const std::vector<std::vector<Note>>& clip, int layer, int tick,
                std::vector<NoteGroup>& placed) {
    int first = INT_MAX, top = -1;
    for (int row = 0; row < static_cast<int>(clip.size()); ++row) {
        for (const Note& n : clip[static_cast<size_t>(row)]) {
            first = std::min(first, n.startTick);
            if (top < 0) top = row;
        }
    }
    if (top < 0) return false;
    std::vector<std::pair<int, std::vector<Note>>> moved;
    for (int row = top; row < static_cast<int>(clip.size()); ++row) {
        std::vector<Note> notes = clip[static_cast<size_t>(row)];
        if (notes.empty()) continue;
        const int to = layer + row - top;
        for (Note& n : notes) n.startTick += tick - first;
        if (!validLayer(project, to) || !fits(project.tracks[static_cast<size_t>(to)], notes, {})) return false;
        moved.emplace_back(to, std::move(notes));
    }
    placed.clear();
    for (auto& [to, notes] : moved) placed.push_back({to, insert(project.tracks[static_cast<size_t>(to)], std::move(notes))});
    return true;
}

} // namespace utau::core

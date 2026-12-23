// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// Undo and redo of a project: what makes a step, the limit, and the active layer.
#include "core/model/ProjectHistory.hpp"

#include <iostream>
#include <stdexcept>

namespace {
using namespace utau::core;

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

Project withTempo(double bpm) {
    Project p;
    p.tracks.resize(2);
    p.tempo = bpm;
    return p;
}

void steps() {
    ProjectHistory h;
    h.reset(withTempo(120));
    check(!h.canUndo() && !h.canRedo(), "a new history is empty");
    check(!h.record(withTempo(120), 100), "no change, no step");
    check(h.record(withTempo(130), 100), "a change is a step");
    check(h.record(withTempo(140), 100), "a second step");

    auto back = h.undo(withTempo(140));
    check(back && back->tempo == 130, "undo goes to the state before");
    h.settle(*back);
    back = h.undo(*back);
    check(back && back->tempo == 120, "and the one before that");
    h.settle(*back);
    check(!h.undo(*back), "nothing more to undo");

    auto fwd = h.redo(withTempo(120));
    check(fwd && fwd->tempo == 130, "redo goes forward");
    h.settle(*fwd);
    check(h.record(withTempo(150), 100) && !h.canRedo(), "a new edit drops redo");
}

void limit() {
    ProjectHistory h;
    h.reset(withTempo(100));
    for (int i = 1; i <= 5; ++i) h.record(withTempo(100 + i), 3);
    Project now = withTempo(105);
    int undone = 0;
    while (auto prev = h.undo(now)) {
        now = *prev;
        h.settle(now);
        ++undone;
    }
    check(undone == 3, "only the last maxSteps steps are kept");
    check(now.tempo == 102, "the oldest ones were dropped");
}

void layers() {
    ProjectHistory h;
    Project a = withTempo(120);
    h.reset(a);
    Project b = a;
    b.activeTrackIndex = 1;
    check(ProjectHistory::sameContent(a, b), "the active layer is not content");
    check(!h.record(b, 100), "switching layers is no step");

    h.followLayer(1, 2);
    Project c = b;
    c.tempo = 90;
    h.record(c, 100);
    auto prev = h.undo(c);
    check(prev && prev->activeTrackIndex == 1, "undo stays on the layer that was followed");

    ProjectHistory other;
    other.reset(a);
    other.followLayer(1, 3);
    other.record(c, 100);
    prev = other.undo(c);
    check(prev && prev->activeTrackIndex == 0, "not followed when the layers differ");
}

} // namespace

int main() {
    try {
        steps();
        limit();
        layers();
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << "\n";
        return 1;
    }
    std::cout << "History tests passed\n";
    return 0;
}

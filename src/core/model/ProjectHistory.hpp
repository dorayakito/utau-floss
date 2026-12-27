// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/model/Models.hpp"

#include <cstddef>
#include <optional>
#include <vector>

namespace utau::core {

/// Undo and redo of a project, as whole snapshots. A step is recorded only when the content
/// changed: switching the active layer is navigation, not an edit.
class ProjectHistory {
public:
    /// Records the state before `now` as an undo step, if `now` differs from the last state
    /// recorded. Keeps at most `maxSteps` steps and clears redo. True if a step was recorded.
    bool record(const Project& now, std::size_t maxSteps);
    /// Forgets every step; `now` is where the next one starts (another project was opened).
    void reset(const Project& now);
    /// The state to go back to, with `now` kept for redo. Empty when there is nothing to undo.
    std::optional<Project> undo(const Project& now);
    /// The state to go forward to, with `now` kept for undo. Empty when there is nothing to redo.
    std::optional<Project> redo(const Project& now);
    /// `now` is the state recorded last, without making a step (after an undo or a redo is shown).
    void settle(const Project& now) { m_last = now; }
    /// The next undo returns to layer `index`, not to the one of the edit before, when the last
    /// state recorded has the same `layerCount` layers as now.
    void followLayer(int index, std::size_t layerCount);

    bool canUndo() const { return !m_undo.empty(); }
    bool canRedo() const { return !m_redo.empty(); }

    /// True if `a` and `b` differ in more than which layer is active.
    static bool sameContent(const Project& a, const Project& b);

private:
    std::vector<Project> m_undo, m_redo;
    Project m_last; ///< Last state recorded (the base of the next step)
};

} // namespace utau::core

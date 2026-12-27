// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Undo and redo of the showcase window. Apart from the project's: Ctrl+Z on a note does not change the
// video, nor the other way round.

#include "ui/showcase/ShowcaseScene.hpp"

#include <deque>
#include <optional>
#include <utility>
#include <vector>

namespace utau::ui {

class ShowcaseHistory {
public:
    static constexpr size_t kMaxSteps = 100;

    /// Forgets every step; `now` is where the next one starts.
    void reset(const ShowcaseStyle& now) {
        m_undo.clear();
        m_redo.clear();
        m_last = now;
    }
    /// Everything changed since the last step becomes one, if anything did.
    void commit(const ShowcaseStyle& now) {
        if (now == m_last) return;
        m_undo.push_back(std::exchange(m_last, now));
        if (m_undo.size() > kMaxSteps) m_undo.pop_front();
        m_redo.clear();
    }
    /// The state to go back to; empty when there is none.
    std::optional<ShowcaseStyle> undo(const ShowcaseStyle& now) {
        commit(now);
        if (m_undo.empty()) return std::nullopt;
        m_redo.push_back(std::exchange(m_last, std::move(m_undo.back())));
        m_undo.pop_back();
        return m_last;
    }
    /// The state to go forward to; empty when there is none, or something changed since the undo.
    std::optional<ShowcaseStyle> redo(const ShowcaseStyle& now) {
        commit(now);
        if (m_redo.empty()) return std::nullopt;
        m_undo.push_back(std::exchange(m_last, std::move(m_redo.back())));
        m_redo.pop_back();
        return m_last;
    }
    bool canUndo(const ShowcaseStyle& now) const { return !m_undo.empty() || now != m_last; }
    bool canRedo(const ShowcaseStyle& now) const { return !m_redo.empty() && now == m_last; }

private:
    std::deque<ShowcaseStyle> m_undo;
    std::vector<ShowcaseStyle> m_redo;
    ShowcaseStyle m_last;
};

} // namespace utau::ui

// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/model/ProjectHistory.hpp"

#include <utility>

namespace utau::core {

bool ProjectHistory::sameContent(const Project& a, const Project& b) {
    if (a.activeTrackIndex == b.activeTrackIndex) return a == b;
    Project tmp = b;
    tmp.activeTrackIndex = a.activeTrackIndex;
    return a == tmp;
}

bool ProjectHistory::record(const Project& now, std::size_t maxSteps) {
    if (sameContent(m_last, now)) return false;
    m_undo.push_back(std::move(m_last));
    if (m_undo.size() > maxSteps) m_undo.erase(m_undo.begin());
    m_redo.clear();
    m_last = now;
    return true;
}

void ProjectHistory::reset(const Project& now) {
    m_undo.clear();
    m_redo.clear();
    m_last = now;
}

std::optional<Project> ProjectHistory::undo(const Project& now) {
    if (m_undo.empty()) return std::nullopt;
    m_redo.push_back(now);
    Project prev = std::move(m_undo.back());
    m_undo.pop_back();
    return prev;
}

std::optional<Project> ProjectHistory::redo(const Project& now) {
    if (m_redo.empty()) return std::nullopt;
    m_undo.push_back(now);
    Project next = std::move(m_redo.back());
    m_redo.pop_back();
    return next;
}

void ProjectHistory::followLayer(int index, std::size_t layerCount) {
    if (m_last.tracks.size() == layerCount) m_last.activeTrackIndex = index;
}

} // namespace utau::core

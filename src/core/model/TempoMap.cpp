// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/model/TempoMap.hpp"

#include <algorithm>

namespace utau::core {

std::vector<TempoChange> normalizedTempoChanges(double initialBpm, std::vector<TempoChange> changes) {
    std::stable_sort(changes.begin(), changes.end(),
                     [](const TempoChange& a, const TempoChange& b) { return a.tick < b.tick; });
    std::vector<TempoChange> out;
    for (TempoChange change : changes) {
        if (change.tick <= 0) continue;
        change.bpm = TempoMap::clampBpm(change.bpm);
        if (!out.empty() && out.back().tick == change.tick) out.pop_back();
        const double before = out.empty() ? TempoMap::clampBpm(initialBpm) : out.back().bpm;
        if (change.bpm == before) continue;
        out.push_back(change);
    }
    return out;
}

TempoMap::TempoMap(double initialBpm, const std::vector<TempoChange>& changes) {
    m_segs.push_back({0.0, clampBpm(initialBpm), 0.0});
    for (const TempoChange& change : normalizedTempoChanges(initialBpm, changes)) {
        const Segment& last = m_segs.back();
        const double sec = last.sec + (change.tick - last.tick) * 60.0 / (last.bpm * kTicksPerBeat);
        m_segs.push_back({static_cast<double>(change.tick), change.bpm, sec});
    }
}

size_t TempoMap::segmentAtTick(double tick) const {
    // Last segment starting at or before `tick`; before tick 0 the first tempo continues.
    size_t lo = 0, hi = m_segs.size();
    while (hi - lo > 1) {
        const size_t mid = (lo + hi) / 2;
        if (m_segs[mid].tick <= tick) lo = mid; else hi = mid;
    }
    return lo;
}

size_t TempoMap::segmentAtSeconds(double seconds) const {
    size_t lo = 0, hi = m_segs.size();
    while (hi - lo > 1) {
        const size_t mid = (lo + hi) / 2;
        if (m_segs[mid].sec <= seconds) lo = mid; else hi = mid;
    }
    return lo;
}

double TempoMap::secondsAt(double tick) const {
    const Segment& s = m_segs[segmentAtTick(tick)];
    return s.sec + (tick - s.tick) * 60.0 / (s.bpm * kTicksPerBeat);
}

double TempoMap::ticksAt(double seconds) const {
    const Segment& s = m_segs[segmentAtSeconds(seconds)];
    return s.tick + (seconds - s.sec) * s.bpm * kTicksPerBeat / 60.0;
}

} // namespace utau::core

// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/model/Models.hpp"

#include <utility>
#include <vector>

namespace utau::core {

/// The project's tempo over time. Positions are ticks (kTicksPerBeat per quarter note); seconds are
/// the real time, which is what audio and the playhead follow. With one tempo, every conversion is
/// the plain formula ticks * 60 / (bpm * kTicksPerBeat), so constant projects keep their timing.
/// A double converts implicitly to a constant map, so callers that have only a tempo still work.
class TempoMap {
public:
    TempoMap(double bpm = 120.0) { m_segs.push_back({0.0, clampBpm(bpm), 0.0}); }
    TempoMap(double initialBpm, const std::vector<TempoChange>& changes);

    /// Tempo in effect at `tick`.
    double bpmAt(double tick) const { return m_segs[segmentAtTick(tick)].bpm; }
    /// Real time (seconds from tick 0) at `tick`.
    double secondsAt(double tick) const;
    /// The tick that falls at `seconds` (inverse of secondsAt).
    double ticksAt(double seconds) const;
    /// Real duration of a span of ticks.
    double secondsBetween(int startTick, int lengthTicks) const {
        return secondsAt(startTick + lengthTicks) - secondsAt(startTick);
    }
    double initialBpm() const { return m_segs.front().bpm; }
    /// The later tempos: where each starts (ticks) and its bpm.
    std::vector<std::pair<double, double>> changes() const {
        std::vector<std::pair<double, double>> out;
        for (size_t i = 1; i < m_segs.size(); ++i) out.emplace_back(m_segs[i].tick, m_segs[i].bpm);
        return out;
    }
    bool constant() const { return m_segs.size() == 1; }

    /// 20..1000 bpm (NaN: 20). A tempo from a damaged file must not put every note at the same instant.
    static double clampBpm(double bpm) { return bpm > 20.0 ? (bpm < 1000.0 ? bpm : 1000.0) : 20.0; }

private:
    struct Segment {
        double tick;  ///< Where the tempo starts
        double bpm;
        double sec;   ///< Real time at `tick`
    };
    size_t segmentAtTick(double tick) const;
    size_t segmentAtSeconds(double seconds) const;

    std::vector<Segment> m_segs; ///< Never empty; m_segs.front().tick == 0
};

/// Sorts tempo changes and drops the ones that change nothing: changes at tick 0 or before (the
/// initial tempo is `initialBpm`), a later change at the same tick replaces an earlier one, and a
/// change to the tempo already in force is removed. Every importer and the UST reader use this, so
/// one file always gives the same map.
std::vector<TempoChange> normalizedTempoChanges(double initialBpm, std::vector<TempoChange> changes);

/// The tempo map of a project.
inline TempoMap tempoMapOf(const Project& project) { return TempoMap(project.tempo, project.tempoChanges); }

} // namespace utau::core

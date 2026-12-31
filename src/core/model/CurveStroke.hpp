// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "core/model/Models.hpp"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace utau::core {

/// Freehand drawing on a curve: the stretch from `fromMs` to `toMs` becomes the straight line between the two
/// values, whatever points were there. The rest of the curve keeps its shape; `rest` is what an empty one holds.
inline void strokeCurve(std::vector<ValuePoint>& curve, double rest, double fromMs, double fromValue,
                        double toMs, double toValue) {
    if (toMs < fromMs) {
        std::swap(fromMs, toMs);
        std::swap(fromValue, toValue);
    }
    constexpr double kEdgeMs = 5.0; // how fast the curve goes back to what it was
    const auto valueAt = [&](double ms) {
        if (curve.empty()) return rest;
        if (ms <= curve.front().offsetMs) return curve.front().value;
        for (size_t i = 1; i < curve.size(); ++i) {
            if (ms > curve[i].offsetMs) continue;
            const double f = (ms - curve[i - 1].offsetMs) / std::max(1e-6, curve[i].offsetMs - curve[i - 1].offsetMs);
            return curve[i - 1].value + (curve[i].value - curve[i - 1].value) * f;
        }
        return curve.back().value;
    };
    const double lo = fromMs - kEdgeMs, hi = toMs + kEdgeMs;
    std::vector<ValuePoint> drawn{{lo, valueAt(lo)}, {fromMs, fromValue}};
    if (toMs - fromMs >= 0.5) drawn.push_back({toMs, toValue});
    else drawn.back().value = toValue;
    drawn.push_back({hi, valueAt(hi)});
    std::erase_if(curve, [&](const ValuePoint& p) { return p.offsetMs >= lo && p.offsetMs <= hi; });
    const auto at = std::lower_bound(curve.begin(), curve.end(), lo,
                                     [](const ValuePoint& p, double ms) { return p.offsetMs < ms; });
    curve.insert(at, drawn.begin(), drawn.end());
}

/// Undoes the drawing between `fromMs` and `toMs`: that stretch goes back to `natural`, what the note does
/// without a curve. A curve left saying nothing else is emptied. False when there was no curve.
template <typename Natural>
bool eraseCurve(std::vector<ValuePoint>& curve, Natural natural, double fromMs, double toMs) {
    if (curve.empty()) return false;
    if (toMs < fromMs) std::swap(fromMs, toMs);
    double at = fromMs, value = natural(fromMs);
    do { // in short lines, for a natural value that moves along the note (vibrato)
        const double next = std::min(toMs, at + 20.0), nextValue = natural(next);
        strokeCurve(curve, nextValue, at, value, next, nextValue);
        at = next;
        value = nextValue;
    } while (at < toMs);
    if (std::all_of(curve.begin(), curve.end(), [&](const ValuePoint& p) { return std::abs(p.value - natural(p.offsetMs)) < 0.5; })) {
        curve.clear();
    }
    return true;
}

} // namespace utau::core

// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/model/Models.hpp"

#include <algorithm>
#include <array>
#include <string>
#include <vector>

namespace utau::core {

/// Colors given to layers, told apart at a glance. The first is the default of a new project.
inline constexpr std::array<const char*, 8> kLayerPalette = {
    "#00A5E1", "#E05A9F", "#4CAF50", "#FF9800", "#8E5CE6", "#009688", "#D9534F", "#A1887F"};

/// The first palette color that no layer uses; past the end of the palette they repeat in order.
inline std::string freeLayerColor(const std::vector<Track>& tracks) {
    for (const char* color : kLayerPalette) {
        if (std::none_of(tracks.begin(), tracks.end(), [&](const Track& t) { return t.color == color; })) return color;
    }
    return kLayerPalette[tracks.size() % kLayerPalette.size()];
}

/// A layer that repeats the color of one before it gets a free one, so that no two look the same.
inline void giveLayersOwnColors(std::vector<Track>& tracks) {
    std::vector<Track> done; // colors only
    for (Track& t : tracks) {
        if (std::any_of(done.begin(), done.end(), [&](const Track& d) { return d.color == t.color; })) {
            t.color = freeLayerColor(done);
        }
        done.emplace_back().color = t.color;
    }
}

} // namespace utau::core

// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Neural resamplers write their analysis of a recording next to the .wav they are given. They are
// given a link to it in a folder of our cache instead, one folder per recording, so the voicebank
// stays clean and two recordings with the same name never share an analysis.

#include <cstdint>
#include <filesystem>
#include <string>

namespace utau::audio {

/// Link to `wav` in a folder of its own under `cacheDir`, which changes if the recording does (a copy
/// on Windows, where links need a special privilege). Empty on failure.
std::string linkSample(const std::filesystem::path& wav, const std::filesystem::path& cacheDir);

/// Removes the folders under `cacheDir` used longest ago until the rest fits in `limitBytes`.
void trimSampleCache(const std::filesystem::path& cacheDir, std::uint64_t limitBytes);

} // namespace utau::audio

// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>
#include <vector>

namespace utau::core {

/// Whether this build can write MP3 (it was built with the LAME encoder).
bool mp3Available();

/// Writes interleaved float samples as an MP3 file. Fails when MP3 is not available in this build.
bool saveMp3(const std::string& filePath, int sampleRate, const std::vector<float>& samples, int channels,
             int kbps, std::string* errorMsg = nullptr);

} // namespace utau::core

// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>

namespace utau::core {

/// The formats FFmpeg writes from a WAV of the song (WAV and MP3 are written by the program itself).
enum class FfmpegCodec { Flac, Ogg, M4a };

/// Encodes `wavPath` to `outPath` (overwriting it) with the FFmpeg program `ffmpeg`. Runs without a
/// console window. On failure `errorMsg` says why.
bool encodeWithFfmpeg(const std::string& ffmpeg, const std::string& wavPath, const std::string& outPath,
                      FfmpegCodec codec, std::string* errorMsg = nullptr);

} // namespace utau::core

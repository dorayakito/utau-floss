// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/formats/Ffmpeg.hpp"

#include "core/system/Process.hpp"

#include <vector>

namespace utau::core {

bool encodeWithFfmpeg(const std::string& ffmpeg, const std::string& wavPath, const std::string& outPath,
                      FfmpegCodec codec, std::string* errorMsg) {
    std::vector<std::string> argv{ffmpeg, "-hide_banner", "-loglevel", "error", "-y", "-i", wavPath, "-vn"};
    switch (codec) {
    case FfmpegCodec::Flac:
        argv.insert(argv.end(), {"-c:a", "flac"});
        break;
    case FfmpegCodec::Ogg: // Vorbis at about 190 kbit/s
        argv.insert(argv.end(), {"-c:a", "libvorbis", "-q:a", "6"});
        break;
    case FfmpegCodec::M4a:
        argv.insert(argv.end(), {"-c:a", "aac", "-b:a", "256k"});
        break;
    }
    argv.push_back(outPath);

    ChildProcess child;
    if (!child.start(argv, {}, /*quiet=*/true)) {
        if (errorMsg) *errorMsg = "FFmpeg could not be started.";
        return false;
    }
    if (child.wait() != 0) {
        if (errorMsg) *errorMsg = "FFmpeg could not write the file.";
        return false;
    }
    return true;
}

} // namespace utau::core

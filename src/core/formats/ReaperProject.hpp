// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// REAPER project (.rpp) writer: one track per layer, each with its audio file, so the song can be
// mixed in REAPER. Only what this needs is written (tempo, tracks, items); REAPER fills in the rest.

#include "core/model/Models.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace utau::core {

struct ReaperItem {
    std::string file;          ///< Path of the audio, relative to the .rpp's folder when it can be
    std::string name;
    double position = 0.0;     ///< Seconds from the start of the REAPER project
    double length = 0.0;       ///< Seconds
    double sourceOffset = 0.0; ///< Seconds skipped at the start of the file
    double gain = 1.0;         ///< Linear
};

struct ReaperTrack {
    std::string name;
    std::optional<uint32_t> color; ///< 0xRRGGBB
    double volume = 1.0;           ///< Linear gain, 1 = 0 dB
    double pan = 0.0;              ///< -1 (left) .. +1 (right)
    bool muted = false;
    bool solo = false;
    std::vector<ReaperItem> items;
};

struct ReaperTempo {
    double seconds = 0.0;
    double bpm = 120.0;
};

struct ReaperProject {
    int sampleRate = 44100;
    std::vector<ReaperTempo> tempos; ///< The first is the starting tempo; at least one is written
    std::vector<ReaperTrack> tracks;
};

/// The tempo of `project` as REAPER points, from `fromSec` on (which becomes 0 in REAPER).
std::vector<ReaperTempo> reaperTempos(const Project& project, double fromSec);

/// REAPER's source type for an audio file ("WAVE", "FLAC", "MP3", "VORBIS"), by extension; empty if unknown.
std::string reaperSourceType(const std::string& path);

/// A value as a token of the file: quoted with ", ' or ` when it has spaces or quotes.
std::string reaperAtom(const std::string& value);

/// The text of the .rpp (UTF-8, \n line ends).
std::string writeReaperProject(const ReaperProject& project);

} // namespace utau::core

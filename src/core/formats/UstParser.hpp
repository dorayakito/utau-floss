// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/model/Models.hpp"

#include <optional>
#include <string>
#include <vector>

namespace utau::core {

inline constexpr size_t kMaxUstBytes = 64 * 1024 * 1024;
inline constexpr size_t kMaxUstTracks = 256;
inline constexpr size_t kMaxBackings = 32; ///< Instrumentals one project keeps
inline constexpr int kMaxUstSections = 250000;
inline constexpr int kMaxUstTick = 1 << 27; // leave headroom for signed editor coordinates

struct UstPendingPitch {
    std::vector<double> pbw;
    std::vector<double> pby;
    std::vector<PitchCurveType> pbm;
};

/// Parses a single key=value property line of a Note in classic .ust format. A `Tempo=` line is
/// not stored on the note: it is a tempo change, which the reader puts on the project's timeline.
void parseUstNoteProperty(const std::string& key, const std::string& val,
                          Note& note, UstPendingPitch& pending, std::optional<double>& noteTempo);

/// Resolves pending Mode2 PBW/PBY/PBM vectors onto `note.pitchPoints`.
void finalizeUstNotePitch(Note& note, UstPendingPitch& pending);

/// Parses a classic .ust file payload (Shift-JIS or UTF-8) into a Project.
Project parseUst(const std::string& rawBytes);

/// Loads and parses a .ust file from disk.
Project loadUstFile(const std::string& filePath);

/// Leaves the caller's project intact on read/format errors. Older files can
/// have automation in a separate .curves.json file.
bool loadUstFile(const std::string& filePath, Project& out, bool& embeddedCurves);

} // namespace utau::core

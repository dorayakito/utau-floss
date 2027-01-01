// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/model/Models.hpp"

#include <string>
#include <vector>

namespace utau::core {

struct UtauPluginInfo {
    std::string name;
    std::string execute;
    std::string pluginDir;
    std::string ustVersion = "1.2";
    bool allNotes = false;
};

/// Discovers UTAU plugins by scanning `searchDirs` (and 1-level subdirs) for `plugin.txt`.
std::vector<UtauPluginInfo> discoverUtauPlugins(const std::vector<std::string>& searchDirs);

/// Whether `plugin` is the one named by any of `tokens`, by its folder, its plugin.txt name or its program.
/// Case, spaces, '_', '-' and '.' are ignored ("AutoVibrato_v121" matches "autovibrato").
bool utauPluginMatches(const UtauPluginInfo& plugin, const std::vector<std::string>& tokens);

/// Writes a legacy UTAU plugin exchange .ust file (`#SETTING`, `#PREV`, `#0000`.., `#NEXT`).
bool writePluginTempUst(const std::string& filePath,
                        const Project& project,
                        const std::vector<Note>& allNotes,
                        const std::vector<size_t>& targetIndices,
                        const std::string& voiceDir,
                        const std::string& cacheDir,
                        const std::string& ustVersion = "1.2",
                        std::string* errorMsg = nullptr);

/// Parses a modified plugin exchange .ust file and merges `#DELETE`, `#INSERT`, and note edits
/// back into `allNotes` at `targetIndices`.
bool applyPluginTempUst(const std::string& filePath,
                        std::vector<Note>& allNotes,
                        const std::vector<size_t>& targetIndices,
                        std::string* errorMsg = nullptr,
                        double tempo = 120.0);

/// The Wine that runs .exe tools, empty if there is none: the one in UTAU_WINE, then PATH, then the
/// places where Homebrew, MacPorts and the Mac apps (Wine, CrossOver, Whisky) keep it. A program
/// opened from the Finder does not get the PATH of the terminal.
std::string findWine();

/// The start of a command that runs a .exe through `wine`. Without the window Wine opens when a program
/// fails: nothing goes on until it is closed, and a resampler would open one per note.
std::vector<std::string> wineCommand(const std::string& wine);

/// Executes a plugin binary/script (or .exe via wine on Linux) with `tempUstPath`.
bool executeUtauPlugin(const UtauPluginInfo& plugin,
                       const std::string& tempUstPath,
                       std::string* errorMsg = nullptr);

} // namespace utau::core

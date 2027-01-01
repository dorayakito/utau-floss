// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Resamplers and wavtools that are programs of their own. Outside Windows, the .exe ones go through Wine.

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace utau::audio {

/// Runs a program to its end. True if it ended well.
///
/// When `cancel` turns true it returns at once, false, and the program goes on alone: some take a minute,
/// and stopping one could leave a broken file of analysis in the voicebank. `held` is let go when the
/// program ends, whichever comes last.
///
/// Once Wine has a problem no .exe is started until retryWine(): the system may show an error for each.
bool runExternalTool(const std::string& executablePath, const std::vector<std::string>& args,
                     const std::atomic<bool>* cancel = nullptr, std::shared_ptr<void> held = {});

enum class WineProblem {
    None,
    Missing,
    Blocked, ///< The system killed it, as macOS does with a program that is not signed
    Failed,  ///< It opened, but could not run even its own programs
};
WineProblem wineProblem();
void retryWine();
/// True while the first .exe waits for Wine to open. It takes a minute when Wine prepares its folder.
bool wineStarting();
/// Called when wineStarting() changes and once per problem, on the thread that was rendering.
void setWineHandler(std::function<void()> handler);

} // namespace utau::audio

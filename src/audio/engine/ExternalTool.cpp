// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/engine/ExternalTool.hpp"
#include "core/system/Process.hpp"
#include "core/system/UtauPlugin.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <mutex>
#include <thread>
#include <utility>

namespace utau::audio {

namespace {

using namespace std::chrono_literals;

std::atomic<WineProblem> g_problem{WineProblem::None};
std::atomic<bool> g_starting{false};
std::mutex g_handlerMutex;
std::function<void()> g_handler;

void tell() {
    std::lock_guard lock(g_handlerMutex);
    if (g_handler) g_handler();
}

bool cancelled(const std::atomic<bool>* cancel) { return cancel && cancel->load(); }

/// The exit code, or -1 when the program did not start, was killed or was left running.
int runTool(const std::vector<std::string>& command, const std::atomic<bool>* cancel, std::shared_ptr<void> held) {
    if (!cancel) return core::runProcess(command);
    core::ChildProcess child;
    if (!child.start(command)) return -1;
    while (child.running()) {
        if (cancelled(cancel)) {
            std::thread([child = std::move(child), held = std::move(held)]() mutable { child.wait(); }).detach();
            return -1;
        }
        std::this_thread::sleep_for(2ms);
    }
    return child.wait();
}

#if !defined(_WIN32)
bool isWindowsProgram(const std::string& path) {
    std::string ext = std::filesystem::path(path).extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext == ".exe";
}

void reportWine(WineProblem problem) {
    if (g_problem.exchange(problem) == WineProblem::None) tell();
}

/// Runs a program of Wine's own once: a Wine that is broken may hang, and a tool may take long for good
/// reasons, so only this has a time limit.
bool wineWorks(const std::string& wine, const std::atomic<bool>* cancel) {
    static std::timed_mutex mutex;
    static bool works = false; // it has run a program since this one was opened
    std::unique_lock lock(mutex, std::defer_lock);
    while (!lock.try_lock_for(20ms)) {
        if (cancelled(cancel)) return false;
    }
    if (works) return true;
    if (cancelled(cancel) || wineProblem() != WineProblem::None) return false;

    g_starting.store(true);
    tell();
    std::vector<std::string> command = core::wineCommand(wine);
    command.insert(command.end(), {"cmd", "/c", "exit", "0"});
    core::ChildProcess child;
    bool late = !child.start(command, {}, true);
    for (const auto start = std::chrono::steady_clock::now(); !late && !cancelled(cancel) && child.running();) {
        std::this_thread::sleep_for(10ms);
        late = std::chrono::steady_clock::now() - start > 3min;
    }
    const bool gaveUp = cancelled(cancel);
    if (late || gaveUp) child.terminate();
    const int status = child.wait();
    works = !late && !gaveUp && status == 0;
    g_starting.store(false);
    tell();
    if (!works && !gaveUp) reportWine(!late && status < 0 ? WineProblem::Blocked : WineProblem::Failed);
    return works;
}
#endif

} // namespace

WineProblem wineProblem() { return g_problem.load(); }

bool wineStarting() { return g_starting.load(); }

void retryWine() { g_problem.store(WineProblem::None); }

void setWineHandler(std::function<void()> handler) {
    std::lock_guard lock(g_handlerMutex);
    g_handler = std::move(handler);
}

bool runExternalTool(const std::string& executablePath, const std::vector<std::string>& args,
                     const std::atomic<bool>* cancel, std::shared_ptr<void> held) {
    if (executablePath.empty() || cancelled(cancel)) return false;
    std::vector<std::string> command;
#if !defined(_WIN32)
    const bool wineNeeded = isWindowsProgram(executablePath);
    if (wineNeeded) {
        if (wineProblem() != WineProblem::None) return false;
        const std::string wine = core::findWine();
        if (wine.empty()) {
            reportWine(WineProblem::Missing);
            return false;
        }
        if (!wineWorks(wine, cancel)) return false;
        command = core::wineCommand(wine);
    }
#endif
    command.push_back(executablePath);
    command.insert(command.end(), args.begin(), args.end());
    const int status = runTool(command, cancel, std::move(held));
#if !defined(_WIN32)
    // A program that fails inside Wine still gives an exit code.
    if (wineNeeded && status < 0 && !cancelled(cancel)) reportWine(WineProblem::Blocked);
#endif
    return status == 0;
}

} // namespace utau::audio

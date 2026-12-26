// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/system/CrashLog.hpp"
#include "core/system/TempFiles.hpp"
#include "core/system/ThreadGroup.hpp"

#include <chrono>
#include <csignal>
#include <cstdio>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <thread>

#if !defined(_WIN32)
#include <sys/wait.h>
#include <unistd.h>
#endif

using namespace utau::core;
namespace fs = std::filesystem;

namespace {

void check(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
}

void backgroundWork() {
    std::atomic<int> turns{0};
    bool left = false;
    {
        ThreadGroup group;
        group.run([&](const std::atomic<bool>& stop) {
            while (!stop) {
                ++turns;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            left = true;
        });
        while (turns == 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    check(left, "the owner waits for its thread, which is told to stop");
}

#if !defined(_WIN32) // the crash is made in a child process
/// Runs `body` in a child that has the log open, and waits for it to die.
template <typename Body> void inChild(const std::string& folder, Body body) {
    const pid_t child = fork();
    if (child == 0) {
        startCrashLog(folder, "header");
        body();
        _exit(0);
    }
    int status = 0;
    check(child > 0 && waitpid(child, &status, 0) == child, "child");
}

void crashes() {
    const fs::path dir = uniqueTempPath("crash-tests-", "");
    struct Cleanup { fs::path dir; ~Cleanup() { std::error_code ec; fs::remove_all(dir, ec); } } cleanup{dir};
    const std::string folder = dir.string();

    inChild(folder, [] { logLine("closing well"); closeCrashLog(); });
    check(takeCrashLog(folder).empty() && problemReport(folder, "").empty(), "a proper close leaves nothing");

    inChild(folder, [] { logLine("opening /home/someone/song.ust"); std::raise(SIGSEGV); });
    const std::string report = problemReport(folder, "/home/someone");
    check(report.find("header") == 0 && report.find("SIGSEGV") != std::string::npos, "the crash is in the report");
    check(report.find("opening ~/song.ust") != std::string::npos && report.find("someone") == std::string::npos,
          "the home folder is not in the report");
    check(!takeCrashLog(folder).empty(), "the next start is told");
    check(takeCrashLog(folder).empty(), "once");
    check(!problemReport(folder, "").empty(), "the report stays available");

    inChild(folder, [] { std::thread([] { throw std::runtime_error("boom"); }).join(); });
    check(problemReport(folder, "").find("uncaught exception: boom") != std::string::npos, "an uncaught exception is named");
}
#endif

} // namespace

int main() {
    try {
        backgroundWork();
#if !defined(_WIN32)
        crashes();
#endif
    } catch (const std::exception& e) {
        std::fprintf(stderr, "Crash log test failed: %s\n", e.what());
        return 1;
    }
    return 0;
}

// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/system/CrashLog.hpp"

#include <algorithm>
#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <vector>

#if defined(_WIN32)
#include <io.h>
#include <process.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif
#if defined(__APPLE__) || defined(__GLIBC__)
#include <execinfo.h>
#define UTAU_HAS_BACKTRACE 1
#endif

namespace utau::core {

namespace fs = std::filesystem;

namespace {

constexpr size_t kMaxBytes = 512 * 1024;
constexpr size_t kKeptLogs = 8;

std::mutex g_mutex;
std::FILE* g_file = nullptr;
size_t g_written = 0;
fs::path g_session;
// The crash handlers may not allocate: their paths are made ready beforehand.
char g_sessionName[1024] = {};
char g_crashName[1024] = {};
std::atomic<bool> g_crashed{false};
std::terminate_handler g_previousTerminate = nullptr;

int processId() {
#if defined(_WIN32)
    return _getpid();
#else
    return static_cast<int>(getpid());
#endif
}

/// Writes the mark and turns the session log into a crash log. Only calls that are safe in a handler.
void markCrash(const char* what) {
    if (!g_file || g_crashed.exchange(true)) return;
#if defined(_WIN32)
    const int fd = _fileno(g_file);
    const auto put = [fd](const char* s) { _write(fd, s, static_cast<unsigned>(std::strlen(s))); };
#else
    const int fd = fileno(g_file);
    const auto put = [fd](const char* s) { [[maybe_unused]] const auto n = ::write(fd, s, std::strlen(s)); };
#endif
    put("\nCRASH: ");
    put(what);
    put("\n");
#if defined(UTAU_HAS_BACKTRACE)
    void* frames[64];
    backtrace_symbols_fd(frames, backtrace(frames, 64), fd);
#endif
#if defined(_WIN32)
    std::fclose(g_file); // Windows does not rename an open file
    g_file = nullptr;
#endif
    std::rename(g_sessionName, g_crashName);
}

const char* signalName(int sig) {
    switch (sig) {
    case SIGSEGV: return "invalid memory access (SIGSEGV)";
    case SIGABRT: return "abort (SIGABRT)";
    case SIGFPE: return "arithmetic error (SIGFPE)";
    case SIGILL: return "illegal instruction (SIGILL)";
#if !defined(_WIN32)
    case SIGBUS: return "bus error (SIGBUS)";
#endif
    default: return "signal";
    }
}

#if defined(__ANDROID__)
struct sigaction g_system[NSIG]; ///< Android's own handlers, which write the stack in the device's log
#endif

extern "C" void onSignal(int sig) {
    markCrash(signalName(sig));
#if defined(__ANDROID__)
    sigaction(sig, &g_system[sig], nullptr);
    if (sig == SIGABRT) std::raise(sig); // delivered on return; the others happen again by themselves
    return;
#endif
    std::signal(sig, SIG_DFL); // die the way the system would have
    std::raise(sig);
}

[[noreturn]] void onTerminate() {
    char what[512] = "std::terminate";
    if (const auto current = std::current_exception()) {
        try {
            std::rethrow_exception(current);
        } catch (const std::exception& e) {
            std::snprintf(what, sizeof what, "uncaught exception: %s", e.what());
        } catch (...) {
            std::snprintf(what, sizeof what, "uncaught exception of an unknown type");
        }
    }
    markCrash(what);
    if (g_previousTerminate) g_previousTerminate();
    std::abort();
}

#if defined(_WIN32)
LONG WINAPI onException(EXCEPTION_POINTERS* info) {
    char what[64];
    std::snprintf(what, sizeof what, "exception 0x%08lX", info->ExceptionRecord->ExceptionCode);
    markCrash(what);
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif

/// The logs of one kind ("crash-" or "session-"), newest first.
std::vector<fs::path> logs(const fs::path& folder, const std::string& prefix) {
    std::vector<std::pair<fs::file_time_type, fs::path>> found;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->path().filename().string().rfind(prefix, 0) != 0) continue;
        std::error_code time;
        found.emplace_back(it->last_write_time(time), it->path());
    }
    std::sort(found.rbegin(), found.rend());
    std::vector<fs::path> out;
    for (auto& f : found) out.push_back(std::move(f.second));
    return out;
}

} // namespace

void startCrashLog(const std::string& folder, const std::string& header) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_file) return;
    std::error_code ec;
    fs::create_directories(folder, ec);
    for (const char* prefix : {"crash-", "session-"}) {
        const auto old = logs(folder, prefix);
        for (size_t i = kKeptLogs; i < old.size(); ++i) fs::remove(old[i], ec);
    }
    const std::string id = std::to_string(processId());
    g_session = fs::path(folder) / ("session-" + id + ".log");
    const std::string session = g_session.string();
    const std::string crash = (fs::path(folder) / ("crash-" + id + ".log")).string();
    if (session.size() >= sizeof g_sessionName || crash.size() >= sizeof g_crashName) return;
    std::memcpy(g_sessionName, session.c_str(), session.size() + 1);
    std::memcpy(g_crashName, crash.c_str(), crash.size() + 1);
    g_file = std::fopen(g_sessionName, "wb");
    if (!g_file) return;
    g_written = 0;
    g_crashed = false;
    std::fprintf(g_file, "%s\n", header.c_str());
    std::fflush(g_file);

#if defined(UTAU_HAS_BACKTRACE)
    void* warm[1];
    backtrace(warm, 1); // loads what backtrace needs now, not inside a handler
#endif
    g_previousTerminate = std::set_terminate(onTerminate);
#if defined(_WIN32)
    SetUnhandledExceptionFilter(onException);
    std::signal(SIGABRT, onSignal);
#else
    static std::vector<char> stack(1 << 16); // a stack of its own, for when the program's overflowed
    stack_t alternate{};
    alternate.ss_sp = stack.data();
    alternate.ss_size = stack.size();
    sigaltstack(&alternate, nullptr);
    for (int sig : {SIGSEGV, SIGABRT, SIGFPE, SIGILL, SIGBUS}) {
        struct sigaction action {};
        action.sa_handler = onSignal;
        action.sa_flags = SA_ONSTACK;
        sigemptyset(&action.sa_mask);
#if defined(__ANDROID__)
        sigaction(sig, &action, &g_system[sig]);
#else
        sigaction(sig, &action, nullptr);
#endif
    }
#endif
}

void logLine(std::string_view line) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_file || g_written > kMaxBytes) return;
    std::fwrite(line.data(), 1, line.size(), g_file);
    std::fputc('\n', g_file);
    std::fflush(g_file);
    g_written += line.size() + 1;
}

void closeCrashLog() {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_file) return;
    std::fclose(g_file);
    g_file = nullptr;
    std::error_code ec;
    fs::remove(g_session, ec);
}

std::string takeCrashLog(const std::string& folder) {
    std::string newest;
    for (const fs::path& log : logs(folder, "crash-")) {
        std::error_code ec;
        const fs::path seen = log.parent_path() / ("crash-seen-" + log.filename().string().substr(6));
        if (log.filename().string().rfind("crash-seen-", 0) == 0) continue;
        fs::rename(log, seen, ec);
        if (!ec && newest.empty()) newest = seen.string();
    }
    return newest;
}

std::string problemReport(const std::string& folder, const std::string& home) {
    auto found = logs(folder, "crash-");
    if (found.empty()) {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_file) found.push_back(g_session);
    }
    if (found.empty()) return {};
    std::ifstream in(found.front(), std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    std::string out = text.str();
    if (home.size() > 1) {
        for (size_t at = out.find(home); at != std::string::npos; at = out.find(home, at + 1)) out.replace(at, home.size(), "~");
    }
    return out;
}

} // namespace utau::core

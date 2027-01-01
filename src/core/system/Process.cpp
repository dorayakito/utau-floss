// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/system/Process.hpp"

#include <chrono>
#include <thread>
#include <utility>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <process.h>
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace utau::core {

#if defined(_WIN32)

namespace {

std::wstring toWide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

// Quotes one argument the way the MSVC runtime expects to read it back.
std::wstring quoteArg(const std::wstring& arg) {
    if (!arg.empty() && arg.find_first_of(L" \t\"") == std::wstring::npos) return arg;
    std::wstring out = L"\"";
    size_t backslashes = 0;
    for (const wchar_t c : arg) {
        if (c == L'\\') {
            ++backslashes;
            continue;
        }
        if (c == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
        } else {
            out.append(backslashes, L'\\');
        }
        backslashes = 0;
        out.push_back(c);
    }
    out.append(backslashes * 2, L'\\');
    out.push_back(L'"');
    return out;
}

} // namespace

struct ChildProcess::Impl {
    HANDLE process = nullptr;
    HANDLE nullHandle = nullptr;
    DWORD exitCode = static_cast<DWORD>(-1);
    bool ended = false;

    void close() {
        if (process) CloseHandle(process);
        process = nullptr;
    }
};

ChildProcess::ChildProcess() : m_impl(std::make_unique<Impl>()) {}

ChildProcess::~ChildProcess() {
    if (m_impl) {
        m_impl->close();
        if (m_impl->nullHandle) CloseHandle(m_impl->nullHandle);
    }
}

ChildProcess::ChildProcess(ChildProcess&&) noexcept = default;
ChildProcess& ChildProcess::operator=(ChildProcess&&) noexcept = default;

bool ChildProcess::start(const std::vector<std::string>& argv, const std::string& workingDir, bool quiet) {
    if (argv.empty() || m_impl->process) return false;
    std::wstring commandLine;
    for (const std::string& a : argv) {
        if (!commandLine.empty()) commandLine.push_back(L' ');
        commandLine += quoteArg(toWide(a));
    }
    const std::wstring dir = toWide(workingDir);

    STARTUPINFOW info{};
    info.cb = sizeof info;
    if (quiet) {
        SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
        m_impl->nullHandle = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                         &sa, OPEN_EXISTING, 0, nullptr);
        info.dwFlags = STARTF_USESTDHANDLES;
        info.hStdInput = info.hStdOutput = info.hStdError = m_impl->nullHandle;
    }
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> buf(commandLine.begin(), commandLine.end());
    buf.push_back(L'\0');
    const BOOL ok = CreateProcessW(nullptr, buf.data(), nullptr, nullptr, quiet ? TRUE : FALSE,
                                   CREATE_NO_WINDOW, nullptr, dir.empty() ? nullptr : dir.c_str(), &info, &pi);
    if (!ok) return false;
    CloseHandle(pi.hThread);
    m_impl->process = pi.hProcess;
    m_impl->ended = false;
    return true;
}

bool ChildProcess::running() {
    if (!m_impl->process) return false;
    if (m_impl->ended) return false;
    if (WaitForSingleObject(m_impl->process, 0) != WAIT_TIMEOUT) {
        GetExitCodeProcess(m_impl->process, &m_impl->exitCode);
        m_impl->ended = true;
        return false;
    }
    return true;
}

int ChildProcess::wait() {
    if (!m_impl->process) return -1;
    WaitForSingleObject(m_impl->process, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(m_impl->process, &code);
    m_impl->ended = true;
    return static_cast<int>(code);
}

void ChildProcess::terminate() {
    if (!m_impl->process) return;
    if (!m_impl->ended && WaitForSingleObject(m_impl->process, 0) == WAIT_TIMEOUT) {
        TerminateProcess(m_impl->process, 1);
        WaitForSingleObject(m_impl->process, 2000);
    }
    m_impl->ended = true;
    m_impl->close();
}

long long currentProcessId() { return static_cast<long long>(GetCurrentProcessId()); }

#else // POSIX

struct ChildProcess::Impl {
    pid_t pid = -1;
    int exitCode = -1; ///< Once it has ended
};

ChildProcess::ChildProcess() : m_impl(std::make_unique<Impl>()) {}

ChildProcess::~ChildProcess() = default;
ChildProcess::ChildProcess(ChildProcess&&) noexcept = default;
ChildProcess& ChildProcess::operator=(ChildProcess&&) noexcept = default;

bool ChildProcess::start(const std::vector<std::string>& argv, const std::string& workingDir, bool quiet) {
    if (argv.empty() || m_impl->pid > 0) return false;
    // Everything the child needs is prepared before fork(), so it only makes system calls.
    std::vector<char*> cArgs;
    cArgs.reserve(argv.size() + 1);
    for (const std::string& a : argv) cArgs.push_back(const_cast<char*>(a.c_str()));
    cArgs.push_back(nullptr);
    const std::string dir = workingDir;

    const pid_t pid = ::fork();
    if (pid < 0) return false;
    if (pid == 0) {
        if (quiet) {
            const int null = ::open("/dev/null", O_RDWR);
            if (null >= 0) {
                ::dup2(null, STDIN_FILENO);
                ::dup2(null, STDOUT_FILENO);
                ::dup2(null, STDERR_FILENO);
            }
        }
        if (!dir.empty() && ::chdir(dir.c_str()) != 0) _exit(127);
        ::execvp(cArgs[0], cArgs.data());
        _exit(127);
    }
    m_impl->pid = pid;
    return true;
}

bool ChildProcess::running() {
    if (m_impl->pid <= 0) return false;
    int status = 0;
    const pid_t done = ::waitpid(m_impl->pid, &status, WNOHANG);
    if (done == 0) return true;
    m_impl->pid = -1;
    if (done > 0 && WIFEXITED(status)) m_impl->exitCode = WEXITSTATUS(status);
    return false;
}

int ChildProcess::wait() {
    if (m_impl->pid <= 0) return m_impl->exitCode;
    int status = 0;
    while (::waitpid(m_impl->pid, &status, 0) < 0) {
        if (errno != EINTR) {
            m_impl->pid = -1;
            return -1;
        }
    }
    m_impl->pid = -1;
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

void ChildProcess::terminate() {
    if (m_impl->pid <= 0) return;
    int status = 0;
    ::kill(m_impl->pid, SIGTERM);
    for (int i = 0; i < 100; ++i) {
        if (::waitpid(m_impl->pid, &status, WNOHANG) != 0) {
            m_impl->pid = -1;
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    ::kill(m_impl->pid, SIGKILL);
    ::waitpid(m_impl->pid, &status, 0);
    m_impl->pid = -1;
}

long long currentProcessId() { return static_cast<long long>(::getpid()); }

#endif

int runProcess(const std::vector<std::string>& argv, const std::string& workingDir) {
    ChildProcess child;
    if (!child.start(argv, workingDir)) return -1;
    return child.wait();
}

} // namespace utau::core

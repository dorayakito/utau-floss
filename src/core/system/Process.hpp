// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <memory>
#include <string>
#include <vector>

namespace utau::core {

/// A child process started without a console window. argv[0] is looked up on PATH.
class ChildProcess {
public:
    ChildProcess();
    ~ChildProcess(); ///< Does not stop the child: call terminate() first if it must end.
    ChildProcess(ChildProcess&&) noexcept;
    ChildProcess& operator=(ChildProcess&&) noexcept;
    ChildProcess(const ChildProcess&) = delete;
    ChildProcess& operator=(const ChildProcess&) = delete;

    /// Starts the program. With `quiet`, its input and output go to the null device.
    bool start(const std::vector<std::string>& argv, const std::string& workingDir = {}, bool quiet = false);
    /// True while the child runs. Reaps it once it has ended.
    bool running();
    /// Waits for the child to end. Returns its exit code, or -1 if it was never started or was killed.
    int wait();
    /// Asks the child to stop, then forces it to stop after about a second.
    void terminate();

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

/// Runs a program to its end and returns its exit code, or -1 if it could not be started.
int runProcess(const std::vector<std::string>& argv, const std::string& workingDir = {});

/// Id of this process, for telling a child who its parent is.
long long currentProcessId();

} // namespace utau::core

// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// A log of each run that stays on this machine, so a crash leaves something to report. Nothing is
// sent anywhere: the person copies the report when they want to.

#include <string>
#include <string_view>

namespace utau::core {

/// Opens this run's log in `folder` and installs the handlers that mark it when the program dies.
/// Call once, early. `header` goes at the top (version and system).
void startCrashLog(const std::string& folder, const std::string& header);

/// Adds a line to this run's log; nothing before startCrashLog. The log stops growing at 512 KB.
void logLine(std::string_view line);

/// Removes this run's log: the program is closing as it should.
void closeCrashLog();

/// The log left by a run that crashed and was not looked at yet (its path), or empty. Asking marks
/// it as looked at.
std::string takeCrashLog(const std::string& folder);

/// The text of the report: the newest crash, or this run's log when nothing crashed. `home` is
/// written as "~", so the report does not carry the user's name.
std::string problemReport(const std::string& folder, const std::string& home);

} // namespace utau::core

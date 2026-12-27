// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The video cards of the computer that the neural resampler (hifisampler) can run on.

#include <string>
#include <vector>

namespace utau::core {

struct Gpu {
    std::string name; ///< As the system names it, e.g. "NVIDIA GeForce RTX 4060"
    int index = -1;   ///< What picks it: the DirectML adapter on Windows, the CUDA device on Linux; -1 on Apple systems
};

/// The cards found, in the system's order: on Windows the hardware adapters, on Linux the NVIDIA cards
/// (the only ones hifisampler accelerates there), on Apple systems the Metal devices.
std::vector<Gpu> listGpus();

/// Sets the environment variable `name` to `value`, or removes it when `value` is empty. Programs
/// started afterwards inherit it.
void setEnvironment(const char* name, const std::string& value);

} // namespace utau::core

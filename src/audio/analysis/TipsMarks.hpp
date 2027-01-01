// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// The .pmk files of the TIPS resampler: one pitch mark per period of the voice. TIPS makes them when they
// are missing, but takes about a minute per recording where its old arithmetic is emulated (Apple chips).

#include "core/formats/FrqFile.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace utau::audio {

struct TipsMark {
    std::uint32_t position = 0; ///< In samples
    std::uint32_t period = 0;   ///< In samples; kTipsUnvoiced where there is no voice
};

constexpr std::uint32_t kTipsUnvoiced = 49;

/// Marks at the same point of every period, as TIPS places them: at the phase of the fundamental where
/// the loudest peak of each voiced part is.
std::vector<TipsMark> tipsMarks(const core::WavData& wav, const core::FrqData& frq);

/// "a.wav" -> "a_wav.pmk"
std::string tipsMarksPath(const std::string& wavPath);

/// Writes the .pmk next to the recording if there is none. False if there is still none.
bool ensureTipsMarks(const std::string& wavPath, const core::WavData& wav);

} // namespace utau::audio

// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// .frq tables made by one of several F0 estimators.

#include "core/formats/FrqFile.hpp"

namespace utau::audio {

enum class FrqMethod {
    Autocorrelation = 0, ///< The quick built-in one, also used when a render finds no .frq
    Pyin,                ///< Probabilistic YIN (libpyin): steady, few octave errors
    Harvest,             ///< WORLD Harvest: the most robust, the slowest
    Dio,                 ///< WORLD DIO refined by StoneMask: fast
};

constexpr int kFrqMethodCount = 4;

/// Short name for menus and settings ("autocorrelation", "pyin", "harvest", "dio").
const char* frqMethodId(FrqMethod method);
FrqMethod frqMethodFromId(const char* id);

/// The .frq table of a recording: frame i is centred on sample i * samplesPerFrq.
/// Thread-safe; Harvest takes about a second per few seconds of audio.
core::FrqData analyzeFrq(const core::WavData& wav, FrqMethod method, int samplesPerFrq = 256);

} // namespace utau::audio

// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/model/Models.hpp"

#include <functional>
#include <string>
#include <vector>

namespace utau::core {

enum class BankProblem {
    MissingWav,               ///< The entry's WAV is not in the bank folder (error)
    DuplicateAlias,           ///< Two entries have the same alias (warning)
    OverlapAbovePreutterance, ///< Overlap is longer than the preutterance (warning)
    MissingFrq,               ///< No .frq analysis for the WAV, so it is made at render time (info)
    SampleRate,               ///< The WAV is not 44.1 kHz and is converted (info)
};

enum class BankSeverity { Error, Warning, Info };

struct BankIssue {
    BankProblem problem;
    BankSeverity severity;
    int entry = -1;             ///< Index into the entries
    std::string alias;          ///< The alias of the entry
    std::string wavFile;        ///< The WAV of the entry
    std::string otherWav;       ///< DuplicateAlias: the WAV of the other entry that has the alias
    double overlapMs = 0.0, preutteranceMs = 0.0; ///< OverlapAbovePreutterance
    int sampleRate = 0;         ///< SampleRate
    int owners = 0;             ///< DuplicateAlias: how many entries have the alias
};

/// What the check needs to know about the files next to the oto.ini.
struct BankFiles {
    std::function<bool(const std::string& wavName)> wavExists;
    std::function<bool(const std::string& wavName)> frqExists;
    std::function<int(const std::string& wavName)> sampleRate; ///< 0 when unknown
};

/// Sample rate of a WAV file, read from its header (0 when it is not a readable WAV).
int wavSampleRateFromHeader(const std::string& filePath);

/// Checks the entries of a voicebank: missing files, aliases that repeat, overlaps that go past the
/// preutterance, missing .frq and sample rates that are converted on render.
std::vector<BankIssue> checkBank(const std::vector<OtoEntry>& entries, const BankFiles& files);

} // namespace utau::core

// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/tools/BankCheck.hpp"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <map>

namespace utau::core {

int wavSampleRateFromHeader(const std::string& filePath) {
    std::ifstream file(filePath, std::ios::binary);
    char riff[12];
    if (!file.read(riff, 12) || std::memcmp(riff, "RIFF", 4) != 0 || std::memcmp(riff + 8, "WAVE", 4) != 0) return 0;
    // Chunks follow the RIFF header.
    while (file) {
        char head[8];
        if (!file.read(head, 8)) break;
        uint32_t size = 0;
        for (int i = 3; i >= 0; --i) size = (size << 8) | static_cast<unsigned char>(head[4 + i]);
        if (std::memcmp(head, "fmt ", 4) == 0) {
            unsigned char fmt[8];
            if (size < 8 || !file.read(reinterpret_cast<char*>(fmt), 8)) return 0;
            // fmt: format (2 bytes), channels (2), then the sample rate (4).
            return static_cast<int>(fmt[4] | (fmt[5] << 8) | (fmt[6] << 16) | (static_cast<uint32_t>(fmt[7]) << 24));
        }
        file.seekg(size + (size & 1), std::ios::cur);
    }
    return 0;
}

std::vector<BankIssue> checkBank(const std::vector<OtoEntry>& entries, const BankFiles& files) {
    std::vector<BankIssue> issues;
    std::map<std::string, std::vector<int>> byAlias;
    for (int i = 0; i < static_cast<int>(entries.size()); ++i) {
        const OtoEntry& e = entries[static_cast<size_t>(i)];
        byAlias[e.alias.empty() ? e.wavFile : e.alias].push_back(i);

        const bool hasWav = !files.wavExists || files.wavExists(e.wavFile);
        if (!hasWav) {
            issues.push_back({BankProblem::MissingWav, BankSeverity::Error, i, e.alias, e.wavFile, {}});
            continue; // the other checks need the file
        }
        if (e.overlapMs > e.preutteranceMs) {
            BankIssue issue{BankProblem::OverlapAbovePreutterance, BankSeverity::Warning, i, e.alias, e.wavFile, {}};
            issue.overlapMs = e.overlapMs;
            issue.preutteranceMs = e.preutteranceMs;
            issues.push_back(issue);
        }
        if (files.frqExists && !files.frqExists(e.wavFile)) {
            issues.push_back({BankProblem::MissingFrq, BankSeverity::Info, i, e.alias, e.wavFile, {}});
        }
        const int rate = files.sampleRate ? files.sampleRate(e.wavFile) : 0;
        if (rate > 0 && rate != 44100) {
            BankIssue issue{BankProblem::SampleRate, BankSeverity::Info, i, e.alias, e.wavFile, {}};
            issue.sampleRate = rate;
            issues.push_back(issue);
        }
    }
    for (const auto& [alias, owners] : byAlias) {
        if (owners.size() < 2) continue;
        for (int i : owners) {
            BankIssue issue{BankProblem::DuplicateAlias, BankSeverity::Warning, i, alias, entries[static_cast<size_t>(i)].wavFile, {}};
            issue.owners = static_cast<int>(owners.size());
            // The other WAV that has the alias, for the message.
            for (int j : owners) {
                if (j != i) issue.otherWav = entries[static_cast<size_t>(j)].wavFile;
            }
            issues.push_back(issue);
        }
    }
    return issues;
}

} // namespace utau::core

// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later AND LGPL-3.0-or-later
#pragma once

#include "core/model/Models.hpp"

#include <functional>
#include <string>
#include <vector>

namespace utau::audio {

struct WavtoolSegment {
    std::vector<float> audio;
    size_t startSample = 0;
    double overlapSec = 0.015;
    double targetF0Hz = 220.0;
    core::Envelope envelope;
    double overlapF0Hz = 0.0;  ///< Actual F0 at overlap window (0 -> use targetF0Hz)
    size_t targetSamples = 0;  ///< Exact output length to mix after headSkip (0 -> audio.size())
    bool fadeOutTail = true;   ///< Apply 5ms end anti-click fade (false if next note crossfades tail)
};

class IWavtool {
public:
    virtual ~IWavtool() = default;
    virtual std::string name() const = 0;
    virtual bool needsPhaseMargin() const { return true; }
    virtual void appendSegment(std::vector<float>& mixBuffer, size_t& prevEndSample,
                               int sampleRate, const WavtoolSegment& seg) const = 0;
};

/// Native wavtool based on wavtool-yawu (Copyright (C) 2015 StarBrilliant, LGPL-3.0)
/// with NCC phase-aligned overlap crossfading.
class YawuWavtool final : public IWavtool {
public:
    std::string name() const override { return "wavtool-yawu (Native LGPL-3.0)"; }
    void appendSegment(std::vector<float>& mixBuffer, size_t& prevEndSample,
                       int sampleRate, const WavtoolSegment& seg) const override;
};

using BuiltinWavtool = YawuWavtool;

/// Additive wavtool-yawu mix. Uses the drawn envelope without phase shifts or extra fades.
class ClassicWavtool final : public IWavtool {
public:
    std::string name() const override { return "wavtool-yawu (Classic)"; }
    bool needsPhaseMargin() const override { return false; }
    void appendSegment(std::vector<float>& mixBuffer, size_t& prevEndSample,
                       int sampleRate, const WavtoolSegment& seg) const override;
};

/// External classic UTAU wavtool CLI wrapper (native ELF or .exe via Wine).
class ExternalWavtool final : public IWavtool {
public:
    explicit ExternalWavtool(std::string executablePath);

    std::string name() const override;
    bool needsPhaseMargin() const override { return false; }
    const std::string& executablePath() const { return m_executablePath; }
    void appendSegment(std::vector<float>& mixBuffer, size_t& prevEndSample,
                       int sampleRate, const WavtoolSegment& seg) const override;

private:
    std::string m_executablePath;
};

/// Shared POSIX process runner (automatically prepends "wine" for .exe binaries). Once Wine has a
/// problem, no .exe is started until retryWine(): the system may show an error for each attempt.
bool runExternalTool(const std::string& executablePath, const std::vector<std::string>& args);

enum class WineProblem {
    None,
    Missing,
    Blocked, ///< The system killed it, as macOS does with a program that is not signed
    Failed,  ///< It opened, but could not run even its own programs
};
WineProblem wineProblem();
void retryWine();
/// True while the first .exe waits for Wine to open. It takes a minute when Wine prepares its folder.
bool wineStarting();
/// Gives up that wait, before joining a thread that may be in it.
void cancelWineStart();
/// Called once per problem, on the thread that was rendering.
void setWineProblemHandler(std::function<void(WineProblem)> handler);

} // namespace utau::audio

// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "audio/resamplers/Resampler.hpp"

#include <cstdint>
#include <filesystem>
#include <memory>

namespace utau::audio {

/// hifisampler (Melos), a neural resampler installed from Features. Its command line is the classic
/// one, but the work is done by a server that keeps the models in memory: this class starts it with
/// the first note and stops it when destroyed. The server also ends with the program, or after some
/// minutes without notes.
class HifisamplerResampler final : public IResampler {
public:
    /// Where the models run.
    struct Device {
        bool gpu = false; ///< The video card: DirectML on Windows, CUDA on Linux, CoreML on Apple systems
        int index = -1;   ///< Which card (core::Gpu::index); -1 = the server's choice
        bool operator==(const Device&) const = default;
    };

    /// `folder` is where the package was unpacked; its caches are trimmed to `cacheLimitBytes`.
    HifisamplerResampler(const std::filesystem::path& folder, std::uint64_t cacheLimitBytes, Device device);
    ~HifisamplerResampler() override;

    std::string name() const override { return "hifisampler (Melos)"; }
    std::vector<float> resample(const ResampleRequest& req) const override;
    bool supportsParallel() const override { return true; }
    const Device& device() const;

    /// Analyses of the samples. Melos writes them next to the .wav it is given, so it is given links
    /// in this folder and the voicebank stays clean.
    static std::filesystem::path cacheDir();

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace utau::audio

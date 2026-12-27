// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "audio/resamplers/Resampler.hpp"

#include <cstdint>
#include <filesystem>
#include <memory>

namespace utau::audio {

/// neural-resampler, a second neural resampler installed from Features: one program per note,
/// with the PC-NSF-HiFiGAN vocoder and the FCPE pitch model installed apart. It is run with
/// settings of our own: the pitch follows the notes only ("score"), as its default mix with the
/// recording's own pitch bends vibrato out of shape. It is given links to the recordings in our
/// cache folder, where it writes its analyses (see SampleLinks.hpp).
class NeuralResampler final : public IResampler {
public:
    /// `folder` holds the program; `vocoder` and `pitchModel` are the two .onnx files. The analyses
    /// are trimmed to `cacheLimitBytes`.
    NeuralResampler(const std::filesystem::path& folder, const std::filesystem::path& vocoder,
                    const std::filesystem::path& pitchModel, std::uint64_t cacheLimitBytes);

    std::string name() const override { return "neural-resampler"; }
    std::vector<float> resample(const ResampleRequest& req) const override;
    bool supportsParallel() const override { return true; }

    static std::filesystem::path cacheDir();
    /// The settings file written from the package's own one, for the given models.
    static std::string makeConfig(const std::string& packaged, const std::filesystem::path& vocoder,
                                  const std::filesystem::path& pitchModel);

private:
    std::unique_ptr<ExternalResampler> m_client;
};

} // namespace utau::audio

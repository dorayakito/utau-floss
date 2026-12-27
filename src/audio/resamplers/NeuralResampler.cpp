// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/resamplers/NeuralResampler.hpp"
#include "audio/resamplers/SampleLinks.hpp"
#include "core/system/TempFiles.hpp"

#include <fstream>
#include <sstream>

namespace utau::audio {

namespace fs = std::filesystem;

namespace {

std::string quoted(const fs::path& path) { return "\"" + path.generic_string() + "\""; }

} // namespace

std::string NeuralResampler::makeConfig(const std::string& packaged, const fs::path& vocoder,
                                        const fs::path& pitchModel) {
    std::string out;
    std::string section; // the top-level key the line belongs to
    std::istringstream lines(packaged);
    for (std::string line; std::getline(lines, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t key = line.find_first_not_of(' ');
        if (key == 0 && line.find(':') != std::string::npos && line[0] != '#') section = line.substr(0, line.find(':'));
        const auto value = [&](const std::string& name) {
            return key == 2 && line.compare(2, name.size() + 1, name + ":") == 0;
        };
        if (section == "f0" && value("mode")) line = "  mode: score";
        else if (section == "f0" && value("model")) line = "  model: " + quoted(pitchModel);
        else if (section == "vocoder" && value("model")) line = "  model: " + quoted(vocoder);
        out += line;
        out += '\n';
    }
    return out;
}

fs::path NeuralResampler::cacheDir() { return core::userCacheDir() / "neural-resampler"; }

NeuralResampler::NeuralResampler(const fs::path& folder, const fs::path& vocoder, const fs::path& pitchModel,
                                 std::uint64_t cacheLimitBytes) {
#if defined(_WIN32)
    const fs::path program = folder / "resampler.exe";
#else
    const fs::path program = folder / "resampler";
#endif
    trimSampleCache(cacheDir(), cacheLimitBytes);
    std::ifstream in(folder / "config.resampler.yaml", std::ios::binary);
    std::stringstream packaged;
    packaged << in.rdbuf();
    const fs::path config = folder / "utau-floss.yaml";
    const std::string text = makeConfig(packaged.str(), vocoder, pitchModel);
    std::ifstream old(config, std::ios::binary);
    std::stringstream current;
    current << old.rdbuf();
    old.close();
    if (current.str() != text) std::ofstream(config, std::ios::binary) << text;
    m_client = std::make_unique<ExternalResampler>(program.string(),
                                                   std::vector<std::string>{"--config", config.string()});
}

std::vector<float> NeuralResampler::resample(const ResampleRequest& req) const {
    if (req.wavPath.empty()) return {};
    ResampleRequest linked = req;
    linked.wavPath = linkSample(req.wavPath, cacheDir());
    if (linked.wavPath.empty()) return {};
    return m_client->resample(linked);
}

} // namespace utau::audio

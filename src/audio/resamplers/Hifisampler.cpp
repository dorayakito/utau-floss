// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/resamplers/Hifisampler.hpp"
#include "audio/resamplers/SampleLinks.hpp"
#include "core/system/Gpus.hpp"
#include "core/system/Process.hpp"
#include "core/system/TempFiles.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <mutex>
#include <semaphore>
#include <sstream>
#include <thread>

namespace utau::audio {

namespace fs = std::filesystem;

namespace {

constexpr int kMaxRequests = 4; ///< Notes sent to the server at the same time

/// Settings of the server: the user's melos-server.yaml (made from the default one the first time),
/// with the devices set to the choice. On the processor all three models run there; on the video card
/// "auto" lets the server fall back to the processor when the card cannot take them.
void writeServerConfig(const fs::path& folder, const HifisamplerResampler::Device& device) {
    const fs::path target = folder / "melos-server.yaml";
    std::error_code ec;
    std::ifstream in(fs::exists(target, ec) ? target : folder / "melos-server.default.yaml", std::ios::binary);
    if (!in) return;
    std::stringstream buffer;
    buffer << in.rdbuf();
    const std::string text = buffer.str();
    const std::string value = device.gpu ? "\"auto\"" : "\"cpu\"";
    std::string changed;
    std::istringstream lines(text);
    for (std::string line; std::getline(lines, line);) {
        const size_t key = line.find_first_not_of(" \t");
        for (const char* name : {"device:", "hnsep_device:", "neural_device:"}) {
            if (key == std::string::npos || line.compare(key, std::strlen(name), name) != 0) continue;
            const size_t open = line.find('"', key), close = open == std::string::npos ? open : line.find('"', open + 1);
            if (close != std::string::npos) line.replace(open, close - open + 1, value);
        }
        changed += line;
        if (!lines.eof()) changed += '\n';
    }
    if (changed != text || !fs::exists(target, ec)) std::ofstream(target, std::ios::binary) << changed;
}

/// Tells the server which card to use, through variables it inherits.
void chooseCard(const HifisamplerResampler::Device& device) {
    const std::string index = device.gpu && device.index >= 0 ? std::to_string(device.index) : std::string();
    core::setEnvironment("MELOS_DML_DEVICE_ID", index);
#if !defined(_WIN32) && !defined(__APPLE__)
    core::setEnvironment("CUDA_DEVICE_ORDER", index.empty() ? std::string() : "PCI_BUS_ID");
    core::setEnvironment("CUDA_VISIBLE_DEVICES", index);
#endif
}

} // namespace

struct HifisamplerResampler::Impl {
    Impl(const fs::path& dir, Device chosen) : folder(dir), device(chosen), client((dir / "melos").string(), std::vector<std::string>{}) {}

    /// The melos-server executable, with the extension Windows needs.
    fs::path serverProgram() const {
#if defined(_WIN32)
        return folder / "melos-server.exe";
#else
        return folder / "melos-server";
#endif
    }

    void ensureServer() {
        std::lock_guard lock(mutex);
        if (server.running()) return;
        const std::string program = serverProgram().string();
        const std::string parent = std::to_string(core::currentProcessId());
        chooseCard(device);
        server.start({program, "--managed", "--idle-timeout", "600", "--port", "8574",
                      "--parent-pid", parent}, {}, true);
    }

    void stopServer() { server.terminate(); }

    const fs::path folder;
    const Device device;
    const ExternalResampler client;
    std::mutex mutex;
    std::counting_semaphore<kMaxRequests> slots{kMaxRequests};
    core::ChildProcess server;
};

HifisamplerResampler::HifisamplerResampler(const fs::path& folder, std::uint64_t cacheLimitBytes, Device device)
    : m_impl(std::make_unique<Impl>(folder, device)) {
    writeServerConfig(folder, device);
    trimSampleCache(cacheDir(), cacheLimitBytes);
}

HifisamplerResampler::~HifisamplerResampler() { m_impl->stopServer(); }

const HifisamplerResampler::Device& HifisamplerResampler::device() const { return m_impl->device; }

fs::path HifisamplerResampler::cacheDir() { return core::userCacheDir() / "hifisampler"; }

std::vector<float> HifisamplerResampler::resample(const ResampleRequest& req) const {
    if (req.wavPath.empty()) return {};
    ResampleRequest linked = req;
    linked.wavPath = linkSample(req.wavPath, cacheDir());
    if (linked.wavPath.empty()) return {};
    m_impl->ensureServer();
    m_impl->slots.acquire();
    std::vector<float> out = m_impl->client.resample(linked);
    m_impl->slots.release();
    return out;
}

} // namespace utau::audio

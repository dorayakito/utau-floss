// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/resamplers/Hifisampler.hpp"
#include "core/system/Process.hpp"
#include "core/system/TempFiles.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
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

/// Settings of the server, written once so that the user can change them. On a Mac the models run
/// faster on the processor than through CoreML, start in a quarter of the time and use less memory.
void writeServerConfig(const fs::path& folder) {
#ifdef __APPLE__
    const fs::path target = folder / "melos-server.yaml";
    std::error_code ec;
    if (fs::exists(target, ec)) return;
    std::ifstream in(folder / "melos-server.default.yaml", std::ios::binary);
    if (!in) return;
    std::stringstream buffer;
    buffer << in.rdbuf();
    std::string text = buffer.str();
    const std::string from = "device: \"auto\"", to = "device: \"cpu\""; // also hnsep_device and neural_device
    for (size_t at = 0; (at = text.find(from, at)) != std::string::npos; at += to.size()) text.replace(at, from.size(), to);
    std::ofstream(target, std::ios::binary) << text;
#else
    (void)folder;
#endif
}

/// Removes the analyses used longest ago until the rest fits in `limit`.
void trimCache(const fs::path& dir, std::uint64_t limit) {
    struct Entry { fs::path path; fs::file_time_type used; std::uint64_t bytes; };
    std::vector<Entry> entries;
    std::uint64_t total = 0;
    std::error_code ec;
    for (const auto& sample : fs::directory_iterator(dir, ec)) {
        std::error_code fec;
        Entry e{sample.path(), fs::last_write_time(sample.path(), fec), 0};
        for (const auto& file : fs::directory_iterator(sample.path(), fec)) {
            std::error_code sec;
            if (!file.is_symlink(sec)) e.bytes += file.file_size(sec);
        }
        total += e.bytes;
        entries.push_back(std::move(e));
    }
    std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) { return a.used < b.used; });
    for (const Entry& e : entries) {
        if (total <= limit) break;
        fs::remove_all(e.path, ec);
        total -= e.bytes;
    }
}

} // namespace

struct HifisamplerResampler::Impl {
    explicit Impl(const fs::path& dir) : folder(dir), client((dir / "melos").string()) {}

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
        server.start({program, "--managed", "--idle-timeout", "600", "--port", "8574",
                      "--parent-pid", parent}, {}, true);
    }

    void stopServer() { server.terminate(); }

    /// Link to `wav` in a folder of its own, which changes if the recording does. Empty on failure.
    std::string linkTo(const fs::path& wav) {
        std::error_code ec;
        const fs::path source = fs::absolute(wav, ec);
        const auto size = fs::file_size(source, ec);
        if (ec) return {};
        const long long modified = std::chrono::duration_cast<std::chrono::milliseconds>(
            fs::last_write_time(source, ec).time_since_epoch()).count();
        const size_t id = std::hash<std::string>{}(source.string() + '\n' + std::to_string(size) + '\n' + std::to_string(modified));
        char name[2 * sizeof id + 1];
        std::snprintf(name, sizeof name, "%0*zx", static_cast<int>(2 * sizeof id), id);
        const fs::path dir = cacheDir() / name;
        const fs::path link = dir / source.filename();
        std::lock_guard lock(mutex);
        if (!fs::exists(link, ec)) {
            fs::create_directories(dir, ec);
            fs::remove(link, ec);
#if defined(_WIN32)
            // Creating symlinks needs a special privilege on Windows, so the cache holds a copy.
            fs::copy_file(source, link, fs::copy_options::overwrite_existing, ec);
#else
            fs::create_symlink(source, link, ec);
#endif
            if (ec) return {};
        }
        fs::last_write_time(dir, fs::file_time_type::clock::now(), ec); // used now: the last to be trimmed
        return link.string();
    }

    const fs::path folder;
    const ExternalResampler client;
    std::mutex mutex;
    std::counting_semaphore<kMaxRequests> slots{kMaxRequests};
    core::ChildProcess server;
};

HifisamplerResampler::HifisamplerResampler(const fs::path& folder, std::uint64_t cacheLimitBytes)
    : m_impl(std::make_unique<Impl>(folder)) {
    writeServerConfig(folder);
    trimCache(cacheDir(), cacheLimitBytes);
}

HifisamplerResampler::~HifisamplerResampler() { m_impl->stopServer(); }

fs::path HifisamplerResampler::cacheDir() { return core::userCacheDir() / "hifisampler"; }

std::vector<float> HifisamplerResampler::resample(const ResampleRequest& req) const {
    if (req.wavPath.empty()) return {};
    ResampleRequest linked = req;
    linked.wavPath = m_impl->linkTo(req.wavPath);
    if (linked.wavPath.empty()) return {};
    m_impl->ensureServer();
    m_impl->slots.acquire();
    std::vector<float> out = m_impl->client.resample(linked);
    m_impl->slots.release();
    return out;
}

} // namespace utau::audio

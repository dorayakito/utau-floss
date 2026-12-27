// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/resamplers/SampleLinks.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <functional>
#include <mutex>
#include <vector>

namespace utau::audio {

namespace fs = std::filesystem;

std::string linkSample(const fs::path& wav, const fs::path& cacheDir) {
    static std::mutex mutex;
    std::error_code ec;
    const fs::path source = fs::absolute(wav, ec);
    const auto size = fs::file_size(source, ec);
    if (ec) return {};
    const long long modified = std::chrono::duration_cast<std::chrono::milliseconds>(
        fs::last_write_time(source, ec).time_since_epoch()).count();
    const size_t id = std::hash<std::string>{}(source.string() + '\n' + std::to_string(size) + '\n' + std::to_string(modified));
    char name[2 * sizeof id + 1];
    std::snprintf(name, sizeof name, "%0*zx", static_cast<int>(2 * sizeof id), id);
    const fs::path dir = cacheDir / name;
    const fs::path link = dir / source.filename();
    std::lock_guard lock(mutex);
    if (!fs::exists(link, ec)) {
        fs::create_directories(dir, ec);
        fs::remove(link, ec);
#if defined(_WIN32)
        fs::copy_file(source, link, fs::copy_options::overwrite_existing, ec);
#else
        fs::create_symlink(source, link, ec);
#endif
        if (ec) return {};
    }
    fs::last_write_time(dir, fs::file_time_type::clock::now(), ec); // used now: the last to be trimmed
    return link.string();
}

void trimSampleCache(const fs::path& cacheDir, std::uint64_t limitBytes) {
    struct Entry { fs::path path; fs::file_time_type used; std::uint64_t bytes; };
    std::vector<Entry> entries;
    std::uint64_t total = 0;
    std::error_code ec;
    for (const auto& sample : fs::directory_iterator(cacheDir, ec)) {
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
        if (total <= limitBytes) break;
        fs::remove_all(e.path, ec);
        total -= e.bytes;
    }
}

} // namespace utau::audio

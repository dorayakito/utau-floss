// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/system/AtomicFile.hpp"

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#if defined(_WIN32)
#include <fstream>
#include <random>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace utau::core {

#if defined(_WIN32)
bool writeFileAtomically(const std::string& path, std::string_view bytes) {
    if (path.empty() || path.find('\0') != std::string::npos) return false;
    std::error_code ec;
    std::filesystem::path dest(path);
    const bool exists = std::filesystem::exists(dest, ec);
    if (std::filesystem::is_symlink(dest, ec)) {
        dest = std::filesystem::canonical(dest, ec);
        if (ec) return false;
    }
    if (exists && !std::filesystem::is_regular_file(dest, ec)) return false;

    // Same directory guarantees rename cannot cross filesystems; the random name keeps it private.
    std::random_device random;
    const std::filesystem::path tmp = dest.parent_path()
        / (".utau-rt-" + std::to_string(random()) + std::to_string(random()) + ".tmp");
    {
        std::ofstream out(tmp, std::ios::binary);
        if (!out) return false;
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        out.flush();
        if (!out) {
            out.close();
            std::filesystem::remove(tmp, ec);
            return false;
        }
    }
    // std::filesystem::rename replaces an existing file on Windows (MoveFileEx with replace).
    std::filesystem::rename(tmp, dest, ec);
    if (ec) {
        std::filesystem::remove(tmp, ec);
        return false;
    }
    return true;
}
#else
bool writeFileAtomically(const std::string& path, std::string_view bytes) {
    if (path.empty() || path.find('\0') != std::string::npos) return false;
    std::filesystem::path dest(path);
    struct stat info{};
    const bool exists = ::lstat(dest.c_str(), &info) == 0;
    if (!exists && errno != ENOENT) return false;
    // Save through a symlink without replacing the link or creating a dangling target.
    if (exists && S_ISLNK(info.st_mode)) {
        std::error_code ec;
        dest = std::filesystem::canonical(dest, ec);
        if (ec || ::stat(dest.c_str(), &info) != 0) return false;
    }
    if (exists && (!S_ISREG(info.st_mode) || ::access(dest.c_str(), W_OK) != 0)) return false;

    // Same directory guarantees rename cannot cross filesystems. mkstemp starts private.
    std::string tmp = (dest.parent_path() / ".utau-rt-XXXXXX").string();
    const int fd = ::mkstemp(tmp.data());
    if (fd < 0) return false;
    while (!bytes.empty()) {
        const auto n = ::write(fd, bytes.data(), bytes.size());
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        bytes.remove_prefix(static_cast<size_t>(n));
    }
    // mkstemp files are private: give a new file the permissions an ordinary save would.
    mode_t mode = info.st_mode & 0777;
    if (!exists) {
        const mode_t mask = ::umask(077);
        ::umask(mask);
        mode = 0666 & ~mask;
    }
    const bool written = bytes.empty() && ::fchmod(fd, mode) == 0
                         && ::fsync(fd) == 0;
    if (::close(fd) == 0 && written && ::rename(tmp.c_str(), dest.c_str()) == 0) return true;
    ::unlink(tmp.c_str());
    return false;
}

#endif

bool replaceFileAtomically(const std::string& path, const std::function<bool(const std::string&)>& write) {
    namespace fs = std::filesystem;
    if (path.empty() || path.find('\0') != std::string::npos) return false;
    fs::path dest(path);
    std::error_code ec;
    if (fs::is_symlink(dest, ec)) {
        dest = fs::canonical(dest, ec);
        if (ec) return false;
    }
    const auto status = fs::status(dest, ec);
    const bool exists = fs::exists(status);
    if (exists && !fs::is_regular_file(status)) return false;

    static std::atomic<unsigned> counter{0};
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path tmp = dest.parent_path() /
        (".utau-rt-" + std::to_string(stamp) + "-" + std::to_string(counter++) + dest.extension().string());
    if (write(tmp.string())) {
        if (exists) fs::permissions(tmp, status.permissions(), ec);
        fs::rename(tmp, dest, ec);
        if (!ec) return true;
    }
    fs::remove(tmp, ec);
    return false;
}

} // namespace utau::core

// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/formats/WavFile.hpp"

#include <cstddef>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>

namespace utau::audio {

/// The recordings in memory, of every open voicebank together. Over the limit, the ones used longest
/// ago are let go and read from the disk again when they are needed; one that is in use stays.
class RecordingPool {
public:
    using Wav = std::shared_ptr<const core::WavData>;

#ifdef __ANDROID__
    static constexpr size_t kDefaultLimit = 96u * 1024 * 1024;
#else
    static constexpr size_t kDefaultLimit = 256u * 1024 * 1024;
#endif

    /// The pool all the voicebanks share.
    static RecordingPool& shared();

    /// `owner` tells apart the same relative path in two voicebanks.
    Wav find(const void* owner, const std::string& path);
    /// Keeps `wav` and returns the one to use: another thread may have read it first.
    Wav store(const void* owner, const std::string& path, Wav wav);
    void forget(const void* owner);

    void setLimit(size_t bytes);
    size_t bytes() const;

private:
    using Key = std::pair<const void*, std::string>;
    struct Entry {
        Key key;
        Wav wav;
        size_t bytes = 0;
    };
    void trim();

    mutable std::mutex m_mutex;
    size_t m_bytes = 0;
    size_t m_limit = kDefaultLimit;
    std::list<Entry> m_order; ///< The most recently used last
    std::map<Key, std::list<Entry>::iterator> m_entries;
};

} // namespace utau::audio

// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/engine/RecordingPool.hpp"

#include <iterator>

namespace utau::audio {

RecordingPool& RecordingPool::shared() {
    static auto* pool = new RecordingPool; // never destroyed: voicebanks that are static may outlive it
    return *pool;
}

RecordingPool::Wav RecordingPool::find(const void* owner, const std::string& path) {
    std::lock_guard lock(m_mutex);
    const auto it = m_entries.find({owner, path});
    if (it == m_entries.end()) return nullptr;
    m_order.splice(m_order.end(), m_order, it->second);
    return it->second->wav;
}

RecordingPool::Wav RecordingPool::store(const void* owner, const std::string& path, Wav wav) {
    if (!wav) return nullptr;
    std::lock_guard lock(m_mutex);
    const Key key{owner, path};
    if (const auto it = m_entries.find(key); it != m_entries.end()) return it->second->wav;
    const size_t bytes = wav->samples.capacity() * sizeof(float);
    m_order.push_back({key, wav, bytes});
    m_entries.emplace(key, std::prev(m_order.end()));
    m_bytes += bytes;
    trim(); // not this one: the caller has it
    return wav;
}

void RecordingPool::forget(const void* owner) {
    std::lock_guard lock(m_mutex);
    for (auto it = m_entries.lower_bound({owner, {}}); it != m_entries.end() && it->first.first == owner;) {
        m_bytes -= it->second->bytes;
        m_order.erase(it->second);
        it = m_entries.erase(it);
    }
}

void RecordingPool::setLimit(size_t bytes) {
    std::lock_guard lock(m_mutex);
    m_limit = bytes;
    trim();
}

size_t RecordingPool::bytes() const {
    std::lock_guard lock(m_mutex);
    return m_bytes;
}

void RecordingPool::trim() {
    for (auto it = m_order.begin(); it != m_order.end() && m_bytes > m_limit;) {
        if (it->wav.use_count() > 1) { // letting it go would free nothing
            ++it;
            continue;
        }
        m_bytes -= it->bytes;
        m_entries.erase(it->key);
        it = m_order.erase(it);
    }
}

} // namespace utau::audio

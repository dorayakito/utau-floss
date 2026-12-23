// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/playback/BackingLibrary.hpp"

#include <iterator>
#include <utility>

namespace utau::audio {

std::shared_ptr<const BackingAudio> BackingLibrary::find(const std::string& path) const {
    const auto it = m_audio.find(path);
    return it == m_audio.end() ? nullptr : it->second;
}

void BackingLibrary::loaded(const std::string& path, std::shared_ptr<const BackingAudio> audio) {
    m_loading.erase(path);
    m_missing.erase(path);
    m_audio[path] = std::move(audio);
}

void BackingLibrary::failed(const std::string& path, bool remember) {
    m_loading.erase(path);
    if (remember) m_missing.insert(path);
}

std::vector<std::string> BackingLibrary::keepOnly(const std::set<std::string>& wanted) {
    for (auto it = m_audio.begin(); it != m_audio.end();) {
        it = wanted.count(it->first) ? std::next(it) : m_audio.erase(it);
    }
    std::erase_if(m_missing, [&wanted](const std::string& p) { return !wanted.count(p); });
    std::vector<std::string> toLoad;
    for (const std::string& path : wanted) {
        if (!has(path) && !loading(path) && !missing(path)) toLoad.push_back(path);
    }
    return toLoad;
}

} // namespace utau::audio

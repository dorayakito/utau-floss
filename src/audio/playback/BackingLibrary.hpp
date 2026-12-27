// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "audio/playback/BackingAudio.hpp"

#include <cstddef>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace utau::audio {

/// The instrumentals of a project, by path: those decoded, those being decoded and those that
/// could not be. The decoding itself runs elsewhere; this keeps what came of it.
class BackingLibrary {
public:
    /// The decoded file, or null.
    std::shared_ptr<const BackingAudio> find(const std::string& path) const;
    bool has(const std::string& path) const { return m_audio.count(path) > 0; }
    bool loading(const std::string& path) const { return m_loading.count(path) > 0; }
    bool missing(const std::string& path) const { return m_missing.count(path) > 0; }
    std::size_t loadingCount() const { return m_loading.size(); }

    void startLoading(const std::string& path) { m_loading.insert(path); }
    /// The file was decoded.
    void loaded(const std::string& path, std::shared_ptr<const BackingAudio> audio);
    /// The file could not be decoded. With `remember`, it is not tried again until the project
    /// stops naming it (a file the project names); without, it can be tried at once (one the user chose).
    void failed(const std::string& path, bool remember);
    /// The file is here after all (located again).
    void found(const std::string& path) { m_missing.erase(path); }

    /// Lets go of the files not in `wanted`, and returns those of `wanted` to decode: neither
    /// decoded, nor on their way, nor known to fail.
    std::vector<std::string> keepOnly(const std::set<std::string>& wanted);

private:
    std::map<std::string, std::shared_ptr<const BackingAudio>> m_audio;
    std::set<std::string> m_loading;
    std::set<std::string> m_missing;
};

} // namespace utau::audio

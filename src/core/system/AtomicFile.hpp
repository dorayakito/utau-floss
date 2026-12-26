// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <functional>
#include <string>
#include <string_view>

namespace utau::core {

/// Replace a file only after its complete contents have been written and flushed.
/// A failure leaves any previous version in place.
[[nodiscard]] bool writeFileAtomically(const std::string& path, std::string_view bytes);

/// The same for a file that a writer (or another program) creates by its path: `write` fills a
/// temporary file next to `path`, with the same extension, which takes its place only if `write`
/// returned true.
[[nodiscard]] bool replaceFileAtomically(const std::string& path, const std::function<bool(const std::string&)>& write);

} // namespace utau::core

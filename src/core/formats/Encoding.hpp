// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>

namespace utau::core {

/// Checks whether a byte string is valid UTF-8.
bool isValidUtf8(const std::string& input);

/// True when `raw` is Shift-JIS/CP932 text (not UTF-8 or UTF-16), as toUtf8 would read it.
bool isShiftJisText(const std::string& raw);

/// UTF-8 to CP932 (Shift-JIS with the Windows extensions). False when a character has no place in it.
bool utf8ToShiftJis(const std::string& utf8, std::string& out);

/// Converts legacy UTAU text (UTF-8 or Shift-JIS/CP932) to UTF-8, stripping any UTF-8 BOM.
std::string toUtf8(const std::string& raw);

} // namespace utau::core

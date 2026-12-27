// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// CP932 (Shift-JIS with the Windows extensions) without iconv: Android's knows only ASCII and Unicode.

#include <string>

namespace utau::core {

/// CP932 to UTF-8. False, with `out` untouched, when `raw` is not CP932.
bool cp932ToUtf8(const std::string& raw, std::string& out);

/// Valid UTF-8 to CP932. False, with `out` untouched, when a character has no place in it.
bool utf8ToCp932(const std::string& utf8, std::string& out);

} // namespace utau::core

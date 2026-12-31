// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/model/Models.hpp"

#include <string>
#include <vector>

namespace utau::core {

/// Parses an oto.ini payload (Shift-JIS or UTF-8) into OtoEntry records.
std::vector<OtoEntry> parseOtoIni(const std::string& rawBytes);

/// Loads and parses an oto.ini file from disk.
std::vector<OtoEntry> loadOtoIniFile(const std::string& filePath);

/// Serializes OtoEntry records into UTF-8 oto.ini format.
std::string serializeOtoIni(const std::vector<OtoEntry>& entries);

/// `text` (UTF-8, \n line ends) as the bytes of an oto.ini that was `previous`: Shift-JIS, CRLF and a UTF-8
/// BOM are kept. A new file (empty `previous`) is UTF-8 with \n.
std::string otoBytesLike(const std::string& text, const std::string& previous);

/// Saves OtoEntry records to an oto.ini file on disk, atomically, in the encoding and line ends the
/// file already had (see otoBytesLike).
/// A file whose content changes is first copied to `filePath` + ".bak".
bool saveOtoIniFile(const std::string& filePath, const std::vector<OtoEntry>& entries);

} // namespace utau::core

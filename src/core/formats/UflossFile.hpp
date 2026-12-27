// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// The program's own project file, .ufloss: JSON with everything a project has, the showcase too.
// The format is public: docs/ufloss-format.md describes every field. A change here goes there, to
// docs/ufloss.schema.json and to docs/example.ufloss.

#include "core/formats/JsonLite.hpp"
#include "core/model/Models.hpp"

#include <map>
#include <string>
#include <vector>

namespace utau::core {

/// Goes up only when a reader of the version before would read the file wrong. New fields do not
/// need it: a reader leaves alone the ones it does not know.
inline constexpr int kUflossVersion = 1;

struct UflossDocument {
    Project project;
    json::Value showcase;                            ///< The interface's (ShowcaseStyle); null: none
    std::map<std::string, std::string> singerNames;  ///< By voicebank folder, so a missing one can be named
    std::string generator;                           ///< The program that wrote it, as "UTAU FLOSS 0.1.1"
    std::vector<std::string> warnings;               ///< When read: what was left out
};

/// The file's text. Paths inside `folder` are written relative to it; with no folder, all are whole.
/// Empty when the project passes the limits of a project file.
std::string serializeUfloss(const UflossDocument& doc, const std::string& folder);
/// Reads the file's text; relative paths start at `folder`. `out` is only changed on success.
bool parseUfloss(const std::string& text, const std::string& folder, UflossDocument& out, std::string& error);

/// Both use the folder of `filePath` for the relative paths.
bool saveUflossFile(const std::string& filePath, const UflossDocument& doc);
bool loadUflossFile(const std::string& filePath, UflossDocument& out, std::string& error);

/// `path` as the file keeps it: relative to `folder`, with "/", when it is inside it.
std::string pathForFile(const std::string& path, const std::string& folder);
/// The path a file read from `folder` means.
std::string pathFromFile(const std::string& path, const std::string& folder);

} // namespace utau::core

// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Writing a project in the formats of other singing programs. What a format has no place for is
// adapted where it can be (the pitch line sampled into the format's own curve) and reported.

#include "core/model/Models.hpp"

#include <string>
#include <vector>

namespace utau::core {

struct ExportFormat {
    std::string id;        ///< "ust", "ustx", "svp", "vsq", "vsqx", "vpr", "ccs", "mid", "musicxml", "lrc", "srt"
    std::string name;      ///< For the file dialog ("Synthesizer V Studio")
    std::string extension; ///< Without the dot
};

/// Every format a project can be written in, UST first.
const std::vector<ExportFormat>& exportFormats();

/// The format of this extension (without the dot, any case), or null.
const ExportFormat* exportFormatForExtension(const std::string& extension);

struct ExportReport {
    std::vector<std::string> notes; ///< What was adapted or left out, in English (translated by the UI)
};

/// Writes `project` to `filePath` in the format `formatId`. False, with `error`, when it could not be written.
bool exportProject(const Project& project, const std::string& formatId, const std::string& filePath,
                   ExportReport& report, std::string& error);

/// The text of a file in that format (for the formats that are one text file; VPR is a zip).
std::string exportProjectText(const Project& project, const std::string& formatId, ExportReport& report);

} // namespace utau::core

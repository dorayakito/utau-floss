// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/formats/ProjectExport.hpp"
#include "core/system/AtomicFile.hpp"

#include "core/formats/UflossFile.hpp"
#include "core/formats/UstWriter.hpp"
#include "core/formats/export/ExportCommon.hpp"

#include <algorithm>
#include <cctype>

namespace utau::core {

using namespace exportdetail;

const std::vector<ExportFormat>& exportFormats() {
    static const std::vector<ExportFormat> kFormats = {
        {"ufloss", "UTAU FLOSS", "ufloss"},
        {"ust", "UTAU", "ust"},
        {"ustx", "OpenUtau", "ustx"},
        {"svp", "Synthesizer V Studio", "svp"},
        {"vsq", "VOCALOID2", "vsq"},
        {"vsqx", "VOCALOID4", "vsqx"},
        {"vpr", "VOCALOID5 / 6", "vpr"},
        {"ccs", "CeVIO", "ccs"},
        {"tlp", "TuneLab", "tlp"},
        {"ufdata", "UtaFormatix Data", "ufdata"},
        {"ds", "DiffSinger", "ds"},
        {"dspx", "DiffScope", "dspx"},
        {"mid", "MIDI", "mid"},
        {"musicxml", "MusicXML", "musicxml"},
        {"lrc", "LRC lyrics", "lrc"},
        {"srt", "SRT subtitles", "srt"},
    };
    return kFormats;
}

const ExportFormat* exportFormatForExtension(const std::string& extension) {
    std::string ext = extension;
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (!ext.empty() && ext.front() == '.') ext.erase(0, 1);
    if (ext == "midi") ext = "mid";
    if (ext == "xml") ext = "musicxml";
    for (const auto& f : exportFormats()) {
        if (f.extension == ext) return &f;
    }
    return nullptr;
}

std::string exportProjectText(const Project& project, const std::string& formatId, ExportReport& report) {
    if (formatId == "ufloss") return serializeUfloss({.project = project}, {});
    if (formatId == "ust") return serializeUst(project);
    if (formatId == "ustx") return writeUstx(project, report);
    if (formatId == "svp") return writeSvp(project, report);
    if (formatId == "vsq") return writeVsq(project, report);
    if (formatId == "vsqx") return writeVsqx(project, report);
    if (formatId == "vpr") return writeVprJson(project, report);
    if (formatId == "ccs") return writeCcs(project, report);
    if (formatId == "tlp") return writeTlp(project, report);
    if (formatId == "ufdata") return writeUfData(project, report);
    if (formatId == "ds") return writeDs(project, report);
    if (formatId == "dspx") return writeDspx(project, report);
    if (formatId == "mid") return writeMidi(project, report);
    if (formatId == "musicxml") return writeMusicXml(project, report);
    if (formatId == "lrc") return writeLrc(project, report);
    if (formatId == "srt") return writeSrt(project, report);
    return {};
}

bool exportProject(const Project& project, const std::string& formatId, const std::string& filePath,
                   ExportReport& report, std::string& error) {
    if (formatId == "ufloss") {
        if (saveUflossFile(filePath, {.project = project})) return true;
        error = "Could not write the file.";
        return false;
    }
    if (formatId == "ust") {
        if (saveUstFile(filePath, project)) return true;
        error = "Could not write the file.";
        return false;
    }
    std::string data = exportProjectText(project, formatId, report);
    if (data.empty() && formatId != "lrc" && formatId != "srt") {
        error = "Unknown format: " + formatId;
        return false;
    }
    if (formatId == "vpr") data = zipOne("Project\\sequence.json", data);
    if (!writeFileAtomically(filePath, data)) {
        error = "Could not write the file.";
        return false;
    }
    return true;
}

} // namespace utau::core

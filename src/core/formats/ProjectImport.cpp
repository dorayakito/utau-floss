// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/formats/ProjectImport.hpp"

#include "core/formats/UflossFile.hpp"
#include "core/formats/UstParser.hpp"
#include "core/formats/UstxParser.hpp"
#include "core/formats/import/ImportCommon.hpp"
#include "core/model/TempoMap.hpp"

#include <algorithm>
#include <cmath>
#include <exception>
#include <string>
#include <vector>

namespace utau::core {

using namespace importdetail;

const std::vector<std::string>& importableExtensions() {
    static const std::vector<std::string> list = {"ufloss", "ust", "ustx", "mid", "midi", "vsq", "vsqx", "vpr", "ccs", "svp", "ufdata", "tlp", "ds", "dspx", "musicxml", "xml", "lrc", "srt"};
    return list;
}

bool isImportableFile(const std::string& filePath) {
    const std::string ext = lowerExtension(filePath);
    const auto& list = importableExtensions();
    return std::find(list.begin(), list.end(), ext) != list.end();
}

namespace {

bool importByExtension(const std::string& filePath, ProjectImport& out, std::string& error) {
    const std::string ext = lowerExtension(filePath);
    if (ext == "ust") {
        bool embedded = false;
        if (!loadUstFile(filePath, out.project, embedded)) {
            error = "Could not read the file.";
            return false;
        }
        return true;
    }
    if (ext == "ufloss") {
        UflossDocument doc;
        if (!loadUflossFile(filePath, doc, error)) return false;
        out.project = std::move(doc.project);
        out.warnings = std::move(doc.warnings);
        return true;
    }
    if (ext == "ustx") {
        UstxImportResult result;
        if (!loadUstxFile(filePath, result, error)) return false;
        out.project = std::move(result.project);
        out.warnings = std::move(result.warnings);
        return true;
    }
    if (ext == "mid" || ext == "midi") return importMidi(filePath, out, error);
    if (ext == "vsq") return importVsq(filePath, out, error);
    if (ext == "vsqx") return importVsqx(filePath, out, error);
    if (ext == "vpr") return importVpr(filePath, out, error);
    if (ext == "ccs") return importCcs(filePath, out, error);
    if (ext == "lrc") return importLrc(filePath, out, error);
    if (ext == "srt") return importSrt(filePath, out, error);
    if (ext == "svp") return importSvp(filePath, out, error);
    if (ext == "ufdata") return importUfData(filePath, out, error);
    if (ext == "tlp") return importTlp(filePath, out, error);
    if (ext == "ds") return importDs(filePath, out, error);
    if (ext == "dspx") return importDspx(filePath, out, error);
    if (ext == "musicxml" || ext == "xml") return importMusicXml(filePath, out, error);

    std::string list;
    for (const auto& e : importableExtensions()) list += (list.empty() ? "." : ", .") + e;
    error = "This format is not supported yet. Supported: " + list;
    return false;
}

} // namespace

void dropUnusableValues(Project& project) {
    for (auto& track : project.tracks) {
        for (auto& n : track.notes) {
            for (double& cents : n.pitchBend) {
                if (!std::isfinite(cents)) cents = 0.0;
            }
            for (auto& p : n.pitchPoints) {
                if (!std::isfinite(p.widthMs)) p.widthMs = PitchControlPoint{}.widthMs;
                if (!std::isfinite(p.pitchOffsetSemis)) p.pitchOffsetSemis = 0.0;
            }
            if (!std::isfinite(n.pbsTimeMs)) n.pbsTimeMs = Note{}.pbsTimeMs;
            if (!std::isfinite(n.pbsPitchSemis)) n.pbsPitchSemis = 0.0;
            if (!std::isfinite(n.portamentoMs)) n.portamentoMs = Note{}.portamentoMs;
        }
    }
}

void dropNotesPastLimit(Project& project, std::vector<std::string>& warnings) {
    const TempoMap tempo = tempoMapOf(project);
    size_t dropped = 0;
    for (auto& track : project.tracks) {
        const auto past = [&tempo](const Note& n) {
            return tempo.secondsAt(static_cast<double>(n.startTick) + n.lengthTicks) > kMaxImportSeconds;
        };
        const auto before = track.notes.size();
        track.notes.erase(std::remove_if(track.notes.begin(), track.notes.end(), past), track.notes.end());
        dropped += before - track.notes.size();
    }
    if (dropped > 0) warnings.push_back("Notes more than an hour from the start were left out.");
}

bool importProjectFile(const std::string& filePath, ProjectImport& out, std::string& error) {
    // A damaged file must give an error, never take the app down with it.
    try {
        if (!importByExtension(filePath, out, error)) return false;
    } catch (const std::exception&) {
        out = ProjectImport{};
        error = "The file is damaged or not in the format its name says.";
        return false;
    }
    dropUnusableValues(out.project);
    dropNotesPastLimit(out.project, out.warnings);
    return true;
}

} // namespace utau::core

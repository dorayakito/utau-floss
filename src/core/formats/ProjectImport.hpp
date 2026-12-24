// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/model/Models.hpp"

#include <string>
#include <vector>

namespace utau::core {

/// A project read from another format: what came over, and what did not.
struct ProjectImport {
    Project project;
    std::vector<std::string> warnings; ///< Things the format has that the project does not keep
};

/// Reads a MIDI file (format 0 or 1; SMPTE timing is refused). Each track with notes is one layer;
/// the lyric of a note is the text event at its start, else "a".
bool importMidi(const std::string& filePath, ProjectImport& out, std::string& error);

/// Reads a VOCALOID 2/3 project (.vsq). Its notes and lyrics are stored as text events of a
/// standard MIDI file, in Shift-JIS; the tempo comes from the Master Track.
bool importVsq(const std::string& filePath, ProjectImport& out, std::string& error);

/// Reads a Synthesizer V Studio project (.svp, a JSON file). Each track is one layer; positions are
/// blicks (705600000 per quarter note), so the notes keep their place in the bar at any tempo.
bool importSvp(const std::string& filePath, ProjectImport& out, std::string& error);

/// Reads an uncompressed MusicXML score (score-partwise). Each part is one layer; ties join
/// notes, and the lyric of a note is its first <lyric> text.
bool importMusicXml(const std::string& filePath, ProjectImport& out, std::string& error);

/// Opens a project of any format this build reads, chosen by its extension: .ust, .ustx, .mid,
/// .midi, .vsq, .svp, .musicxml, .xml. Other extensions give an error that says which ones are supported.
bool importProjectFile(const std::string& filePath, ProjectImport& out, std::string& error);

/// The extensions importProjectFile reads, without the dot.
const std::vector<std::string>& importableExtensions();

/// True when importProjectFile reads this file, judged by its extension alone.
bool isImportableFile(const std::string& filePath);

} // namespace utau::core

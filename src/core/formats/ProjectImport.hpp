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

/// Reads a VOCALOID2 project (.vsq). Its notes and lyrics are stored as text events of a
/// standard MIDI file, in Shift-JIS; the tempo comes from the Master Track. The
/// pre-measure is left out, and the pitch (PIT, PBS) becomes the notes' PitchBend.
bool importVsq(const std::string& filePath, ProjectImport& out, std::string& error);

/// Reads a VOCALOID3 or 4 project (.vsqx, XML), without its pre-measure. Each track is one layer with its
/// volume, pan, mute and solo; the pitch (PIT, PBS) becomes the notes' PitchBend.
bool importVsqx(const std::string& filePath, ProjectImport& out, std::string& error);

/// Reads a VOCALOID5 or later project (.vpr, a zip with Project/sequence.json), as importVsqx does.
bool importVpr(const std::string& filePath, ProjectImport& out, std::string& error);

/// Reads the songs of a CeVIO project (.ccs, XML), without the measure before the song. Each is one layer;
/// the pitch drawn there (LogF0) becomes the notes' PitchBend.
bool importCcs(const std::string& filePath, ProjectImport& out, std::string& error);

/// Reads timed lyrics (.lrc, "<mm:ss.xx>" words too) as one layer of C4 notes at 120 bpm: a note a word, or a
/// character in Japanese, Chinese and Korean, sharing the time of the line.
bool importLrc(const std::string& filePath, ProjectImport& out, std::string& error);

/// Reads subtitles (.srt) as importLrc does.
bool importSrt(const std::string& filePath, ProjectImport& out, std::string& error);

/// Reads a Synthesizer V Studio project (.svp, a JSON file). Each track is one layer; positions are
/// blicks (705600000 per quarter note), so the notes keep their place in the bar at any tempo.
bool importSvp(const std::string& filePath, ProjectImport& out, std::string& error);

/// Reads a UtaFormatix Data file (.ufdata, JSON; github.com/sdercolin/utaformatix-data). Each track is one
/// layer; the pitch becomes the notes' PitchBend.
bool importUfData(const std::string& filePath, ProjectImport& out, std::string& error);

/// Reads a TuneLab project (.tlp, JSON). Each track with MIDI parts is one layer; the pitch becomes the
/// notes' PitchBend.
bool importTlp(const std::string& filePath, ProjectImport& out, std::string& error);

/// Reads a DiffSinger script (.ds, JSON; the samples and inference of github.com/openvpi/DiffSinger): one
/// layer at 120 BPM, a note per entry of note_seq with the word of `text`, slurs as "+", the f0 as PitchBend.
bool importDs(const std::string& filePath, ProjectImport& out, std::string& error);

/// Reads an uncompressed DiffScope project (.dspx 1.0.0, dspx.diffscope.org). Each track is one layer with
/// its gain (dB), pan, mute and solo; the singing clips' notes, trimmed as the clips are.
bool importDspx(const std::string& filePath, ProjectImport& out, std::string& error);

/// Reads an uncompressed MusicXML score (score-partwise). Each part is one layer; ties join
/// notes, and the lyric of a note is its first <lyric> text.
bool importMusicXml(const std::string& filePath, ProjectImport& out, std::string& error);

/// How far from the start an imported note may end. A stray note far out would make every render hold
/// the whole silence before it in memory (about 0.5 MB a second).
inline constexpr double kMaxImportSeconds = 60.0 * 60.0;

/// Puts a NaN or infinite value of a note's pitch (a damaged file) back to its neutral value.
void dropUnusableValues(Project& project);

/// Leaves out the notes that end past kMaxImportSeconds, with a warning when there were any.
void dropNotesPastLimit(Project& project, std::vector<std::string>& warnings);

/// Opens a project of any format this build reads, chosen by its extension: .ust, .ustx, .mid,
/// .midi, .vsq, .vsqx, .vpr, .ccs, .svp, .ufdata, .tlp, .ds, .dspx, .musicxml, .xml, .lrc, .srt. Other extensions give an error that says which ones are supported.
/// A damaged file gives an error (never an exception); notes past kMaxImportSeconds are left out with a warning.
bool importProjectFile(const std::string& filePath, ProjectImport& out, std::string& error);

/// The extensions importProjectFile reads, without the dot.
const std::vector<std::string>& importableExtensions();

/// True when importProjectFile reads this file, judged by its extension alone.
bool isImportableFile(const std::string& filePath);

} // namespace utau::core

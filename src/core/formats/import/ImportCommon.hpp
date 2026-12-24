// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Inside the import: what the readers of the other formats share (one file per family of formats).
// Only core/formats/ProjectImport.cpp and the files of this folder include it.

#include "core/formats/ProjectImport.hpp"

#include <string>
#include <utility>
#include <vector>

namespace utau::core {
class TempoMap;
namespace json {
struct Value;
}
} // namespace utau::core

namespace utau::core::importdetail {

/// A tick from a file's number: rounded, NaN as 0, kept within kMaxUstTick either way, so that adding a
/// length to it cannot overflow.
int tickOf(double tick);
/// A MIDI key from a file's number, in 0..127 (60 when it is no number).
int keyOf(double key);
bool readFile(const std::string& path, std::string& out, std::string& error);
std::string lowerExtension(const std::string& path);
/// Sorts the notes by start and numbers them from 1.
void sortAndNumber(Track& track);

/// A stretch of pitch: (tick, semitones) points, absolute or relative to the note.
using PitchRun = std::vector<std::pair<double, double>>;

/// A note's PitchBend (cents every 5 ms, as SVP's import makes it) from runs of pitch. `steps`: a value
/// holds until the next point (UFData); else it goes in a line to it. Empty when the line stays on the note.
std::vector<double> bendFromRuns(const std::vector<PitchRun>& runs, bool steps, bool relative, const TempoMap& timeline,
                                 const Note& n);

/// Shared by UFData and TuneLab: tempo at ticks (480 per quarter), then each layer's notes with their bends.
struct JsonLayer {
    std::string name;
    bool muted = false, solo = false;
    double volume = 1.0, pan = 0.0;
    std::vector<Note> notes;
    std::vector<PitchRun> runs;
    bool steps = false, relative = false;
};

/// The project of the JSON formats from their tempos (tick, bpm) and layers.
bool finishJsonImport(const std::string& filePath, const std::vector<std::pair<double, double>>& tempos,
                      std::vector<JsonLayer>& layers, ProjectImport& out, std::string& error);
Note jsonNote(double startTick, double lengthTicks, double key, const std::string& lyric);
/// Reads a JSON file whose top is an object; `what` names the format in the error.
bool readJsonProject(const std::string& filePath, const char* what, json::Value& doc, std::string& error);

} // namespace utau::core::importdetail

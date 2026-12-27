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
    /// The notes glide into each other as usual when the layer brings no pitch of its own.
    bool ownGlide = false;
};

/// The project of the JSON formats from their tempos (tick, bpm) and layers.
bool finishJsonImport(const std::string& filePath, const std::vector<std::pair<double, double>>& tempos,
                      std::vector<JsonLayer>& layers, ProjectImport& out, std::string& error);

/// A number written in a text file, always with a dot; `fallback` when it is none.
double numberOf(const std::string& text, double fallback);

/// Formats that count from some measures before the song (VOCALOID's pre-measure, CeVIO's first one).
struct MeterChange {
    int measure = 0, beats = 4, beatType = 4;
};
/// Ticks (480 per quarter) from the start of the file to `measure`; `meters` in order.
double ticksToMeasure(const std::vector<MeterChange>& meters, int measure);
/// Moves the layers and the tempos `prefix` ticks back, so that the song starts at 0; the last tempo before
/// it is the first. Nothing moves when a note starts inside the measures before the song.
void dropLeadIn(std::vector<JsonLayer>& layers, std::vector<std::pair<double, double>>& tempos, double prefix);

/// VOCALOID's pitch line of a part: PIT (-8191..8191) times its sensitivity PBS (semitones, 2 until the
/// first), each a (tick, value) list; every value holds until the next. In semitones from the note.
PitchRun vocaloidRun(std::vector<std::pair<double, double>> pit, std::vector<std::pair<double, double>> pbs,
                     double offset, double end);
/// VOCALOID's note velocity (0..127, 64 neutral) as UTAU's consonant velocity.
int utauVelocity(double vocaloid);
/// VOCALOID's mixer volume (tenths of dB, -898 silent) as a gain.
double vocaloidGain(double tenths);

Note jsonNote(double startTick, double lengthTicks, double key, const std::string& lyric);
/// Reads a JSON file whose top is an object; `what` names the format in the error.
bool readJsonProject(const std::string& filePath, const char* what, json::Value& doc, std::string& error);

} // namespace utau::core::importdetail

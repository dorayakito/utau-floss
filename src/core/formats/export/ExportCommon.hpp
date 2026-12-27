// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Inside the export: one writer per format (one file per family of formats) and what they share.
// Only core/formats/ProjectExport.cpp and the files of this folder include it.

#include "core/formats/ProjectExport.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace utau::core::exportdetail {

/// A sung note as other programs see it: rests are gaps, held notes ("+") are "-".
struct OutNote {
    int start = 0, length = 0, key = 60;
    std::string lyric;    ///< The syllable ("ka" from "a ka"), "-" for a held note
    const Note* source = nullptr;
    size_t index = 0;     ///< In the sorted notes of the track
};

struct OutTrack {
    const Track* track = nullptr;
    std::vector<Note> sorted; ///< All the notes, rests too, by start: the pitch line needs them
    std::vector<OutNote> notes;
};

struct PitchSample {
    int tick = 0;
    double cents = 0.0; ///< Relative to the note sounding at that tick
};

bool isRestLyric(const std::string& lyric);
/// The sung notes of every layer; breath notes are left out and counted in `breathsLeftOut`.
std::vector<OutTrack> outTracks(const Project& project, int& breathsLeftOut);
/// The pitch line as it is sung (curves, bends, vibrato), sampled every `step` ticks inside the
/// notes, relative to each note. Empty when it never leaves the notes.
std::vector<PitchSample> relativePitch(const OutTrack& t, const Project& project, int step);
/// Samples on a straight line between their neighbours are left out.
std::vector<PitchSample> thinned(const std::vector<PitchSample>& in, double toleranceCents = 0.5);
std::vector<TempoChange> allTempos(const Project& project);
int lastTick(const std::vector<OutTrack>& tracks);

/// JSON string literal.
std::string js(const std::string& s);
std::string num(double v, int decimals = 3);
std::string xmlEscape(const std::string& s);
std::string cdata(const std::string& s);
std::string uuid();
/// UTAU's consonant velocity (0..200, 100 neutral, doubling per 100) as a 0..127 velocity (64 neutral).
int vocaloidVelocity(int utauVelocity);
/// The pitch line as VOCALOID keeps it.
struct VocaloidPitch {
    std::vector<std::pair<int, int>> pit; ///< (tick, -8191..8191)
    std::vector<std::pair<int, int>> pbs; ///< (tick, semitones)
};
/// The relative pitch as PIT with the smallest sensitivity that holds it, per phrase. Every sample is needed
/// (not thinned): VOCALOID holds a value until the next.
VocaloidPitch vocaloidPitch(const std::vector<PitchSample>& samples);
/// A MIDI variable-length number, and a chunk with its id and size.
void midiVarLen(std::string& out, uint32_t v);
std::string midiChunk(const char* id, const std::string& body);
void noteCommonLosses(const std::vector<OutTrack>& tracks, ExportReport& report, bool keepsVibrato);

// The writers, one per format.
std::string writeUstx(const Project& project, ExportReport& report);
std::string writeSvp(const Project& project, ExportReport& report);
std::string writeVsq(const Project& project, ExportReport& report);
std::string writeVsqx(const Project& project, ExportReport& report);
std::string writeVprJson(const Project& project, ExportReport& report);
std::string writeUfData(const Project& project, ExportReport& report);
std::string writeTlp(const Project& project, ExportReport& report);
std::string writeDs(const Project& project, ExportReport& report);
std::string writeDspx(const Project& project, ExportReport& report);
std::string writeCcs(const Project& project, ExportReport& report);
std::string writeMidi(const Project& project, ExportReport& report);
std::string writeMusicXml(const Project& project, ExportReport& report);
std::string writeLrc(const Project& project, ExportReport& report);
std::string writeSrt(const Project& project, ExportReport& report);

/// A zip with one stored file (VPR is a zip of its sequence.json).
std::string zipOne(const std::string& name, const std::string& data);

} // namespace utau::core::exportdetail

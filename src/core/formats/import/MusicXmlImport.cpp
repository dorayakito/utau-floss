// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// MusicXML scores (score-partwise).
#include "core/formats/ProjectImport.hpp"
#include "core/formats/import/ImportCommon.hpp"

#include "core/formats/XmlLite.hpp"
#include "core/model/LayerColors.hpp"
#include "core/model/TempoMap.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace utau::core {

using namespace importdetail;

namespace {

/// MIDI-style note number of a <pitch>, or -1 when it has no usable step.
int musicXmlPitch(const xml::Element& pitch) {
    const std::string step = pitch.childText("step");
    static const std::map<std::string, int> kSteps = {{"C", 0}, {"D", 2}, {"E", 4}, {"F", 5}, {"G", 7}, {"A", 9}, {"B", 11}};
    auto it = kSteps.find(step);
    if (it == kSteps.end()) return -1;
    // A number past the keyboard (or none at all) cannot overflow the sum: kept within the MIDI range.
    const double alter = std::atof(pitch.childText("alter", "0").c_str());
    const double octave = std::atof(pitch.childText("octave", "4").c_str());
    if (!std::isfinite(alter) || !std::isfinite(octave)) return -1;
    const double key = (std::clamp(std::trunc(octave), -2.0, 11.0) + 1) * 12 + it->second + std::clamp(std::round(alter), -12.0, 12.0);
    if (key < 0.0 || key > 127.0) return -1;
    return static_cast<int>(key);
}

} // namespace

bool importMusicXml(const std::string& filePath, ProjectImport& out, std::string& error) {
    std::string text;
    if (!readFile(filePath, text, error)) return false;
    auto root = xml::parse(text, error);
    if (!root) {
        error = "Not a MusicXML file: " + error;
        return false;
    }
    if (root->name != "score-partwise") {
        error = root->name == "score-timewise" ? "MusicXML: score-timewise files are not supported"
                                               : "Not a MusicXML score (no score-partwise root)";
        return false;
    }

    // Part names come from the part list, by id.
    std::map<std::string, std::string> partNames;
    if (const xml::Element* list = root->child("part-list")) {
        for (const xml::Element* sp : list->childrenNamed("score-part")) {
            partNames[sp->attribute("id")] = sp->childText("part-name", "Layer");
        }
    }

    Project& project = out.project;
    project.tracks.clear();
    project.tempo = 120.0;
    project.name = std::filesystem::path(filePath).stem().string();
    project.mode2 = true;
    std::vector<std::pair<int, double>> soundTempos; // (tick, bpm) from <sound tempo>, in score order
    int ignoredParts = 0;
    int chordNotes = 0;

    for (const xml::Element* part : root->childrenNamed("part")) {
        Track track;
        track.name = partNames.count(part->attribute("id")) ? partNames[part->attribute("id")] : "Layer";
        int divisions = 1;     // divisions per quarter note, from <attributes>
        long cursor = 0;       // in divisions, from the start of the part
        long lastStart = 0;    // start of the last non-chord note
        double partTempo = -1; // first <sound tempo> of this part
        for (const xml::Element* measure : part->childrenNamed("measure")) {
            for (const auto& childPtr : measure->children) {
                const xml::Element* el = childPtr.get();
                if (el->name == "attributes") {
                    const std::string d = el->childText("divisions");
                    if (!d.empty() && std::atoi(d.c_str()) > 0) divisions = std::atoi(d.c_str());
                } else if (el->name == "direction") {
                    if (const xml::Element* snd = el->child("sound")) {
                        const std::string t = snd->attribute("tempo");
                        if (!t.empty()) {
                            const double bpm = std::atof(t.c_str());
                            if (bpm > 0) {
                                soundTempos.emplace_back(tickOf(static_cast<double>(cursor) * kTicksPerBeat / divisions), bpm);
                                if (partTempo < 0) partTempo = bpm;
                            }
                        }
                    }
                } else if (el->name == "backup") {
                    cursor -= std::atol(el->childText("duration", "0").c_str());
                } else if (el->name == "forward") {
                    cursor += std::atol(el->childText("duration", "0").c_str());
                } else if (el->name == "note") {
                    if (el->child("grace")) continue; // grace notes have no duration
                    const bool isChord = el->child("chord") != nullptr;
                    const bool isRest = el->child("rest") != nullptr;
                    const long dur = std::atol(el->childText("duration", "0").c_str());
                    const long start = isChord ? lastStart : cursor;
                    if (isChord) ++chordNotes;
                    if (!isRest && el->child("pitch")) {
                        const int pitch = musicXmlPitch(*el->child("pitch"));
                        if (pitch >= 0 && pitch <= 127) {
                            const int startTick = tickOf(static_cast<double>(start) * kTicksPerBeat / divisions);
                            const int lengthTicks = std::max(1, tickOf(static_cast<double>(dur) * kTicksPerBeat / divisions));
                            // A tie that ends here continues the note of the same pitch that ends at this point.
                            bool tiedOn = false;
                            for (const xml::Element* tie : el->childrenNamed("tie")) {
                                if (tie->attribute("type") == "stop") tiedOn = true;
                            }
                            Note* previous = nullptr;
                            if (tiedOn) {
                                for (auto it = track.notes.rbegin(); it != track.notes.rend(); ++it) {
                                    if (it->noteNum == pitch && it->startTick + it->lengthTicks == startTick) { previous = &*it; break; }
                                }
                            }
                            if (previous) {
                                previous->lengthTicks += lengthTicks;
                            } else {
                                Note n;
                                n.startTick = startTick;
                                n.lengthTicks = lengthTicks;
                                n.noteNum = pitch;
                                // Lyric: the first <lyric> text of the note, else "a".
                                std::string lyric;
                                for (const xml::Element* ly : el->childrenNamed("lyric")) {
                                    const std::string t = ly->childText("text");
                                    if (!t.empty()) { lyric = t; break; }
                                }
                                n.lyric = lyric.empty() ? "a" : lyric;
                                track.notes.push_back(n);
                            }
                        }
                    }
                    if (!isChord) {
                        lastStart = cursor;
                        cursor += dur;
                    }
                }
            }
        }
        if (track.notes.empty()) { ++ignoredParts; continue; }
        sortAndNumber(track);
        project.tracks.push_back(std::move(track));
    }
    if (project.tracks.empty()) {
        error = "The MusicXML score has no notes";
        return false;
    }
    giveLayersOwnColors(project.tracks);
    project.normalizeTracks();
    std::stable_sort(soundTempos.begin(), soundTempos.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    if (!soundTempos.empty()) project.tempo = soundTempos.front().second;
    std::vector<TempoChange> changes;
    for (const auto& [tick, bpm] : soundTempos) changes.push_back({tick, bpm});
    project.tempoChanges = normalizedTempoChanges(project.tempo, changes);
    if (ignoredParts > 0) out.warnings.push_back(std::to_string(ignoredParts) + " parts without notes were left out.");
    if (chordNotes > 0) out.warnings.push_back("Chord notes are imported as notes that start together with the note above them.");
    return true;
}

} // namespace utau::core

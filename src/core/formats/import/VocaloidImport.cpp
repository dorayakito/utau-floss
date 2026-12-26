// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// VOCALOID3 and 4 (.vsqx) and VOCALOID5 and later (.vpr). The tags follow what UtaFormatix reads.
#include "core/formats/ProjectImport.hpp"
#include "core/formats/import/ImportCommon.hpp"

#include "core/formats/Archive.hpp"
#include "core/formats/JsonLite.hpp"
#include "core/formats/XmlLite.hpp"

#include <algorithm>
#include <map>
#include <string>
#include <vector>

namespace utau::core {

using namespace importdetail;

namespace {

constexpr const char* kMeterWarning = "Time signatures are not kept: the project is in 4/4.";
constexpr const char* kVibratoWarning = "VOCALOID's own vibratos are not imported.";

/// The names VSQ3 and VSQ4 give to the same things.
struct Tags {
    const char *measure, *beats, *beatType, *tick, *bpm, *unitTrack, *trackNumber, *trackName, *mute, *solo;
    const char *part, *duration, *key, *velocity, *lyric, *control, *controlValue, *pit, *pbs, *style;
};
constexpr Tags kVsq3 = {"posMes", "nume", "denomi", "posTick", "bpm", "vsTrackNo", "vsTrackNo", "trackName", "mute", "solo",
                        "musicalPart", "durTick", "noteNum", "velocity", "lyric", "mCtrl", "attr", "PIT", "PBS", "noteStyle"};
constexpr Tags kVsq4 = {"m", "nu", "de", "t", "v", "tNo", "tNo", "name", "m", "s",
                        "vsPart", "dur", "n", "v", "y", "cc", "v", "P", "S", "nStyle"};

double numberIn(const xml::Element& e, const char* child, double fallback) { return numberOf(e.childText(child), fallback); }

} // namespace

bool importVsqx(const std::string& filePath, ProjectImport& out, std::string& error) {
    std::string text;
    if (!readFile(filePath, text, error)) return false;
    const auto root = xml::parse(text, error);
    if (!root || (root->name != "vsq3" && root->name != "vsq4")) {
        error = "Not a VSQX file" + (error.empty() ? std::string() : ": " + error);
        return false;
    }
    const Tags& tag = root->name == "vsq3" ? kVsq3 : kVsq4;
    const xml::Element* master = root->child("masterTrack");
    if (!master) {
        error = "Not a VSQX file";
        return false;
    }
    const double resolution = numberIn(*master, "resolution", kTicksPerBeat);
    const double scale = resolution > 0.0 ? kTicksPerBeat / resolution : 1.0;

    std::vector<MeterChange> meters;
    bool otherMeter = false;
    for (const auto* m : master->childrenNamed("timeSig")) {
        meters.push_back({tickOf(numberIn(*m, tag.measure, 0)), tickOf(numberIn(*m, tag.beats, 4)), tickOf(numberIn(*m, tag.beatType, 4))});
        otherMeter = otherMeter || meters.back().beats != 4 || meters.back().beatType != 4;
    }
    std::vector<std::pair<double, double>> tempos;
    for (const auto* t : master->childrenNamed("tempo")) {
        tempos.emplace_back(numberIn(*t, tag.tick, 0) * scale, numberIn(*t, tag.bpm, 12000) / 100.0);
    }

    std::map<std::string, const xml::Element*> units; // the mixer's, by track number
    if (const auto* mixer = root->child("mixer")) {
        for (const auto* u : mixer->childrenNamed("vsUnit")) units[u->childText(tag.unitTrack)] = u;
    }
    std::vector<JsonLayer> layers;
    bool vibrato = false;
    for (const auto* t : root->childrenNamed("vsTrack")) {
        JsonLayer layer;
        layer.name = t->childText(tag.trackName);
        layer.steps = layer.relative = layer.ownGlide = true;
        if (const auto unit = units.find(t->childText(tag.trackNumber)); unit != units.end()) {
            layer.muted = numberIn(*unit->second, tag.mute, 0) != 0.0;
            layer.solo = numberIn(*unit->second, tag.solo, 0) != 0.0;
            layer.pan = std::clamp((numberIn(*unit->second, "pan", 64) - 64.0) / 64.0, -1.0, 1.0);
            layer.volume = vocaloidGain(numberIn(*unit->second, "vol", 0));
        }
        for (const auto* part : t->childrenNamed(tag.part)) {
            const double at = numberIn(*part, tag.tick, 0) * scale;
            double end = at + numberIn(*part, "playTime", 0) * scale;
            for (const auto* n : part->childrenNamed("note")) {
                Note note = jsonNote(at + numberIn(*n, tag.tick, 0) * scale, numberIn(*n, tag.duration, kTicksPerBeat) * scale,
                                     numberIn(*n, tag.key, 60), n->childText(tag.lyric));
                note.velocity = utauVelocity(numberIn(*n, tag.velocity, 64));
                end = std::max(end, static_cast<double>(note.startTick) + note.lengthTicks);
                layer.notes.push_back(std::move(note));
                if (const auto* style = n->child(tag.style)) {
                    for (const auto& v : style->children) {
                        vibrato = vibrato || (v->attribute("id") == "vibLen" && numberOf(v->text, 0) > 0.0);
                    }
                }
            }
            std::vector<std::pair<double, double>> pit, pbs;
            for (const auto* c : part->childrenNamed(tag.control)) {
                const auto* v = c->child(tag.controlValue);
                if (!v) continue;
                const std::string id = v->attribute("id");
                if (id != tag.pit && id != tag.pbs) continue;
                (id == tag.pit ? pit : pbs).emplace_back(numberIn(*c, tag.tick, 0) * scale, numberOf(v->text, id == tag.pit ? 0 : 2));
            }
            PitchRun run = vocaloidRun(std::move(pit), std::move(pbs), at, end);
            if (!run.empty()) layer.runs.push_back(std::move(run));
        }
        layers.push_back(std::move(layer));
    }
    dropLeadIn(layers, tempos, ticksToMeasure(meters, tickOf(numberIn(*master, "preMeasure", 0))));
    if (!finishJsonImport(filePath, tempos, layers, out, error)) return false;
    if (otherMeter) out.warnings.push_back(kMeterWarning);
    if (vibrato) out.warnings.push_back(kVibratoWarning);
    return true;
}

bool importVpr(const std::string& filePath, ProjectImport& out, std::string& error) {
    std::string text;
    ExtractLimits limits;
    limits.maxTotalBytes = 256ull << 20; // of the sequence alone: the audio parts beside it are not read
    json::Value doc;
    if (!readZipEntry(filePath, "Project/sequence.json", text, error, limits) || !json::parse(text, doc, error) ||
        !doc["tracks"].isArray()) {
        error = "Not a VPR file" + (error.empty() ? std::string() : ": " + error);
        return false;
    }
    const json::Value& master = doc["masterTrack"];
    std::vector<std::pair<double, double>> tempos;
    for (const json::Value& t : master["tempo"]["events"].array) {
        tempos.emplace_back(t["pos"].numberOr(0), t["value"].numberOr(12000) / 100.0);
    }
    bool otherMeter = false, vibrato = false;
    for (const json::Value& m : master["timeSig"]["events"].array) {
        otherMeter = otherMeter || m["numer"].numberOr(4) != 4 || m["denom"].numberOr(4) != 4;
    }
    std::vector<JsonLayer> layers;
    int audioParts = 0;
    for (const json::Value& t : doc["tracks"].array) {
        JsonLayer layer;
        layer.name = t["name"].stringOr("");
        layer.steps = layer.relative = layer.ownGlide = true;
        layer.muted = t["isMuted"].boolOr(false);
        layer.solo = t["isSoloMode"].boolOr(false);
        layer.volume = vocaloidGain(t["volume"]["events"].at(0)["value"].numberOr(0));
        layer.pan = std::clamp(t["panpot"]["events"].at(0)["value"].numberOr(0) / 64.0, -1.0, 1.0);
        for (const json::Value& part : t["parts"].array) {
            if (part["wav"].isObject()) { ++audioParts; continue; }
            const double at = part["pos"].numberOr(0);
            double end = at + part["duration"].numberOr(0);
            for (const json::Value& n : part["notes"].array) {
                Note note = jsonNote(at + n["pos"].numberOr(0), n["duration"].numberOr(kTicksPerBeat), n["number"].numberOr(60),
                                     n["lyric"].stringOr(""));
                note.velocity = utauVelocity(n["velocity"].numberOr(64));
                end = std::max(end, static_cast<double>(note.startTick) + note.lengthTicks);
                layer.notes.push_back(std::move(note));
                vibrato = vibrato || (n["vibrato"]["type"].numberOr(0) != 0 && n["vibrato"]["duration"].numberOr(0) > 0);
            }
            std::vector<std::pair<double, double>> pit, pbs;
            for (const json::Value& c : part["controllers"].array) {
                const std::string name = c["name"].stringOr("");
                if (name != "pitchBend" && name != "pitchBendSens") continue;
                auto& list = name == "pitchBend" ? pit : pbs;
                for (const json::Value& e : c["events"].array) list.emplace_back(e["pos"].numberOr(0), e["value"].numberOr(0));
            }
            PitchRun run = vocaloidRun(std::move(pit), std::move(pbs), at, end);
            if (!run.empty()) layer.runs.push_back(std::move(run));
        }
        layers.push_back(std::move(layer));
    }
    dropLeadIn(layers, tempos, 0.0);
    if (!finishJsonImport(filePath, tempos, layers, out, error)) return false;
    if (otherMeter) out.warnings.push_back(kMeterWarning);
    if (vibrato) out.warnings.push_back(kVibratoWarning);
    if (audioParts > 0) out.warnings.push_back("Audio parts are not imported.");
    return true;
}

} // namespace utau::core

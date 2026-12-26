// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/formats/UstWriter.hpp"
#include "core/system/AtomicFile.hpp"
#include "core/formats/UstParser.hpp"

#include <algorithm>
#include <optional>
#include <iomanip>
#include <locale>
#include <sstream>

namespace utau::core {

namespace {

const char* curveTypeToToken(PitchCurveType t) {
    switch (t) {
    case PitchCurveType::Linear: return "s";
    case PitchCurveType::R: return "r";
    case PitchCurveType::J: return "j";
    case PitchCurveType::S: return "";
    }
    return "";
}

} // namespace

void writeUstNoteBody(std::ostream& os, const Note& note, bool includeEmptyOverrides) {
    os << "Length=" << note.lengthTicks << "\n";
    os << "Lyric=" << (note.lyric.empty() ? "a" : note.lyric) << "\n";
    os << "NoteNum=" << note.noteNum << "\n";
    os << "Intensity=" << note.intensity << "\n";
    os << "Modulation=" << note.modulation << "\n";
    os << "Velocity=" << note.velocity << "\n";
    if (!note.flags.empty()) {
        os << "Flags=" << note.flags << "\n";
    }
    if (note.stpMs != 0.0) {
        os << "STP=" << note.stpMs << "\n";
    }
    if (note.preUtteranceOverrideMs.has_value()) {
        os << "PreUtterance=" << *note.preUtteranceOverrideMs << "\n";
    } else if (includeEmptyOverrides) {
        os << "PreUtterance=\n";
    }
    if (note.voiceOverlapOverrideMs.has_value()) {
        os << "VoiceOverlap=" << *note.voiceOverlapOverrideMs << "\n";
    } else if (includeEmptyOverrides) {
        os << "VoiceOverlap=\n";
    }

    // Envelope
    os << "Envelope=" << note.envelope.p1 << "," << note.envelope.p2 << "," << note.envelope.p3 << ","
       << note.envelope.v1 << "," << note.envelope.v2 << "," << note.envelope.v3 << "," << note.envelope.v4
       << ",%," << note.envelope.p4 << "," << note.envelope.p5 << "," << note.envelope.v5 << "\n";

    // Mode1 PitchBend
    if (!note.pitchBend.empty()) {
        os << "PBType=5\n";
        os << "PBStart=" << note.pbStartMs << "\n";
        os << "PitchBend=";
        for (size_t i = 0; i < note.pitchBend.size(); ++i) {
            if (i > 0) os << ",";
            os << note.pitchBend[i];
        }
        os << "\n";
    }

    // Mode2 Pitch points
    if (!note.pitchPoints.empty()) {
        os << "PBS=" << note.pbsTimeMs << ";" << (note.pbsPitchSemis * 10.0) << "\n";
        os << "PBW=";
        for (size_t i = 0; i < note.pitchPoints.size(); ++i) {
            if (i > 0) os << ",";
            os << note.pitchPoints[i].widthMs;
        }
        os << "\nPBY=";
        for (size_t i = 0; i < note.pitchPoints.size(); ++i) {
            if (i > 0) os << ",";
            os << (note.pitchPoints[i].pitchOffsetSemis * 10.0);
        }
        os << "\nPBM=";
        for (size_t i = 0; i < note.pitchPoints.size(); ++i) {
            if (i > 0) os << ",";
            os << curveTypeToToken(note.pitchPoints[i].curveType);
        }
        os << "\n";
    }

    // Vibrato
    static const Note defaults{};
    if (note.vibratoLengthPct > 0.0 || note.vibratoPeriodMs != defaults.vibratoPeriodMs ||
        note.vibratoDepthCents != defaults.vibratoDepthCents || note.vbrFadeInPct != defaults.vbrFadeInPct ||
        note.vbrFadeOutPct != defaults.vbrFadeOutPct || note.vbrPhasePct != 0 || note.vbrPitchOffsetPct != 0) {
        os << "VBR=" << note.vibratoLengthPct << "," << note.vibratoPeriodMs << ","
           << note.vibratoDepthCents << "," << note.vbrFadeInPct << ","
           << note.vbrFadeOutPct << "," << note.vbrPhasePct << ","
           << note.vbrPitchOffsetPct << ",0\n";
    }
}

namespace {

void writeCurve(std::ostream& os, const char* key, const std::vector<ValuePoint>& points) {
    if (points.empty()) return;
    os << key << '=';
    for (size_t i = 0; i < points.size(); ++i) {
        if (i) os << ',';
        os << points[i].offsetMs << ',' << points[i].value;
    }
    os << '\n';
}

bool singleLine(const std::string& s) {
    return s.find_first_of("\r\n\0", 0, 3) == std::string::npos;
}

/// Writes a track's notes. The project's tempo changes go on the first note that starts at or after
/// each change, as classic UTAU reads them; the exact list in the header keeps any tick.
bool writeTrackNotes(std::ostream& os, const std::vector<Note>& notes, int& sectionsLeft,
                     const std::vector<TempoChange>& tempoChanges) {
    if (notes.size() > static_cast<size_t>(sectionsLeft)) return false;
    // Reorder references only. A note can own thousands of bend and automation points.
    std::vector<const Note*> sorted;
    sorted.reserve(notes.size());
    for (const Note& n : notes) sorted.push_back(&n);
    auto earlier = [](const Note* a, const Note* b) { return a->startTick < b->startTick; };
    if (!std::is_sorted(sorted.begin(), sorted.end(), earlier)) {
        std::stable_sort(sorted.begin(), sorted.end(), earlier);
    }

    int cursorTick = 0, previousStart = 0, secIdx = 0;
    size_t nextChange = 0;
    auto writeSectionHeader = [&os, &secIdx]() {
        os << "[#" << std::setw(4) << std::setfill('0') << secIdx++ << "]\n";
    };

    for (const Note* ptr : sorted) {
        const Note& note = *ptr;
        if (note.startTick < 0 || note.lengthTicks < 1 || note.lengthTicks > kMaxUstTick - note.startTick ||
            !singleLine(note.lyric) || !singleLine(note.flags) || !singleLine(note.voiceColor) ||
            !singleLine(note.transitionAlias) || !singleLine(note.phonemizer)) return false;
        if (note.startTick > cursorTick) {
            writeSectionHeader();
            os << "Length=" << (note.startTick - cursorTick) << "\n";
            os << "Lyric=R\n";
            os << "NoteNum=60\n";
        }
        writeSectionHeader();
        writeUstNoteBody(os, note, false);
        std::optional<double> tempoHere;
        while (nextChange < tempoChanges.size() && tempoChanges[nextChange].tick <= note.startTick) {
            tempoHere = tempoChanges[nextChange++].bpm;
        }
        if (tempoHere) os << "Tempo=" << *tempoHere << "\n";
        if (note.startTick < cursorTick) {
            os << "Delta=" << note.startTick - previousStart << "\nDuration=" << note.lengthTicks << "\n";
        }
        if (note.portamentoMs != 80.0) os << "UtauRtPortamento=" << note.portamentoMs << "\n";
        if (note.vibratoVolLinkPct != 0.0) os << "UtauRtVolLink=" << note.vibratoVolLinkPct << "\n";
        if (note.consonantStretch != 100) os << "UtauRtConsonantStretch=" << note.consonantStretch << "\n";
        if (note.vowelStretch != 100) os << "UtauRtVowelStretch=" << note.vowelStretch << "\n";
        if (!note.partStretch.empty()) {
            os << "UtauRtPartStretch=";
            bool first = true;
            for (const auto& [part, p] : note.partStretch) {
                os << (first ? "" : ",") << part << ':' << p.consonant << ':' << p.vowel;
                first = false;
            }
            os << "\n";
        }
        if (!note.voiceColor.empty()) os << "UtauRtVoiceColor=" << note.voiceColor << "\n";
        if (!note.transitionAlias.empty()) os << "UtauRtTransition=" << note.transitionAlias << "\n";
        if (note.toneNote >= 0) os << "UtauRtTone=" << note.toneNote << "\n";
        if (!note.phonemizer.empty()) os << "UtauRtPhonemizer=" << note.phonemizer << "\n";
        writeCurve(os, "UtauRtIntensityCurve", note.intensityCurve);
        writeCurve(os, "UtauRtModulationCurve", note.modulationCurve);
        writeCurve(os, "UtauRtVibratoCurve", note.vibratoCurve);
        writeCurve(os, "UtauRtTensionCurve", note.tensionCurve);
        writeCurve(os, "UtauRtNasalityCurve", note.nasalityCurve);
        writeCurve(os, "UtauRtGrowlCurve", note.growlCurve);
        previousStart = note.startTick;
        cursorTick = note.startTick + note.lengthTicks;
    }
    os << "[#TRACKEND]\n";
    sectionsLeft -= secIdx;
    return sectionsLeft >= 0;
}

void writeTrackMeta(std::ostream& os, const Track& track, size_t index) {
    os << "[#UTAURT_TRACK]\n";
    os << "Index=" << index << "\n";
    os << "Name=" << track.name << "\n";
    if (!track.globalFlags.empty()) os << "Flags=" << track.globalFlags << "\n";
    if (!track.voiceDir.empty()) os << "VoiceDir=" << track.voiceDir << "\n";
    if (!track.phonemizer.empty()) os << "Phonemizer=" << track.phonemizer << "\n";
    os << "Volume=" << track.volume << "\n";
    os << "Pan=" << track.pan << "\n";
    os << "Color=" << track.color << "\n";
    os << "Opacity=" << track.opacity << "\n";
    os << "Muted=" << (track.muted ? "True" : "False") << "\n";
    os << "Solo=" << (track.solo ? "True" : "False") << "\n";
    os << "Visible=" << (track.visible ? "True" : "False") << "\n";
    for (size_t i = 0; i < track.effects.size(); ++i) {
        const EffectSlot& fx = track.effects[i];
        const std::string key = "Effect" + std::to_string(i + 1);
        os << key << "=" << fx.kind << "\n";
        if (!fx.name.empty()) os << key << "Name=" << fx.name << "\n";
        if (fx.bypass) os << key << "Bypass=True\n";
        if (!fx.params.empty()) {
            os << key << "Params=";
            for (size_t k = 0; k < fx.params.size(); ++k) os << (k ? "," : "") << fx.params[k].first << ":" << fx.params[k].second;
            os << "\n";
        }
        if (!fx.state.empty()) os << key << "State=" << fx.state << "\n";
    }
}

bool hasDefaultTrackMeta(const Track& t) {
    const Track def{};
    return t.name == def.name && t.globalFlags.empty() && t.voiceDir.empty() && t.phonemizer.empty() && t.effects.empty() && t.volume == def.volume &&
           t.pan == def.pan && t.color == def.color && t.opacity == def.opacity &&
           t.muted == def.muted && t.solo == def.solo && t.visible == def.visible;
}

} // namespace

// Layout: track 0 is written as a classic UTAU track (readable by UTAU itself).
// Extra layers and per-layer metadata follow the first [#TRACKEND] as
// [#UTAURT_TRACK] sections, each optionally followed by that layer's notes.
std::string serializeUst(const Project& project) {
    static const std::vector<Track> kFallback{Track{}};
    const std::vector<Track>& tracks = project.tracks.empty() ? kFallback : project.tracks;
    const bool writeMeta = tracks.size() > 1 || !hasDefaultTrackMeta(tracks.front());
    if (tracks.size() > kMaxUstTracks || !singleLine(project.name) || !singleLine(project.voiceDir) ||
        !singleLine(project.globalFlags) || !singleLine(project.phonemizer)) return {};
    for (const BackingTrack& b : project.backings) {
        if (!singleLine(b.path)) return {};
    }

    std::ostringstream os;
    os.imbue(std::locale::classic());
    os << std::setprecision(15);
    os << "[#SETTING]\nCharset=UTF-8\nUtauRtVersion=1\n";
    os << "Tempo=" << project.tempo << "\n";
    if (!project.tempoChanges.empty()) {
        os << "UtauRtTempoChanges=";
        for (size_t i = 0; i < project.tempoChanges.size(); ++i) {
            if (i > 0) os << ";";
            os << project.tempoChanges[i].tick << ":" << project.tempoChanges[i].bpm;
        }
        os << "\n";
    }
    os << "Tracks=" << tracks.size() << "\n";
    os << "ProjectName=" << project.name << "\n";
    if (!project.voiceDir.empty()) {
        os << "VoiceDir=" << project.voiceDir << "\n";
    }
    if (!project.globalFlags.empty()) {
        os << "Flags=" << project.globalFlags << "\n";
    }
    if (!project.phonemizer.empty()) os << "UtauRtPhonemizer=" << project.phonemizer << "\n";
    os << "Mode2=" << (project.mode2 ? "True" : "False") << "\n";
    // The first instrumental keeps the keys older versions read; the others are numbered from 2.
    int backingIndex = 0;
    for (const BackingTrack& b : project.backings) {
        if (b.path.empty() || backingIndex >= static_cast<int>(kMaxBackings)) continue;
        const std::string key = "UtauRtBacking" + (backingIndex == 0 ? std::string() : std::to_string(backingIndex + 1));
        ++backingIndex;
        os << key << "Path=" << b.path << "\n";
        os << key << "OffsetMs=" << b.offsetMs << "\n";
        os << key << "GainDb=" << b.gainDb << "\n";
        os << key << "Muted=" << (b.muted ? "True" : "False") << "\n";
    }
    if (tracks.size() > 1 && project.activeTrackIndex > 0) {
        os << "UtauRtActiveTrack=" << project.activeTrackIndex << "\n";
    }

    int sectionsLeft = kMaxUstSections;
    for (size_t i = 0; i < tracks.size(); ++i) {
        const auto& track = tracks[i];
        if (!singleLine(track.name) || !singleLine(track.globalFlags) || !singleLine(track.color) ||
            !singleLine(track.voiceDir) || !singleLine(track.phonemizer)) return {};
        for (const EffectSlot& fx : track.effects) {
            if (!singleLine(fx.kind) || !singleLine(fx.name) || !singleLine(fx.state)) return {};
            for (const auto& [id, v] : fx.params) {
                if (!singleLine(id) || id.find_first_of(":,") != std::string::npos) return {};
            }
        }
        if (i > 0) writeTrackMeta(os, track, i);
        if (!writeTrackNotes(os, track.notes, sectionsLeft, project.tempoChanges)) return {};
        if (i == 0 && writeMeta) writeTrackMeta(os, track, i);
    }
    if (!os || os.tellp() > static_cast<std::streamoff>(kMaxUstBytes)) return {};
    return std::move(os).str();
}

bool saveUstFile(const std::string& filePath, const Project& project) {
    const std::string text = serializeUst(project);
    return !text.empty() && writeFileAtomically(filePath, text);
}

} // namespace utau::core

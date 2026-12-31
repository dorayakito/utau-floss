// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/formats/PortraitMap.hpp"
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace utau::core {

/// Classic UTAU note resolution: 480 ticks per quarter note.
inline constexpr int kTicksPerBeat = 480;

/// Mode2 pitch segment curve shape.
enum class PitchCurveType {
    S,      ///< S-curve (default, "")
    Linear, ///< Linear ("s")
    R,      ///< Ease-out R-curve ("r")
    J       ///< Ease-in J-curve ("j")
};

/// Limits of Note::consonantStretch and Note::vowelStretch (%).
inline constexpr int kMinPhonemeStretch = 25;
inline constexpr int kMaxPhonemeStretch = 400;

/// Single Mode2 pitch control point.
struct PitchControlPoint {
    double widthMs = 40.0;
    double pitchOffsetSemis = 0.0; ///< Relative to note's target pitch (in semitones)
    PitchCurveType curveType = PitchCurveType::S;

    bool operator==(const PitchControlPoint&) const = default;
};

/// Classic UTAU volume envelope (p1..p5 in ms, v1..v5 in %).
struct Envelope {
    double p1 = 0.0;
    double p2 = 5.0;
    double p3 = 35.0;
    double v1 = 0.0;
    double v2 = 100.0;
    double v3 = 100.0;
    double v4 = 0.0;
    double p4 = 0.0;
    double p5 = 0.0;
    double v5 = 100.0;

    bool operator==(const Envelope&) const = default;
};

/// Single entry from a voicebank's oto.ini configuration.
struct OtoEntry {
    std::string wavFile;      ///< Relative WAV filename (e.g. "a.wav")
    std::string alias;        ///< Display/lookup alias (falls back to wav stem if empty)
    double offsetMs = 0.0;    ///< Left blank / start offset (ms)
    double consonantMs = 0.0; ///< Fixed consonant region from offset (ms)
    double cutoffMs = 0.0;    ///< Right blank (negative = from offset, positive = from end)
    double preutteranceMs = 0.0;
    double overlapMs = 0.0;
};

/// One point of an automation curve inside a note.
struct ValuePoint {
    double offsetMs = 0.0; ///< From the note start (ms)
    double value = 0.0;    ///< 0..200
    bool operator==(const ValuePoint&) const = default;
};

/// Lengths of the sounds of one sample a note sings, % of the recording.
struct PartStretch {
    int consonant = 100;
    int vowel = 100;
    bool operator==(const PartStretch&) const = default;
};

/// A single note (or rest "R") in a track.
struct Note {
    int id = 0;
    int startTick = 0;
    int lengthTicks = kTicksPerBeat;
    int noteNum = 60;         ///< MIDI note number (60 = C4)
    std::string lyric = "a";  ///< Phoneme / alias, or "R" for rest
    int intensity = 100;      ///< 0..200 (base value; the curve below takes over when present)
    int modulation = 0;       ///< 0..200 (base value; the curve below takes over when present)
    int velocity = 100;       ///< Consonant velocity (0..200)
    int consonantStretch = 100; ///< Length of the consonant sounds, % of the recording (see Phonemes.hpp)
    int vowelStretch = 100;     ///< Length of the note's vowel up to the end of the fixed region, %
    /// The note's other samples, each stretched on its own so that changing one never moves another:
    /// keys below 0 are the transitions before the main sample (-1 the nearest), above 0 the sounds
    /// after it (1 the first, as "e R"). A syllable sung later in the same note adds 100 per syllable.
    /// The main sample (key 0) is consonantStretch / vowelStretch. Missing keys are 100 %.
    std::map<int, PartStretch> partStretch;
    std::string flags;        ///< Note-level resampler flags
    std::string voiceColor;   ///< Voicebank subbank/voice color name (empty = default)
    std::string transitionAlias; ///< Alias of the transition sung into this note (empty = chosen automatically)
    int toneNote = -1;        ///< Pitch whose prefix.map entry (tone) the aliases take; -1: the note's own
    std::string phonemizer;   ///< Phonemizer of this note alone (empty = the layer's; see kAutomaticPhonemizer)

    // Mode1 freehand pitchbend (values in cents, ~5ms step from pbStartMs)
    double pbStartMs = 0.0;
    std::vector<double> pitchBend;

    // Mode2 pitch control points (PBS, PBW, PBY, PBM)
    double pbsTimeMs = -40.0;
    double pbsPitchSemis = 0.0;
    std::vector<PitchControlPoint> pitchPoints;
    double portamentoMs = 80.0; ///< Fallback auto-portamento when pitchPoints is empty

    // Vibrato (VBR)
    double vibratoLengthPct = 0.0;  ///< % of note tail with vibrato (0..100)
    double vibratoPeriodMs = 180.0; ///< Vibrato cycle period (ms)
    double vibratoDepthCents = 35.0;///< Vibrato amplitude (+/- cents)
    double vbrFadeInPct = 20.0;
    double vbrFadeOutPct = 20.0;
    double vbrPhasePct = 0.0;
    double vbrPitchOffsetPct = 0.0;
    double vibratoVolLinkPct = 0.0; ///< Volume dip linked to the vibrato wave (-100..100; OpenUtau "volLink")

    // Volume envelope & timing overrides
    Envelope envelope;
    double stpMs = 0.0;
    std::optional<double> preUtteranceOverrideMs;
    std::optional<double> voiceOverlapOverrideMs;

    bool operator==(const Note&) const = default;
    /// Optional automation inside the note: value (0..200) at `offsetMs` from the note start,
    /// sorted by offset and linearly interpolated. Empty = the scalar above is used everywhere.
    std::vector<ValuePoint> intensityCurve;
    std::vector<ValuePoint> modulationCurve;
    /// Vibrato depth in cents (0..100) along the note. When present it says where the note has
    /// vibrato and how deep, in place of the vibrato's length, depth and fades.
    std::vector<ValuePoint> vibratoCurve;
    /// Tainah's voice flags as curves, in the flags' own units: tension (T, -100..100), nasality
    /// (N, 0..100) and growl (G, 0..100). Empty = the flag's single value.
    std::vector<ValuePoint> tensionCurve;
    std::vector<ValuePoint> nasalityCurve;
    std::vector<ValuePoint> growlCurve;

    int consonantStretchOf(int part) const {
        if (part == 0) return consonantStretch;
        const auto it = partStretch.find(part);
        return it == partStretch.end() ? 100 : it->second.consonant;
    }
    int vowelStretchOf(int part) const {
        if (part == 0) return vowelStretch;
        const auto it = partStretch.find(part);
        return it == partStretch.end() ? 100 : it->second.vowel;
    }
};

/// The curve of a note that stands for one of Tainah's flags ('T', 'N', 'G'), or null for other flags.
/// The pitch the prefix map is read at for this note: its chosen tone, else its own pitch.
inline int aliasPitch(const Note& n) { return n.toneNote >= 0 ? n.toneNote : n.noteNum; }

inline std::vector<ValuePoint>* flagCurve(Note& n, const std::string& flag) {
    if (flag == "T") return &n.tensionCurve;
    if (flag == "N") return &n.nasalityCurve;
    if (flag == "G") return &n.growlCurve;
    return nullptr;
}
inline const std::vector<ValuePoint>* flagCurve(const Note& n, const std::string& flag) {
    return flagCurve(const_cast<Note&>(n), flag);
}

/// Voicebank metadata and oto.ini entries.
struct Voicebank {
    std::string name = "Default";
    std::string author;
    std::string imagePath;
    std::string portraitPath;     ///< character.yaml "portrait", relative to rootDir
    double portraitOpacity = 0.67; ///< character.yaml "portrait_opacity" (OpenUtau's default when absent)
    std::string web;
    PortraitMap portraits; ///< portraits.yaml: other pictures for some colors and aliases
    std::string sampleWav;
    std::vector<std::string> characterLines;
    std::string readmeText;
    std::string rootDir;
    std::vector<std::string> voiceColors; ///< Named voice colors from character.yaml (excluding default)
    std::vector<OtoEntry> entries;
    std::vector<std::string> otoFiles; ///< The oto.ini files `entries` were read from (saving rewrites each)
};

/// Phonemizer name that means the built-in choice of aliases, where an empty name would mean "the
/// same as the level above" (a note follows its layer, a layer the project).
inline constexpr const char* kAutomaticPhonemizer = "@automatic";

/// One effect in a layer's chain: a built-in one ("reverb", "eq31", ...) or a VST3 plugin
/// ("vst3:<bundle path>#<class id>"). Values are by parameter id; a VST3 keeps its own state.
struct EffectSlot {
    std::string kind;
    std::string name;   ///< As shown; for a VST3, the plugin's name
    bool bypass = false;
    std::vector<std::pair<std::string, double>> params;
    std::string state;  ///< VST3: component and controller state, base64
    bool operator==(const EffectSlot&) const = default;
    double param(const std::string& id, double fallback) const {
        for (const auto& [k, v] : params) if (k == id) return v;
        return fallback;
    }
    void setParam(const std::string& id, double value) {
        for (auto& [k, v] : params) if (k == id) { v = value; return; }
        params.emplace_back(id, value);
    }
};

/// A single arrangement layer / track (multitrack support).
struct Track {
    int id = 1;
    std::string name = "Layer 1";
    std::string globalFlags;
    std::vector<Note> notes;
    double volume = 1.0;
    double pan = 0.0;              ///< -1.0 (Left) .. 0.0 (Center) .. +1.0 (Right)
    std::string voiceDir;          ///< Voicebank this layer sings with (empty = the project's)
    std::string phonemizer;        ///< Phonemizer of this layer (empty = the project's; see kAutomaticPhonemizer)
    std::vector<EffectSlot> effects; ///< Applied in order to the layer's voice, before volume and pan
    std::string color = "#00A5E1"; ///< Hex color for layer notes and swatch
    double opacity = 1.0;          ///< 0.1 .. 1.0 visual opacity in piano roll
    bool muted = false;
    bool solo = false;
    bool visible = true;

    bool operator==(const Track&) const = default;
};

/// The notes of `track` as the engine sings them: each note without a phonemizer of its own gets the
/// layer's. Notes that have one keep it.
inline std::vector<Note> withLayerPhonemizer(std::vector<Note> notes, const Track& track) {
    if (!track.phonemizer.empty()) {
        for (Note& n : notes) {
            if (n.phonemizer.empty()) n.phonemizer = track.phonemizer;
        }
    }
    return notes;
}

inline constexpr int kMinBackingGainDb = -40, kMaxBackingGainDb = 6;

/// An instrumental played along with the singing: an audio file placed on the project's timeline.
/// A project can have several (a mix and its stems, a guide vocal...).
struct BackingTrack {
    std::string path;       ///< Empty: there is none
    double offsetMs = 0.0;  ///< Positive: the audio starts later than the project's start
    double gainDb = 0.0; ///< The controls go from kMinBackingGainDb to kMaxBackingGainDb
    bool muted = false;
    std::vector<EffectSlot> effects; ///< Applied in order to the audio, before its volume

    bool operator==(const BackingTrack&) const = default;
};

/// A tempo change: from `tick` on the project runs at `bpm`, until the next change.
struct TempoChange {
    int tick = 0;
    double bpm = 120.0;
    bool operator==(const TempoChange&) const = default;
};

/// Top-level UTAU-RT project.
///
/// Notes live exclusively inside `tracks` (single source of truth). A project
/// always holds at least one track; use `activeTrack()` to reach the layer
/// currently being edited.
struct Project {
    std::string name = "Untitled";
    double tempo = 120.0;                 ///< Tempo at the start of the project
    std::vector<TempoChange> tempoChanges; ///< Later tempos, sorted by tick (see TempoMap)
    std::string globalFlags;
    std::string voiceDir;
    std::vector<Track> tracks{Track{}};
    int activeTrackIndex = 0;
    bool mode2 = true;
    std::string phonemizer; ///< File name without extension; empty = automatic
    std::vector<BackingTrack> backings; ///< Instrumentals, played together; drawn in this order

    /// Guarantees the "at least one track" invariant and a valid active index.
    void normalizeTracks() {
        if (tracks.empty()) tracks.emplace_back();
        if (activeTrackIndex < 0 || activeTrackIndex >= static_cast<int>(tracks.size())) {
            activeTrackIndex = 0;
        }
    }

    Track& activeTrack() {
        normalizeTracks();
        return tracks[static_cast<size_t>(activeTrackIndex)];
    }

    const Track& activeTrack() const {
        static const Track kEmpty{};
        if (tracks.empty()) return kEmpty;
        const int idx = (activeTrackIndex >= 0 && activeTrackIndex < static_cast<int>(tracks.size()))
            ? activeTrackIndex : 0;
        return tracks[static_cast<size_t>(idx)];
    }

    /// Some layer is soloed: only the soloed layers are heard, and no instrumental.
    bool anySolo() const {
        for (const Track& t : tracks) if (t.solo) return true;
        return false;
    }

    bool operator==(const Project&) const = default;
};

} // namespace utau::core

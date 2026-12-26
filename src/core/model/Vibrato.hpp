// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Note vibrato: pitch and volume of the vibrato curve, following OpenUtau's UVibrato so that
// values carry over between the two programs. All "pct" fields are percentages as in the UI.
#include "core/model/Models.hpp"
#include "core/model/TempoMap.hpp"

#include <algorithm>
#include <cmath>

namespace utau::core {

constexpr double kVibPi = 3.14159265358979323846;

/// Tail of a note that gets vibrato from the vibrato button and brush.
constexpr double kVibratoOnLengthPct = 60.0;

/// Turns a note's vibrato on (its tail, with the depth it has, or 35 ct) or off. Period and fades stay.
inline void setVibrato(Note& note, bool on) {
    note.vibratoLengthPct = on ? kVibratoOnLengthPct : 0.0;
    note.vibratoCurve.clear(); // the button and the brush go back to the plain vibrato
    if (on && note.vibratoDepthCents <= 0.0) note.vibratoDepthCents = 35.0;
}

struct VibratoSample {
    double pitchCents = 0.0; ///< Offset added to the note's pitch
    double gain = 1.0;       ///< Linear volume multiplier (1 = unchanged)
};

/// Whether the note has any vibrato, from its parameters or from its curve.
inline bool hasVibrato(const Note& note) {
    if (note.vibratoCurve.empty()) return note.vibratoLengthPct > 0.0;
    return std::any_of(note.vibratoCurve.begin(), note.vibratoCurve.end(),
                       [](const ValuePoint& p) { return p.value > 0.0; });
}

/// Depth of a vibrato curve at `offsetMs` from the note start; the end points hold outside it.
inline double vibratoCurveAt(const std::vector<ValuePoint>& curve, double offsetMs) {
    if (curve.empty()) return 0.0;
    const auto next = std::lower_bound(curve.begin(), curve.end(), offsetMs,
        [](const ValuePoint& p, double x) { return p.offsetMs < x; });
    if (next == curve.begin()) return curve.front().value;
    if (next == curve.end()) return curve.back().value;
    const auto prev = next - 1;
    const double f = (offsetMs - prev->offsetMs) / std::max(1e-9, next->offsetMs - prev->offsetMs);
    return prev->value + (next->value - prev->value) * f;
}

/// Vibrato at `noteRelSec` seconds from the note's nominal start, for a note `noteDurSec` long.
/// Outside the vibrato span (the note's tail) the result is neutral.
inline VibratoSample evaluateVibrato(const Note& note, double noteRelSec, double noteDurSec) {
    VibratoSample out;
    const bool drawn = !note.vibratoCurve.empty();
    if ((!drawn && note.vibratoLengthPct <= 0.0) || noteDurSec <= 0.0 ||
        noteRelSec < 0.0 || noteRelSec > noteDurSec) return out;

    // A drawn curve runs the wave over the whole note and is its own fade.
    const double length = drawn ? 1.0 : std::clamp(note.vibratoLengthPct, 0.0, 100.0) / 100.0;
    const double nStart = 1.0 - length;
    const double nIn = length * (drawn ? 0.0 : std::clamp(note.vbrFadeInPct, 0.0, 100.0) / 100.0);
    const double nOut = length * (drawn ? 0.0 : std::clamp(note.vbrFadeOutPct, 0.0, 100.0) / 100.0);
    const double nPos = noteRelSec / noteDurSec;
    if (nPos < nStart) return out;
    const double nPeriod = std::max(1e-6, note.vibratoPeriodMs / (noteDurSec * 1000.0));
    const double shift = note.vbrPhasePct / 100.0;

    // Both fades may be longer than half the span. Follow the lower gain where they
    // overlap so the pitch and volume stay continuous at the meeting point.
    double envelope = 1.0;
    if (nIn > 1e-9) envelope = std::min(envelope, (nPos - nStart) / nIn);
    if (nOut > 1e-9) envelope = std::min(envelope, (1.0 - nPos) / nOut);
    if (envelope <= 0.0) return out;

    const double t = (nPos - nStart) / nPeriod + shift;
    const double wave = std::sin(2.0 * kVibPi * t);
    const double depth = drawn ? std::max(0.0, vibratoCurveAt(note.vibratoCurve, noteRelSec * 1000.0))
                               : note.vibratoDepthCents;
    if (drawn && depth <= 0.0) return out;
    out.pitchCents = (wave * depth + depth * note.vbrPitchOffsetPct / 100.0) * envelope;
    if (drawn) envelope = std::min(1.0, depth / 35.0); // how much of the volume link applies

    // Volume link: a positive value dips the volume with the wave; a negative one inverts it,
    // shifted by half a period, as OpenUtau does.
    if (note.vibratoVolLinkPct != 0.0) {
        const double volWave = note.vibratoVolLinkPct < 0.0 ? -wave : wave;
        const double link = std::min(std::abs(note.vibratoVolLinkPct), 100.0) / 100.0;
        out.gain = std::clamp(1.0 - (0.3 - volWave * 0.5) * link * envelope, 0.0, 2.0);
    }
    return out;
}

/// Depth in cents the note's vibrato has at `noteRelSec`, whichever way it was set.
inline double vibratoDepthAt(const Note& note, double noteRelSec, double noteDurSec) {
    if (!note.vibratoCurve.empty()) return vibratoCurveAt(note.vibratoCurve, noteRelSec * 1000.0);
    if (note.vibratoLengthPct <= 0.0 || noteDurSec <= 0.0) return 0.0;
    const double length = std::clamp(note.vibratoLengthPct, 0.0, 100.0) / 100.0;
    const double in = length * std::clamp(note.vbrFadeInPct, 0.0, 100.0) / 100.0;
    const double out = length * std::clamp(note.vbrFadeOutPct, 0.0, 100.0) / 100.0;
    const double pos = noteRelSec / noteDurSec;
    if (pos < 1.0 - length || pos > 1.0) return 0.0;
    double fade = 1.0;
    if (in > 1e-9) fade = std::min(fade, (pos - (1.0 - length)) / in);
    if (out > 1e-9) fade = std::min(fade, (1.0 - pos) / out);
    return note.vibratoDepthCents * std::max(0.0, fade);
}

/// Vibrato pitch (cents) of `note` at `tSec` seconds on the project timeline, the time base used
/// by evaluatePitchAtTime. The synth and the piano roll both use this, so what is drawn is what
/// is rendered. Zero outside the note's vibrato span.
inline double vibratoCentsAtTime(const Note& note, double tSec, const TempoMap& tempo) {
    if (!hasVibrato(note)) return 0.0;
    const double startSec = tempo.secondsAt(note.startTick);
    const double durSec = tempo.secondsBetween(note.startTick, note.lengthTicks);
    return evaluateVibrato(note, tSec - startSec, durSec).pitchCents;
}

} // namespace utau::core

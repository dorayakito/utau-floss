// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/model/CurveStroke.hpp"
#include "core/model/PitchCurve.hpp"
#include "core/model/Vibrato.hpp"
#include "core/tools/AutoPitch.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>

using namespace utau::core;

namespace {

void check(double actual, double expected, const char* what, double tolerance = 1e-8) {
    if (std::abs(actual - expected) <= tolerance) return;
    std::cerr << what << ": got " << actual << ", expected " << expected << '\n';
    std::exit(EXIT_FAILURE);
}

void testTakeover() {
    std::vector<Note> notes(2);
    auto& a = notes[0];
    auto& b = notes[1];
    b.startTick = 480; // 500 ms
    b.noteNum = 64;
    a.pitchBend.assign(101, 50.0);
    a.pitchPoints.push_back({100.0, 1.0, PitchCurveType::Linear});
    a.vibratoLengthPct = 100.0;
    a.vibratoPeriodMs = 80.0;
    a.vibratoDepthCents = 30.0;
    a.vbrFadeOutPct = 0.0;
    // At 460 ms the previous note ends its ownership on 60 + 1 + .5 - .3.
    for (bool explicitCurve : {false, true}) {
        if (explicitCurve) ensureDefaultMode2Points(b, &a);
        for (size_t source : {0, 1}) {
            PitchCursor cursor(notes, source, 120.0, true);
            check(cursor.at(0.459999), 61.2, "preutterance", 1e-5);
            check(cursor.at(0.460), 61.2, "join");
            check(cursor.at(0.500), 62.6, "centred S glide with carried bend and vibrato");
            check(cursor.at(0.540), 64.0, "glide end");
        }
    }
    b.pitchPoints.front().widthMs = 10.0;
    check(pitchLineAtTime(notes, 1, 0.470, 120.0, true), 64.0, "short explicit PBW endpoint");
    b.pbsPitchSemis = -2.0;
    check(pitchLineAtTime(notes, 1, 0.460, 120.0, true), 62.0, "deliberate PBS jump");
    b.pitchPoints.clear();
    b.startTick += 60;
    check(pitchLineAtTime(notes, 1, 0.5625, 120.0, true), 64.0, "no glide over a rest");
}

void testSegmentsAndSeeks() {
    std::vector<Note> notes(3);
    notes[0].pbStartMs = -5.0;
    notes[0].pitchBend = {-100.0, 50.0, 100.0};
    notes[1].lyric = "+";
    notes[1].startTick = 480;
    notes[1].noteNum = 62;
    notes[2].lyric = "+~";
    notes[2].startTick = 960;
    notes[2].noteNum = 64;
    PitchCursor plain(notes, 0, 120.0, false);
    check(plain.at(0.0025), 60.75, "Mode1 sample interpolation");
    check(plain.at(0.499), 60.0, "Mode1 holds before tie");
    check(plain.at(1.0), 64.0, "Mode1 tie chain");
    check(plain.at(0.5), 62.0, "Mode1 rewind");

    auto& first = notes[0];
    first.pbsTimeMs = 0.0;
    first.pitchPoints = {{80.0, 2.0, PitchCurveType::Linear}, {80.0, 3.0, PitchCurveType::R},
                         {80.0, 4.0, PitchCurveType::J}, {80.0, 0.0, PitchCurveType::S}};
    PitchCursor line(notes, 0, 120.0, true);
    check(line.at(0.040), 61.0, "linear");
    check(line.at(0.120), 62.0 + std::sqrt(0.5), "R");
    check(line.at(0.200), 64.0 - std::sqrt(0.5), "J");
    check(line.at(0.280), 62.0, "S");
    for (int ms = -10; ms <= 1500; ++ms) {
        const size_t owner = ms < 460 ? 0 : (ms < 960 ? 1 : 2);
        const double sec = ms * 0.001;
        check(line.at(sec), evaluatePitchAtTime(notes, owner, sec, 120.0, true), "editor/render parity");
    }
    check(line.at(0.04), 61.0, "rewind after tie");
}

void testVibrato() {
    Note n;
    n.startTick = 480;
    const TempoMap tempo(120.0, {{480, 60.0}}); // the note starts a tempo change to 60 bpm
    n.vibratoLengthPct = 100.0;
    n.vibratoPeriodMs = 1000.0;
    n.vibratoDepthCents = 80.0;
    n.vbrFadeInPct = n.vbrFadeOutPct = 80.0;
    n.vibratoVolLinkPct = -100.0;
    check(vibratoCentsAtTime(n, 0.750, tempo), 25.0, "tempo change keeps the scheduled start");
    check(evaluateVibrato(n, 0.750, 1.0).pitchCents, -25.0, "overlapping fades");
    check(evaluateVibrato(n, 0.750, 1.0).gain, 1.0625, "inverted volume link");
    n.vbrFadeOutPct = 0.0;
    check(evaluateVibrato(n, 1.250, 1.0).pitchCents, 0.0, "no vibrato leaking past end");
    check(evaluateVibrato(n, 1.250, 1.0).gain, 1.0, "no volume link leaking past end");
}

/// A drawn vibrato curve says where the note vibrates and how deep.
void testVibratoCurve() {
    Note n;
    n.vibratoPeriodMs = 1000.0;
    n.vibratoCurve = {{0.0, 0.0}, {400.0, 0.0}, {401.0, 50.0}, {1000.0, 50.0}};
    check(evaluateVibrato(n, 0.250, 1.0).pitchCents, 0.0, "no vibrato where the curve is at zero");
    check(evaluateVibrato(n, 0.750, 1.0).pitchCents, -50.0, "the curve gives the depth, without the button");
    n.vibratoLengthPct = 100.0;
    n.vibratoDepthCents = 80.0;
    check(evaluateVibrato(n, 0.250, 1.0).pitchCents, 0.0, "the curve replaces the vibrato of the note");
    check(hasVibrato(n) ? 1.0 : 0.0, 1.0, "a drawn curve counts as vibrato");
    setVibrato(n, true);
    check(n.vibratoCurve.empty() ? 1.0 : 0.0, 1.0, "the button goes back to the plain vibrato");
}

void testLongPhrase() {
    // The overlapping glides used to recurse through the entire prefix.
    std::vector<Note> notes(32000);
    for (size_t i = 0; i < notes.size(); ++i) {
        notes[i].startTick = static_cast<int>(i) * 15;
        notes[i].lengthTicks = 15;
    }
    const double lastTakeover = notes.back().startTick / 960.0 - 0.04;
    check(pitchLineAtTime(notes, notes.size() - 1, lastTakeover, 120.0, true), 60.0, "long phrase");
}

void testFlags() {
    const std::string flags = "g-10Hb80b5Ht-20t3P0";
    check(getFlagValue(flags, 'g', 0.0), -10.0, "one letter");
    check(getFlagValue("T10g5T50", 'T', 0.0), 50.0, "a note's flag, written after the track's, wins");
    check(getFlagValue(flags, "Hb", 100.0), 80.0, "two letters");
    check(getFlagValue(flags, 'b', 0.0), 5.0, "b is not Hb");
    check(getFlagValue(flags, 't', 0.0), 3.0, "t is not Ht");
    check(getFlagValue("H20G30", 'G', 0.0), 30.0, "H with a number is a flag of one letter");
    check(getFlagValue("H20G30", 'H', 0.0), 20.0, "H alone");
    check(setFlagValue(flags, "Hb", 100, 100) == "g-10b5Ht-20t3P0", 1.0, "removed at the value of the engine");
    check(setFlagValue(flags, "Hb", 0, 100) == "g-10b5Ht-20t3P0Hb0", 1.0, "zero is kept when it means something");
    check(setFlagValue(flags, 't', 0) == "g-10Hb80b5Ht-20P0", 1.0, "t removed, Ht kept");
}

/// The choices given to the AutoPitch model, with a stand-in that draws a dip of 30 grid steps at the
/// start of each note plus what it finds in the features, so their noise shows.
void testAutoPitchTake() {
    using namespace autopitch;
    Config cfg;
    cfg.dt = 5;
    cfg.smoothWindow = 1;
    cfg.rdpEpsilon = 0.5f;
    cfg.lyricConditioning = "none";
    const ChunkRunner run = [](const std::vector<float>& f, const std::vector<std::int64_t>&, int, int len, std::vector<float>& out,
                               std::string&) {
        out.assign(static_cast<size_t>(len) * 2, 0.f);
        int since = 1000;
        for (int t = 0; t < len; ++t) {
            since = f[static_cast<size_t>(2 * len + t)] > 0.5f ? 0 : since + 1;
            out[static_cast<size_t>(t)] = (since < 30 ? -0.1f : 0.f) + 0.1f * (f[static_cast<size_t>(8 * len + t)] - (since < 1000 ? 1.f : 0.f));
        }
        return true;
    };
    std::vector<Note> notes(3);
    for (int i = 0; i < 3; ++i) {
        notes[static_cast<size_t>(i)].startTick = 480 + i * 960;
        notes[static_cast<size_t>(i)].lengthTicks = 960;
        notes[static_cast<size_t>(i)].noteNum = 60 + i;
    }
    std::string error;
    const auto draw = [&](const Take& take, const TempoMap& tempo) {
        Curve c;
        check(predictTake(notes, tempo, cfg, take, run, c, error) ? 1.0 : 0.0, 1.0, "the take is drawn");
        for (size_t i = 1; i < c.ticks.size(); ++i) check(c.ticks[i] > c.ticks[i - 1] ? 1.0 : 0.0, 1.0, "ascending ticks");
        return c;
    };
    // Where the dip of the second note ends, in ticks from its start.
    const auto dip = [](const Curve& c) {
        int end = 0;
        for (size_t i = 0; i < c.ticks.size(); ++i) {
            if (c.ticks[i] >= 1440 && c.ticks[i] < 2300 && c.cents[i] < -60) end = c.ticks[i] - 1440;
        }
        return end;
    };
    const Curve plain = draw({}, 120.0);
    Curve direct;
    predict(notes, {}, 120.0, cfg, run, direct, error);
    check(plain.ticks == direct.ticks && plain.cents == direct.cents, 1.0, "the default take is the plain prediction");
    check(dip(plain), 145.0, "plain dip", 5.0);

    Take fast, slow, steady;
    fast.speed = 2.0;
    slow.speed = 0.5;
    steady.steadyTempo = true;
    check(dip(draw(fast, 120.0)), 72.0, "twice as fast", 5.0);
    check(dip(draw(slow, 120.0)), 290.0, "half as fast", 10.0);
    check(dip(draw(fast, TempoMap(120.0, {{960, 60.0}}))), 72.0, "the speed follows the beat", 5.0);
    check(dip(draw(steady, 120.0)), 145.0, "steady at 120 is the plain one", 5.0);
    check(dip(draw(steady, 60.0)), 72.0, "same time at 60 bpm", 5.0);
    check(dip(draw(steady, 240.0)), 290.0, "same time at 240 bpm", 10.0);
    check(dip(draw(steady, TempoMap(120.0, {{960, 60.0}}))), 72.0, "same time after a tempo change", 5.0);
    const Curve whole = draw(slow, 120.0);
    check(whole.ticks.back() >= 480 + 3 * 960, 1.0, "the curve reaches the end of the song");

    Take one, two;
    one.variation = two.variation = 1.0;
    two.version = 2;
    const Curve first = draw(one, 120.0), again = draw(one, 120.0), second = draw(two, 120.0);
    check(first.ticks == again.ticks && first.cents == again.cents, 1.0, "a version is always the same");
    check(first.cents != second.cents && first.cents != plain.cents, 1.0, "versions differ");
}

void testCurveStroke() {
    std::vector<ValuePoint> curve;
    // On an empty curve only the drawn stretch changes: the ends keep the note's value.
    strokeCurve(curve, 100.0, 200.0, 150.0, 300.0, 50.0);
    check(curve.front().value, 100.0, "before the stroke");
    check(curve.back().value, 100.0, "after the stroke");
    check(static_cast<double>(curve.size()), 4.0, "points of a stroke");
    // Drawing back over it replaces what was there, leaving no old points inside.
    strokeCurve(curve, 100.0, 350.0, 120.0, 150.0, 120.0);
    for (const auto& p : curve) {
        if (p.offsetMs >= 150.0 && p.offsetMs <= 350.0) check(p.value, 120.0, "redrawn stretch");
    }
    const auto natural = [](double) { return 100.0; };
    eraseCurve(curve, natural, 100.0, 400.0);
    check(static_cast<double>(curve.size()), 0.0, "erasing all that was drawn empties the curve");
}

} // namespace

int main() {
    testCurveStroke();
    testAutoPitchTake();
    testFlags();
    testTakeover();
    testVibratoCurve();
    testSegmentsAndSeeks();
    testVibrato();
    testLongPhrase();
}

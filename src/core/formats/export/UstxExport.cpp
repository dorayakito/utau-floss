// SPDX-License-Identifier: GPL-3.0-or-later
// USTX (OpenUtau).
#include "core/formats/export/ExportCommon.hpp"

#include "core/model/PitchCurve.hpp"
#include "core/model/TempoMap.hpp"

#include <utility>
#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <sstream>

namespace utau::core::exportdetail {

namespace {

std::string curveShape(PitchCurveType t) {
    switch (t) {
    case PitchCurveType::R: return "o";
    case PitchCurveType::Linear: return "l";
    case PitchCurveType::J: return "i";
    case PitchCurveType::S: break;
    }
    return "io";
}

} // namespace

std::string writeUstx(const Project& project, ExportReport& report) {
    const TempoMap tempo = tempoMapOf(project);
    YAML::Emitter y;
    y << YAML::BeginMap;
    y << YAML::Key << "name" << YAML::Value << project.name;
    y << YAML::Key << "comment" << YAML::Value << "";
    y << YAML::Key << "output_dir" << YAML::Value << "Vocal";
    y << YAML::Key << "cache_dir" << YAML::Value << "UCache";
    y << YAML::Key << "ustx_version" << YAML::Value << "0.6";
    y << YAML::Key << "resolution" << YAML::Value << kTicksPerBeat;
    y << YAML::Key << "bpm" << YAML::Value << project.tempo;
    y << YAML::Key << "beat_per_bar" << YAML::Value << 4;
    y << YAML::Key << "beat_unit" << YAML::Value << 4;
    y << YAML::Key << "expressions" << YAML::Value << YAML::BeginMap;
    const auto expression = [&](const char* abbr, const char* name, const char* type, int min, int max, int def) {
        y << YAML::Key << abbr << YAML::Value << YAML::BeginMap << YAML::Key << "name" << YAML::Value << name << YAML::Key << "abbr"
          << YAML::Value << abbr << YAML::Key << "type" << YAML::Value << type << YAML::Key << "min" << YAML::Value << min << YAML::Key
          << "max" << YAML::Value << max << YAML::Key << "default_value" << YAML::Value << def << YAML::Key << "is_flag" << YAML::Value
          << false << YAML::Key << "flag" << YAML::Value << "" << YAML::EndMap;
    };
    expression("vel", "velocity", "Numerical", 0, 200, 100);
    expression("vol", "volume", "Numerical", 0, 200, 100);
    expression("mod", "modulation", "Numerical", 0, 100, 0);
    expression("pitd", "pitch deviation", "Curve", -1200, 1200, 0);
    y << YAML::EndMap;
    y << YAML::Key << "time_signatures" << YAML::Value << YAML::BeginSeq << YAML::BeginMap << YAML::Key << "bar_position" << YAML::Value << 0
      << YAML::Key << "beat_per_bar" << YAML::Value << 4 << YAML::Key << "beat_unit" << YAML::Value << 4 << YAML::EndMap << YAML::EndSeq;
    y << YAML::Key << "tempos" << YAML::Value << YAML::BeginSeq;
    for (const auto& t : allTempos(project)) {
        y << YAML::BeginMap << YAML::Key << "position" << YAML::Value << t.tick << YAML::Key << "bpm" << YAML::Value << t.bpm << YAML::EndMap;
    }
    y << YAML::EndSeq;
    y << YAML::Key << "tracks" << YAML::Value << YAML::BeginSeq;
    for (const Track& t : project.tracks) {
        const double db = t.volume <= 0.0 ? -24.0 : std::clamp(20.0 * std::log10(t.volume), -24.0, 12.0);
        y << YAML::BeginMap << YAML::Key << "track_name" << YAML::Value << t.name << YAML::Key << "track_color" << YAML::Value << "Blue"
          << YAML::Key << "mute" << YAML::Value << t.muted << YAML::Key << "solo" << YAML::Value << t.solo << YAML::Key << "volume"
          << YAML::Value << std::round(db * 10.0) / 10.0 << YAML::Key << "pan" << YAML::Value << std::round(t.pan * 100.0) << YAML::EndMap;
    }
    y << YAML::EndSeq;
    y << YAML::Key << "voice_parts" << YAML::Value << YAML::BeginSeq;
    bool flags = false, envelope = false;
    for (size_t ti = 0; ti < project.tracks.size(); ++ti) {
        const Track& track = project.tracks[ti];
        std::vector<Note> sorted = track.notes;
        std::stable_sort(sorted.begin(), sorted.end(), [](const Note& a, const Note& b) { return a.startTick < b.startTick; });
        y << YAML::BeginMap << YAML::Key << "name" << YAML::Value << track.name << YAML::Key << "comment" << YAML::Value << ""
          << YAML::Key << "track_no" << YAML::Value << static_cast<int>(ti) << YAML::Key << "position" << YAML::Value << 0;
        y << YAML::Key << "notes" << YAML::Value << YAML::BeginSeq;
        std::vector<std::pair<int, int>> pitd; // (tick, cents): the Mode1 bend, which has no point form
        for (size_t i = 0; i < sorted.size(); ++i) {
            const Note& n = sorted[i];
            if (isRestLyric(n.lyric)) continue;
            flags = flags || !n.flags.empty();
            envelope = envelope || !(n.envelope == Envelope{});
            y << YAML::BeginMap << YAML::Key << "position" << YAML::Value << n.startTick << YAML::Key << "duration" << YAML::Value
              << std::max(1, n.lengthTicks) << YAML::Key << "tone" << YAML::Value << n.noteNum << YAML::Key << "lyric" << YAML::Value
              << (n.lyric == "-" ? std::string("+") : n.lyric);
            // The Mode2 points as OpenUtau's own: x in ms from the note, y in 10 cents.
            y << YAML::Key << "pitch" << YAML::Value << YAML::BeginMap << YAML::Key << "data" << YAML::Value << YAML::BeginSeq;
            if (project.mode2) {
                Note filled = n;
                ensureDefaultMode2Points(filled, i > 0 ? &sorted[i - 1] : nullptr);
                double x = filled.pbsTimeMs;
                std::string shape = filled.pitchPoints.empty() ? "io" : curveShape(filled.pitchPoints.front().curveType);
                y << YAML::BeginMap << YAML::Key << "x" << YAML::Value << x << YAML::Key << "y" << YAML::Value << filled.pbsPitchSemis * 10.0
                  << YAML::Key << "shape" << YAML::Value << shape << YAML::EndMap;
                for (size_t k = 0; k < filled.pitchPoints.size(); ++k) {
                    const auto& p = filled.pitchPoints[k];
                    x += p.widthMs;
                    shape = k + 1 < filled.pitchPoints.size() ? curveShape(filled.pitchPoints[k + 1].curveType) : "io";
                    y << YAML::BeginMap << YAML::Key << "x" << YAML::Value << x << YAML::Key << "y" << YAML::Value << p.pitchOffsetSemis * 10.0
                      << YAML::Key << "shape" << YAML::Value << shape << YAML::EndMap;
                }
                if (filled.pitchPoints.empty()) {
                    y << YAML::BeginMap << YAML::Key << "x" << YAML::Value << x + std::max(1.0, filled.portamentoMs) << YAML::Key << "y"
                      << YAML::Value << 0 << YAML::Key << "shape" << YAML::Value << "io" << YAML::EndMap;
                }
            }
            y << YAML::EndSeq << YAML::Key << "snap_first" << YAML::Value << false << YAML::EndMap;
            y << YAML::Key << "vibrato" << YAML::Value << YAML::BeginMap << YAML::Key << "length" << YAML::Value << n.vibratoLengthPct
              << YAML::Key << "period" << YAML::Value << n.vibratoPeriodMs << YAML::Key << "depth" << YAML::Value << n.vibratoDepthCents
              << YAML::Key << "in" << YAML::Value << n.vbrFadeInPct << YAML::Key << "out" << YAML::Value << n.vbrFadeOutPct << YAML::Key
              << "shift" << YAML::Value << n.vbrPhasePct << YAML::Key << "drift" << YAML::Value << n.vbrPitchOffsetPct << YAML::Key
              << "vol_link" << YAML::Value << n.vibratoVolLinkPct << YAML::EndMap;
            y << YAML::Key << "phoneme_expressions" << YAML::Value << YAML::BeginSeq;
            const auto expr = [&](const char* abbr, int value, int def) {
                if (value == def) return;
                y << YAML::BeginMap << YAML::Key << "index" << YAML::Value << 0 << YAML::Key << "abbr" << YAML::Value << abbr << YAML::Key
                  << "value" << YAML::Value << value << YAML::EndMap;
            };
            expr("vel", n.velocity, 100);
            expr("vol", n.intensity, 100);
            expr("mod", std::min(100, n.modulation), 0);
            y << YAML::EndSeq << YAML::Key << "phoneme_overrides" << YAML::Value << YAML::BeginSeq << YAML::EndSeq;
            y << YAML::EndMap;
            if (!n.pitchBend.empty()) {
                const double startMs = tempo.secondsAt(n.startTick) * 1000.0;
                for (int tick = n.startTick; tick < n.startTick + n.lengthTicks; tick += 5) {
                    const double local = tempo.secondsAt(tick) * 1000.0 - startMs;
                    pitd.emplace_back(tick, static_cast<int>(std::lround(effectiveBendCents(sorted, i, local, tempo, project.mode2))));
                }
            }
        }
        y << YAML::EndSeq;
        y << YAML::Key << "curves" << YAML::Value << YAML::BeginSeq;
        if (!pitd.empty()) {
            y << YAML::BeginMap << YAML::Key << "xs" << YAML::Value << YAML::Flow << YAML::BeginSeq;
            for (const auto& p : pitd) y << p.first;
            y << YAML::EndSeq << YAML::Key << "ys" << YAML::Value << YAML::Flow << YAML::BeginSeq;
            for (const auto& p : pitd) y << p.second;
            y << YAML::EndSeq << YAML::Key << "abbr" << YAML::Value << "pitd" << YAML::EndMap;
        }
        y << YAML::EndSeq << YAML::EndMap;
    }
    y << YAML::EndSeq;
    y << YAML::Key << "wave_parts" << YAML::Value << YAML::BeginSeq << YAML::EndSeq;
    y << YAML::EndMap;
    if (flags) report.notes.push_back("Resampler flags were left out; OpenUtau sets them per voicebank.");
    if (envelope) report.notes.push_back("Volume envelopes were left out.");
    report.notes.push_back("Mode2 curves, vibratos, velocity, intensity and modulation are kept as OpenUtau's own.");
    return std::string(y.c_str()) + "\n";
}

} // namespace utau::core::exportdetail

// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/formats/ProjectExport.hpp"

#include "core/formats/UstWriter.hpp"
#include "core/model/PitchCurve.hpp"
#include "core/model/TempoMap.hpp"
#include "core/tools/Showcase.hpp"

#include <yaml-cpp/yaml.h>
#include <zlib.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <map>
#include <random>
#include <set>
#include <sstream>

namespace utau::core {

namespace {

// ------------------------------------------------------------------ shared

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

bool isRestLyric(const std::string& lyric) {
    return lyric.empty() || lyric == "R" || lyric == "r";
}

std::vector<OutTrack> outTracks(const Project& project, int& breathsLeftOut) {
    std::vector<OutTrack> out;
    for (const Track& t : project.tracks) {
        OutTrack ot;
        ot.track = &t;
        ot.sorted = t.notes;
        std::stable_sort(ot.sorted.begin(), ot.sorted.end(), [](const Note& a, const Note& b) { return a.startTick < b.startTick; });
        for (size_t i = 0; i < ot.sorted.size(); ++i) {
            const Note& n = ot.sorted[i];
            if (isRestLyric(n.lyric)) continue;
            OutNote o;
            o.start = n.startTick;
            o.length = std::max(1, n.lengthTicks);
            o.key = std::clamp(n.noteNum, 0, 127);
            o.source = &ot.sorted[i];
            o.index = i;
            if (isContinuationLyric(n.lyric)) {
                o.lyric = "-";
            } else {
                o.lyric = showcaseLyric(n.lyric);
                if (o.lyric.empty()) { ++breathsLeftOut; continue; }
            }
            // Overlaps are not allowed in most formats: a note ends where the next one starts.
            if (!ot.notes.empty()) {
                OutNote& prev = ot.notes.back();
                if (prev.start + prev.length > o.start) prev.length = std::max(1, o.start - prev.start);
            }
            ot.notes.push_back(o);
        }
        out.push_back(std::move(ot));
    }
    return out;
}

struct PitchSample {
    int tick = 0;
    double cents = 0.0; ///< Relative to the note sounding at that tick
};

/// The pitch line as it is sung (curves, bends, vibrato), sampled every `step` ticks inside the
/// notes, relative to each note. Empty when it never leaves the notes.
std::vector<PitchSample> relativePitch(const OutTrack& t, const Project& project, int step) {
    const TempoMap tempo = tempoMapOf(project);
    std::vector<PitchSample> out;
    bool bent = false;
    for (const OutNote& n : t.notes) {
        PitchCursor cursor(t.sorted, n.index, tempo, project.mode2);
        for (int tick = n.start; tick < n.start + n.length; tick += step) {
            const double line = cursor.at(tempo.secondsAt(tick));
            const double cents = std::isfinite(line) ? (line - n.source->noteNum) * 100.0 : 0.0;
            bent = bent || std::abs(cents) >= 1.0;
            out.push_back({tick, cents});
        }
    }
    if (!bent) out.clear();
    return out;
}

/// Samples on a straight line between their neighbours are left out.
std::vector<PitchSample> thinned(const std::vector<PitchSample>& in, double toleranceCents = 0.5) {
    if (in.size() < 3) return in;
    std::vector<PitchSample> out{in.front()};
    for (size_t i = 1; i + 1 < in.size(); ++i) {
        const PitchSample& a = out.back();
        const PitchSample& b = in[i + 1];
        const double t = b.tick == a.tick ? 0.0 : static_cast<double>(in[i].tick - a.tick) / (b.tick - a.tick);
        if (std::abs(a.cents + (b.cents - a.cents) * t - in[i].cents) > toleranceCents || in[i + 1].tick - in[i].tick > 40) {
            out.push_back(in[i]);
        }
    }
    out.push_back(in.back());
    return out;
}

std::vector<TempoChange> allTempos(const Project& project) {
    std::vector<TempoChange> t{{0, project.tempo}};
    for (const auto& c : project.tempoChanges) {
        if (c.tick <= 0) t.front().bpm = c.bpm;
        else t.push_back(c);
    }
    return t;
}

int lastTick(const std::vector<OutTrack>& tracks) {
    int end = 0;
    for (const auto& t : tracks) {
        for (const auto& n : t.notes) end = std::max(end, n.start + n.length);
    }
    return end;
}

/// JSON string literal.
std::string js(const std::string& s) {
    std::string out = "\"";
    for (unsigned char c : s) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                char buf[8];
                std::snprintf(buf, sizeof buf, "\\u%04x", c);
                out += buf;
            } else {
                out += static_cast<char>(c);
            }
        }
    }
    return out + "\"";
}

std::string num(double v, int decimals = 3) {
    if (std::abs(v - std::round(v)) < 1e-9) return std::to_string(static_cast<long long>(std::llround(v)));
    std::ostringstream os;
    os.setf(std::ios::fixed);
    os.precision(decimals);
    os << v;
    std::string s = os.str();
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s;
}

std::string xmlEscape(const std::string& s) {
    std::string out;
    for (char c : s) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        default: out += c;
        }
    }
    return out;
}

std::string cdata(const std::string& s) {
    std::string safe = s;
    for (size_t p; (p = safe.find("]]>")) != std::string::npos;) safe.replace(p, 3, "]]");
    return "<![CDATA[" + safe + "]]>";
}

std::string uuid() {
    static std::mt19937_64 rng{std::random_device{}()};
    const uint64_t a = rng(), b = rng();
    char buf[40];
    std::snprintf(buf, sizeof buf, "%08x-%04x-4%03x-%04x-%012llx", static_cast<unsigned>(a >> 32), static_cast<unsigned>((a >> 16) & 0xffff),
                  static_cast<unsigned>(a & 0xfff), static_cast<unsigned>(0x8000 | ((b >> 48) & 0x3fff)),
                  static_cast<unsigned long long>(b & 0xffffffffffffULL));
    return buf;
}

/// UTAU's consonant velocity (0..200, 100 neutral, doubling per 100) as a 0..127 velocity (64 neutral).
int vocaloidVelocity(int utauVelocity) {
    return std::clamp(static_cast<int>(std::lround(64.0 * std::pow(2.0, (utauVelocity - 100) / 100.0))), 0, 127);
}

void noteCommonLosses(const std::vector<OutTrack>& tracks, ExportReport& report, bool keepsVibrato) {
    bool flags = false, envelope = false, intensity = false;
    for (const auto& t : tracks) {
        for (const auto& n : t.notes) {
            flags = flags || !n.source->flags.empty();
            envelope = envelope || !(n.source->envelope == Envelope{});
            intensity = intensity || n.source->intensity != 100 || !n.source->intensityCurve.empty();
        }
    }
    if (flags) report.notes.push_back("Resampler flags have no equivalent and were left out.");
    if (envelope) report.notes.push_back("Volume envelopes were left out.");
    if (intensity) report.notes.push_back("Intensity was left out.");
    if (!keepsVibrato) report.notes.push_back("Vibratos are written into the pitch curve.");
}

// ------------------------------------------------------------------ USTX (OpenUtau)

std::string curveShape(PitchCurveType t) {
    switch (t) {
    case PitchCurveType::R: return "o";
    case PitchCurveType::Linear: return "l";
    case PitchCurveType::J: return "i";
    case PitchCurveType::S: break;
    }
    return "io";
}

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

// ------------------------------------------------------------------ SVP (Synthesizer V)

constexpr double kBlicksPerTick = 705600000.0 / kTicksPerBeat;

std::string writeSvp(const Project& project, ExportReport& report) {
    int breaths = 0;
    const auto tracks = outTracks(project, breaths);
    std::ostringstream o;
    o << "{\"version\":113,\"time\":{\"meter\":[{\"index\":0,\"numerator\":4,\"denominator\":4}],\"tempo\":[";
    bool first = true;
    for (const auto& t : allTempos(project)) {
        o << (first ? "" : ",") << "{\"position\":" << num(t.tick * kBlicksPerTick, 0) << ",\"bpm\":" << num(t.bpm) << "}";
        first = false;
    }
    o << "]},\"library\":[],\"tracks\":[";
    bool bent = false;
    for (size_t ti = 0; ti < tracks.size(); ++ti) {
        const OutTrack& t = tracks[ti];
        const auto pitch = thinned(relativePitch(t, project, 5));
        bent = bent || !pitch.empty();
        const std::string id = uuid();
        const double db = t.track->volume <= 0.0 ? -60.0 : std::clamp(20.0 * std::log10(t.track->volume), -60.0, 12.0);
        o << (ti ? "," : "") << "{\"name\":" << js(t.track->name) << ",\"dispColor\":\"ff7db235\",\"dispOrder\":" << ti
          << ",\"renderEnabled\":true,\"mixer\":{\"gainDecibel\":" << num(db, 2) << ",\"pan\":" << num(t.track->pan, 3)
          << ",\"mute\":" << (t.track->muted ? "true" : "false") << ",\"solo\":" << (t.track->solo ? "true" : "false")
          << ",\"display\":true},\"mainGroup\":{\"name\":\"main\",\"uuid\":\"" << id << "\",\"parameters\":{\"pitchDelta\":{\"mode\":\"cubic\",\"points\":[";
        for (size_t k = 0; k < pitch.size(); ++k) {
            o << (k ? "," : "") << num(pitch[k].tick * kBlicksPerTick, 0) << "," << num(pitch[k].cents, 2);
        }
        o << "]},\"vibratoEnv\":{\"mode\":\"cubic\",\"points\":[]},\"loudness\":{\"mode\":\"cubic\",\"points\":[]},"
             "\"tension\":{\"mode\":\"cubic\",\"points\":[]},\"breathiness\":{\"mode\":\"cubic\",\"points\":[]},"
             "\"voicing\":{\"mode\":\"cubic\",\"points\":[]},\"gender\":{\"mode\":\"cubic\",\"points\":[]}},\"notes\":[";
        for (size_t k = 0; k < t.notes.size(); ++k) {
            const OutNote& n = t.notes[k];
            // The pitch is the curve above: SynthV's own vibrato is switched off (dF0Vbr 0).
            o << (k ? "," : "") << "{\"onset\":" << num(n.start * kBlicksPerTick, 0) << ",\"duration\":" << num(n.length * kBlicksPerTick, 0)
              << ",\"lyrics\":" << js(n.lyric) << ",\"phonemes\":\"\",\"pitch\":" << n.key
              << ",\"detune\":0,\"attributes\":{" << (pitch.empty() ? "" : "\"dF0Vbr\":0") << "}}";
        }
        o << "]},\"mainRef\":{\"groupID\":\"" << id << "\",\"blickOffset\":0,\"pitchOffset\":0,\"isInstrumental\":false,"
             "\"database\":{\"name\":\"\",\"language\":\"\",\"phoneset\":\"\"},\"audio\":{\"filename\":\"\",\"duration\":0},"
             "\"dictionary\":\"\",\"voice\":{}},\"groups\":[]}";
    }
    o << "],\"renderConfig\":{\"destination\":\"./\",\"filename\":" << js(project.name)
      << ",\"numChannels\":1,\"aspirationFormat\":\"noAspiration\",\"bitDepth\":16,\"sampleRate\":44100,\"exportMixDown\":true}}";
    noteCommonLosses(tracks, report, false);
    if (bent) report.notes.push_back("The pitch line is written as Synthesizer V's pitch deviation; its automatic vibrato is turned off on those notes.");
    if (breaths > 0) report.notes.push_back("Breath notes were left out.");
    return o.str();
}

// ------------------------------------------------------------------ VOCALOID pitch (PIT / PBS)

struct VocaloidPitch {
    std::vector<std::pair<int, int>> pit; ///< (tick, -8191..8191)
    std::vector<std::pair<int, int>> pbs; ///< (tick, semitones)
};

/// The relative pitch as PIT with the smallest sensitivity that holds it, per phrase.
VocaloidPitch vocaloidPitch(const std::vector<PitchSample>& samples) {
    VocaloidPitch out;
    size_t a = 0;
    int currentPbs = 2;
    while (a < samples.size()) {
        size_t b = a + 1;
        while (b < samples.size() && samples[b].tick - samples[b - 1].tick < kTicksPerBeat) ++b;
        double peak = 0.0;
        for (size_t i = a; i < b; ++i) peak = std::max(peak, std::abs(samples[i].cents) / 100.0);
        const int pbs = std::clamp(static_cast<int>(std::ceil(peak)), 2, 24);
        if (pbs != currentPbs) {
            out.pbs.emplace_back(samples[a].tick, pbs);
            currentPbs = pbs;
        }
        int last = INT32_MIN;
        for (size_t i = a; i < b; ++i) {
            const int v = std::clamp(static_cast<int>(std::lround(samples[i].cents / 100.0 * 8191.0 / pbs)), -8191, 8191);
            if (v != last) out.pit.emplace_back(samples[i].tick, v);
            last = v;
        }
        // Back to rest at the end of the phrase, for the notes after it.
        out.pit.emplace_back(samples[b - 1].tick + 5, 0);
        a = b;
    }
    return out;
}

// ------------------------------------------------------------------ VSQX (VOCALOID4)

std::string writeVsqx(const Project& project, ExportReport& report) {
    int breaths = 0;
    const auto tracks = outTracks(project, breaths);
    constexpr int kPreMeasure = 1;
    const int prefix = kTicksPerBeat * 4 * kPreMeasure;
    std::ostringstream o;
    o << "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"no\"?>\n"
         "<vsq4 xmlns=\"http://www.yamaha.co.jp/vocaloid/schema/vsq4/\" xmlns:xsi=\"http://www.w3.org/2001/XMLSchema-instance\" "
         "xsi:schemaLocation=\"http://www.yamaha.co.jp/vocaloid/schema/vsq4/ vsq4.xsd\">\n"
      << "  <vender>" << cdata("Yamaha corporation") << "</vender>\n  <version>" << cdata("4.0.0.3") << "</version>\n"
      << "  <vVoiceTable>\n    <vVoice>\n      <bs>0</bs>\n      <pc>0</pc>\n      <id>" << cdata("BCXDC6CZLSZHZCB4") << "</id>\n      <name>"
      << cdata("VY2V3") << "</name>\n      <vPrm>\n        <bre>0</bre>\n        <bri>0</bri>\n        <cle>0</cle>\n        <gen>0</gen>\n"
         "        <ope>0</ope>\n      </vPrm>\n    </vVoice>\n  </vVoiceTable>\n";
    o << "  <mixer>\n    <masterUnit>\n      <oDev>0</oDev>\n      <rLvl>0</rLvl>\n      <vol>0</vol>\n    </masterUnit>\n";
    for (size_t ti = 0; ti < tracks.size(); ++ti) {
        const Track& t = *tracks[ti].track;
        const int vol = t.volume <= 0.0 ? -898 : std::clamp(static_cast<int>(std::lround(200.0 * std::log10(t.volume))), -898, 60);
        o << "    <vsUnit>\n      <tNo>" << ti << "</tNo>\n      <iGin>0</iGin>\n      <sLvl>-898</sLvl>\n      <sEnable>0</sEnable>\n"
          << "      <m>" << (t.muted ? 1 : 0) << "</m>\n      <s>" << (t.solo ? 1 : 0) << "</s>\n      <pan>"
          << std::clamp(static_cast<int>(std::lround(64 + t.pan * 64)), 0, 128) << "</pan>\n      <vol>" << vol << "</vol>\n    </vsUnit>\n";
    }
    o << "    <monoUnit>\n      <iGin>0</iGin>\n      <sLvl>-898</sLvl>\n      <sEnable>0</sEnable>\n      <m>0</m>\n      <s>0</s>\n"
         "      <pan>64</pan>\n      <vol>0</vol>\n    </monoUnit>\n    <stUnit>\n      <iGin>0</iGin>\n      <m>0</m>\n      <s>0</s>\n"
         "      <vol>-129</vol>\n    </stUnit>\n  </mixer>\n";
    o << "  <masterTrack>\n    <seqName>" << cdata(project.name) << "</seqName>\n    <comment>" << cdata("") << "</comment>\n"
      << "    <resolution>" << kTicksPerBeat << "</resolution>\n    <preMeasure>" << kPreMeasure << "</preMeasure>\n"
      << "    <timeSig>\n      <m>0</m>\n      <nu>4</nu>\n      <de>4</de>\n    </timeSig>\n";
    for (const auto& t : allTempos(project)) {
        o << "    <tempo>\n      <t>" << (t.tick == 0 ? 0 : t.tick + prefix) << "</t>\n      <v>" << static_cast<int>(std::lround(t.bpm * 100))
          << "</v>\n    </tempo>\n";
    }
    o << "  </masterTrack>\n";
    bool bent = false;
    for (size_t ti = 0; ti < tracks.size(); ++ti) {
        const OutTrack& t = tracks[ti];
        o << "  <vsTrack>\n    <tNo>" << ti << "</tNo>\n    <name>" << cdata(t.track->name) << "</name>\n    <comment>" << cdata("")
          << "</comment>\n";
        if (!t.notes.empty()) {
            const int end = t.notes.back().start + t.notes.back().length;
            o << "    <vsPart>\n      <t>" << prefix << "</t>\n      <playTime>" << end << "</playTime>\n      <name>" << cdata(t.track->name)
              << "</name>\n      <comment>" << cdata("") << "</comment>\n      <sPlug>\n        <id>" << cdata("ACA9C502-A04B-42b5-B2EB-5CEA36D16FCE")
              << "</id>\n        <name>" << cdata("VOCALOID2 Compatible Style") << "</name>\n        <version>" << cdata("3.0.0.1")
              << "</version>\n      </sPlug>\n      <pStyle>\n        <v id=\"accent\">50</v>\n        <v id=\"bendDep\">8</v>\n"
                 "        <v id=\"bendLen\">0</v>\n        <v id=\"decay\">50</v>\n        <v id=\"fallPort\">0</v>\n"
                 "        <v id=\"opening\">127</v>\n        <v id=\"risePort\">0</v>\n      </pStyle>\n      <singer>\n        <t>0</t>\n"
                 "        <bs>0</bs>\n        <pc>0</pc>\n      </singer>\n";
            const auto pitch = vocaloidPitch(thinned(relativePitch(t, project, 5)));
            bent = bent || !pitch.pit.empty();
            // Controller events in time order: the sensitivity before the pitch at the same tick.
            std::vector<std::tuple<int, int, char>> cc;
            for (const auto& [tick, v] : pitch.pbs) cc.emplace_back(tick, 0, 'S');
            for (const auto& [tick, v] : pitch.pit) cc.emplace_back(tick, 1, 'P');
            std::stable_sort(cc.begin(), cc.end());
            size_t ip = 0, is = 0;
            for (const auto& [tick, order, id] : cc) {
                const int v = id == 'S' ? pitch.pbs[is++].second : pitch.pit[ip++].second;
                o << "      <cc>\n        <t>" << tick << "</t>\n        <v id=\"" << id << "\">" << v << "</v>\n      </cc>\n";
            }
            for (const OutNote& n : t.notes) {
                o << "      <note>\n        <t>" << n.start << "</t>\n        <dur>" << n.length << "</dur>\n        <n>" << n.key
                  << "</n>\n        <v>" << vocaloidVelocity(n.source->velocity) << "</v>\n        <y>" << cdata(n.lyric) << "</y>\n        <p>"
                  << cdata(n.lyric == "-" ? "-" : "a") << "</p>\n        <nStyle>\n          <v id=\"accent\">50</v>\n"
                     "          <v id=\"bendDep\">0</v>\n          <v id=\"bendLen\">0</v>\n          <v id=\"decay\">50</v>\n"
                     "          <v id=\"fallPort\">0</v>\n          <v id=\"opening\">127</v>\n          <v id=\"risePort\">0</v>\n"
                     "          <v id=\"vibLen\">0</v>\n          <v id=\"vibType\">0</v>\n        </nStyle>\n      </note>\n";
            }
            o << "      <plane>0</plane>\n    </vsPart>\n";
        }
        o << "  </vsTrack>\n";
    }
    o << "  <monoTrack>\n  </monoTrack>\n  <stTrack>\n  </stTrack>\n  <aux>\n    <id>" << cdata("AUX_VST_HOST_CHUNK_INFO") << "</id>\n"
      << "    <content>" << cdata("VlNDSwAAAAADAAAAAQAAAA==") << "</content>\n  </aux>\n</vsq4>\n";
    noteCommonLosses(tracks, report, false);
    if (bent) report.notes.push_back("The pitch line is written as PIT and PBS, with VOCALOID's own bends and vibratos turned off.");
    report.notes.push_back("VOCALOID finds the phonemes from the lyrics when the file is opened; choose the singer there.");
    if (breaths > 0) report.notes.push_back("Breath notes were left out.");
    return o.str();
}

// ------------------------------------------------------------------ VPR (VOCALOID5 and later)

std::string writeVprJson(const Project& project, ExportReport& report) {
    int breaths = 0;
    const auto tracks = outTracks(project, breaths);
    const int end = std::max(lastTick(tracks), kTicksPerBeat * 4);
    std::ostringstream o;
    o << "{\"version\":{\"major\":5,\"minor\":0,\"revision\":0},\"vender\":\"Yamaha Corporation\",\"title\":" << js(project.name)
      << ",\"masterTrack\":{\"samplingRate\":44100,\"loop\":{\"isEnabled\":false,\"begin\":0,\"end\":" << end
      << "},\"tempo\":{\"isFolded\":false,\"height\":0,\"global\":{\"isEnabled\":false,\"value\":" << static_cast<int>(std::lround(project.tempo * 100))
      << "},\"events\":[";
    bool first = true;
    for (const auto& t : allTempos(project)) {
        o << (first ? "" : ",") << "{\"pos\":" << t.tick << ",\"value\":" << static_cast<int>(std::lround(t.bpm * 100)) << "}";
        first = false;
    }
    o << "]},\"timeSig\":{\"isFolded\":false,\"events\":[{\"bar\":0,\"numer\":4,\"denom\":4}]},\"volume\":{\"isFolded\":false,\"height\":0,"
         "\"events\":[{\"pos\":0,\"value\":0}]}},\"voices\":[{\"compID\":\"BCXDC6CZLSZHZCB4\",\"name\":\"VY2V3\"}],\"tracks\":[";
    bool bent = false;
    for (size_t ti = 0; ti < tracks.size(); ++ti) {
        const OutTrack& t = tracks[ti];
        const int vol = t.track->volume <= 0.0 ? -898 : std::clamp(static_cast<int>(std::lround(200.0 * std::log10(t.track->volume))), -898, 60);
        o << (ti ? "," : "") << "{\"type\":0,\"name\":" << js(t.track->name) << ",\"color\":" << ti % 10 << ",\"busNo\":" << ti
          << ",\"isFolded\":false,\"height\":0,\"volume\":{\"isFolded\":true,\"height\":40,\"events\":[{\"pos\":0,\"value\":" << vol
          << "}]},\"panpot\":{\"isFolded\":true,\"height\":40,\"events\":[{\"pos\":0,\"value\":"
          << std::clamp(static_cast<int>(std::lround(t.track->pan * 64)), -64, 64) << "}]},\"isMuted\":" << (t.track->muted ? "true" : "false")
          << ",\"isSoloMode\":" << (t.track->solo ? "true" : "false") << ",\"parts\":[";
        if (!t.notes.empty()) {
            const int partEnd = t.notes.back().start + t.notes.back().length;
            o << "{\"pos\":0,\"duration\":" << partEnd << ",\"styleName\":\"No Effect\",\"voice\":{\"compID\":\"BCXDC6CZLSZHZCB4\",\"langID\":0},"
                 "\"midiEffects\":[],\"notes\":[";
            for (size_t k = 0; k < t.notes.size(); ++k) {
                const OutNote& n = t.notes[k];
                o << (k ? "," : "") << "{\"lyric\":" << js(n.lyric) << ",\"phoneme\":" << js(n.lyric == "-" ? "-" : "a")
                  << ",\"isProtected\":false,\"pos\":" << n.start << ",\"duration\":" << n.length << ",\"number\":" << n.key
                  << ",\"velocity\":" << vocaloidVelocity(n.source->velocity)
                  << ",\"exp\":{\"opening\":127},\"singingSkill\":{\"duration\":158,\"weight\":{\"pre\":64,\"post\":64}},"
                     "\"vibrato\":{\"type\":0,\"duration\":0}}";
            }
            o << "]";
            const auto pitch = vocaloidPitch(thinned(relativePitch(t, project, 5)));
            if (!pitch.pit.empty()) {
                bent = true;
                o << ",\"controllers\":[{\"name\":\"pitchBendSens\",\"events\":[{\"pos\":0,\"value\":2}";
                for (const auto& [tick, v] : pitch.pbs) o << ",{\"pos\":" << tick << ",\"value\":" << v << "}";
                o << "]},{\"name\":\"pitchBend\",\"events\":[";
                for (size_t k = 0; k < pitch.pit.size(); ++k) o << (k ? "," : "") << "{\"pos\":" << pitch.pit[k].first << ",\"value\":" << pitch.pit[k].second << "}";
                o << "]}]";
            }
            o << "}";
        }
        o << "]}";
    }
    o << "]}";
    noteCommonLosses(tracks, report, false);
    if (bent) report.notes.push_back("The pitch line is written as Pitch Bend and its sensitivity, with VOCALOID's own vibratos turned off.");
    report.notes.push_back("VOCALOID finds the phonemes from the lyrics when the file is opened; choose the singer there.");
    if (breaths > 0) report.notes.push_back("Breath notes were left out.");
    return o.str();
}

/// A zip with one stored file.
std::string zipOne(const std::string& name, const std::string& data) {
    const uint32_t crc = static_cast<uint32_t>(crc32(0L, reinterpret_cast<const Bytef*>(data.data()), static_cast<uInt>(data.size())));
    std::string out;
    const auto u16 = [&](uint16_t v) { out += static_cast<char>(v & 0xff); out += static_cast<char>(v >> 8); };
    const auto u32 = [&](uint32_t v) { u16(static_cast<uint16_t>(v & 0xffff)); u16(static_cast<uint16_t>(v >> 16)); };
    const uint32_t size = static_cast<uint32_t>(data.size());
    // Local header.
    u32(0x04034b50); u16(20); u16(0x0800); u16(0); u16(0); u16(0x21); u32(crc); u32(size); u32(size);
    u16(static_cast<uint16_t>(name.size())); u16(0);
    out += name;
    out += data;
    const uint32_t central = static_cast<uint32_t>(out.size());
    u32(0x02014b50); u16(20); u16(20); u16(0x0800); u16(0); u16(0); u16(0x21); u32(crc); u32(size); u32(size);
    u16(static_cast<uint16_t>(name.size())); u16(0); u16(0); u16(0); u16(0); u32(0); u32(0);
    out += name;
    const uint32_t centralSize = static_cast<uint32_t>(out.size()) - central;
    u32(0x06054b50); u16(0); u16(0); u16(1); u16(1); u32(centralSize); u32(central); u16(0);
    return out;
}

// ------------------------------------------------------------------ UFData and TuneLab

/// The sung line (curves, bends, vibrato) in absolute semitones every `step` ticks inside the notes,
/// one run per stretch of notes that touch.
std::vector<std::vector<std::pair<int, double>>> absoluteRuns(const OutTrack& t, const Project& project, int step) {
    const TempoMap tempo = tempoMapOf(project);
    std::vector<std::vector<std::pair<int, double>>> runs;
    int lastEnd = -1;
    for (const OutNote& n : t.notes) {
        if (runs.empty() || n.start > lastEnd) runs.emplace_back();
        PitchCursor cursor(t.sorted, n.index, tempo, project.mode2);
        for (int tick = n.start; tick < n.start + n.length; tick += step) {
            const double line = cursor.at(tempo.secondsAt(tick));
            runs.back().emplace_back(tick, std::isfinite(line) ? line : static_cast<double>(n.key));
        }
        lastEnd = n.start + n.length;
    }
    std::erase_if(runs, [](const auto& r) { return r.empty(); });
    return runs;
}

/// UtaFormatix Data (github.com/sdercolin/utaformatix-data): 480 ticks per quarter, MIDI keys, the pitch
/// as the points where it changes (a value holds until the next one; null: back to the notes).
std::string writeUfData(const Project& project, ExportReport& report) {
    int breaths = 0;
    const auto tracks = outTracks(project, breaths);
    std::ostringstream o;
    o << "{\n  \"formatVersion\": 1,\n  \"project\": {\n    \"name\": " << js(project.name) << ",\n    \"tracks\": [";
    bool firstTrack = true;
    for (const OutTrack& t : tracks) {
        if (t.notes.empty()) continue;
        o << (firstTrack ? "" : ",") << "\n      {\n        \"name\": " << js(t.track->name) << ",\n        \"notes\": [";
        firstTrack = false;
        for (size_t i = 0; i < t.notes.size(); ++i) {
            const OutNote& n = t.notes[i];
            o << (i ? "," : "") << "\n          {\"key\": " << n.key << ", \"tickOn\": " << n.start << ", \"tickOff\": " << n.start + n.length
              << ", \"lyric\": " << js(n.lyric) << ", \"phoneme\": null}";
        }
        o << "\n        ],\n        \"pitch\": ";
        if (relativePitch(t, project, 10).empty()) {
            o << "null";
        } else {
            std::vector<std::string> ticks, values;
            for (const auto& run : absoluteRuns(t, project, 5)) {
                std::string last;
                for (const auto& [tick, semis] : run) {
                    const std::string v = num(std::round(semis * 1000.0) / 1000.0, 3);
                    if (v == last) continue;
                    ticks.push_back(std::to_string(tick));
                    values.push_back(v);
                    last = v;
                }
                ticks.push_back(std::to_string(run.back().first + 5)); // after the run: the notes' own pitch
                values.push_back("null");
            }
            o << "{\"ticks\": [";
            for (size_t i = 0; i < ticks.size(); ++i) o << (i ? ", " : "") << ticks[i];
            o << "], \"values\": [";
            for (size_t i = 0; i < values.size(); ++i) o << (i ? ", " : "") << values[i];
            o << "], \"isAbsolute\": true}";
        }
        o << "\n      }";
    }
    o << "\n    ],\n    \"timeSignatures\": [{\"measurePosition\": 0, \"numerator\": 4, \"denominator\": 4}],\n    \"tempos\": [";
    const auto tempos = allTempos(project);
    for (size_t i = 0; i < tempos.size(); ++i) {
        o << (i ? ", " : "") << "{\"tickPosition\": " << tempos[i].tick << ", \"bpm\": " << num(tempos[i].bpm, 3) << "}";
    }
    o << "],\n    \"measurePrefix\": 0\n  }\n}\n";
    noteCommonLosses(tracks, report, true);
    if (breaths > 0) report.notes.push_back("Breath notes were left out.");
    return o.str();
}

/// TuneLab (.tlp, JSON) as UtaFormatix writes it: 480 ticks per quarter, one MIDI part per layer, the pitch
/// as runs of [tick, semitones, tick, semitones...].
std::string writeTlp(const Project& project, ExportReport& report) {
    int breaths = 0;
    const auto tracks = outTracks(project, breaths);
    std::ostringstream o;
    o << "{\n  \"version\": 0,\n  \"tempos\": [";
    const auto tempos = allTempos(project);
    for (size_t i = 0; i < tempos.size(); ++i) {
        o << (i ? ", " : "") << "{\"pos\": " << tempos[i].tick << ", \"bpm\": " << num(tempos[i].bpm, 3) << "}";
    }
    o << "],\n  \"timeSignatures\": [{\"barIndex\": 0, \"numerator\": 4, \"denominator\": 4}],\n  \"tracks\": [";
    bool firstTrack = true;
    for (const OutTrack& t : tracks) {
        if (t.notes.empty()) continue;
        const int end = t.notes.back().start + t.notes.back().length;
        o << (firstTrack ? "" : ",") << "\n    {\n      \"name\": " << js(t.track->name) << ",\n      \"gain\": 0,\n      \"pan\": 0,\n"
          << "      \"mute\": " << (t.track->muted ? "true" : "false") << ",\n      \"solo\": " << (t.track->solo ? "true" : "false")
          << ",\n      \"color\": \"#73B5E5\",\n      \"asRefer\": false,\n      \"parts\": [\n        {\n          \"name\": \"Part_1\",\n"
          << "          \"pos\": 0,\n          \"dur\": " << end + kTicksPerBeat * 4 << ",\n          \"type\": \"midi\",\n          \"gain\": 0,\n"
          << "          \"notes\": [";
        firstTrack = false;
        for (size_t i = 0; i < t.notes.size(); ++i) {
            const OutNote& n = t.notes[i];
            o << (i ? "," : "") << "\n            {\"pos\": " << n.start << ", \"dur\": " << n.length << ", \"pitch\": " << n.key
              << ", \"lyric\": " << js(n.lyric) << ", \"pronunciation\": \"\", \"phonemes\": []}";
        }
        o << "\n          ],\n          \"pitch\": [";
        if (!relativePitch(t, project, 10).empty()) {
            bool firstRun = true;
            for (const auto& run : absoluteRuns(t, project, 5)) {
                o << (firstRun ? "" : ",") << "\n            [";
                firstRun = false;
                for (size_t i = 0; i < run.size(); ++i) o << (i ? ", " : "") << run[i].first << ", " << num(run[i].second, 3);
                o << "]";
            }
            o << "\n          ";
        }
        o << "],\n          \"vibratos\": []\n        }\n      ]\n    }";
    }
    o << "\n  ]\n}\n";
    noteCommonLosses(tracks, report, true);
    report.notes.push_back("Volume and pan stay at TuneLab's defaults.");
    if (breaths > 0) report.notes.push_back("Breath notes were left out.");
    return o.str();
}

// ------------------------------------------------------------------ DiffSinger and DiffScope

/// A key as DiffSinger names it: "C4", "C#4".
std::string dsNoteName(int key) {
    static const char* kNames[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    return std::string(kNames[((key % 12) + 12) % 12]) + std::to_string(key / 12 - 1);
}

/// DiffSinger script (.ds, JSON), as the samples of github.com/openvpi/DiffSinger: one segment per phrase,
/// placed by its offset in seconds, with the notes (rests between them, slurs for held notes), one word of
/// text per note that is not a slur, and the f0 in Hz every 5 ms. There is no dictionary here, so each
/// word is its own single phoneme.
std::string writeDs(const Project& project, ExportReport& report) {
    int breaths = 0;
    const auto tracks = outTracks(project, breaths);
    const TempoMap tempo = tempoMapOf(project);
    const OutTrack* voice = nullptr;
    int voices = 0;
    for (const OutTrack& t : tracks) {
        if (t.notes.empty()) continue;
        ++voices;
        if (!voice) voice = &t;
    }
    std::ostringstream o;
    o << "[";
    if (voice) {
        const auto sec = [&](int tick) { return tempo.secondsAt(tick); };
        const auto hz = [](double key) { return 440.0 * std::pow(2.0, (key - 69.0) / 12.0); };
        // Phrases: a silence of 0.3 s or more ends one.
        std::vector<std::pair<size_t, size_t>> phrases;
        for (size_t i = 0; i < voice->notes.size(); ++i) {
            const OutNote& n = voice->notes[i];
            const bool starts = i == 0 || (n.lyric != "-" &&
                                           sec(n.start) - sec(voice->notes[i - 1].start + voice->notes[i - 1].length) >= 0.3);
            if (starts) phrases.emplace_back(i, i + 1);
            else phrases.back().second = i + 1;
        }
        double prevEnd = 0.0;
        for (size_t p = 0; p < phrases.size(); ++p) {
            const auto [first, last] = phrases[p];
            const double begin = sec(voice->notes[first].start);
            const double lead = std::min(0.5, std::max(0.0, begin - prevEnd)); // a rest before the first note, for its consonant
            const double offset = begin - lead;
            std::vector<std::string> text, seq, dur, slur, phSeq, phDur, phNum;
            const auto rest = [&](double d) {
                text.push_back("SP"); seq.push_back("rest"); dur.push_back(num(d, 3)); slur.push_back("0");
                phSeq.push_back("SP"); phDur.push_back(num(d, 3)); phNum.push_back("1");
            };
            if (lead > 0.0005) rest(lead);
            double cursor = begin;
            for (size_t i = first; i < last; ++i) {
                const OutNote& n = voice->notes[i];
                const double s = sec(n.start), e = sec(n.start + n.length);
                if (s - cursor > 0.0005) rest(s - cursor);
                const bool held = n.lyric == "-" && i > first;
                seq.push_back(dsNoteName(n.key));
                dur.push_back(num(e - s, 3));
                slur.push_back(held ? "1" : "0");
                if (held) {
                    // The word goes on: its phoneme lasts through this note too.
                    phDur.back() = num(std::strtod(phDur.back().c_str(), nullptr) + (e - s), 3);
                } else {
                    const std::string word = n.lyric == "-" ? std::string("a") : n.lyric;
                    text.push_back(word); phSeq.push_back(word); phDur.push_back(num(e - s, 3)); phNum.push_back("1");
                }
                cursor = e;
            }
            // The f0 every 5 ms from the offset: the sung line inside the notes, the nearest note's key between them.
            std::vector<std::string> f0;
            size_t at = first;
            for (double t = offset; t < cursor; t += 0.005) {
                while (at + 1 < last && sec(voice->notes[at].start + voice->notes[at].length) <= t) ++at;
                const OutNote& n = voice->notes[at];
                double key = n.key;
                if (t >= sec(n.start) && t < sec(n.start + n.length)) {
                    PitchCursor pc(voice->sorted, n.index, tempo, project.mode2);
                    const double line = pc.at(t);
                    if (std::isfinite(line)) key = line;
                }
                f0.push_back(num(std::round(hz(key) * 10.0) / 10.0, 1));
            }
            const auto join = [](const std::vector<std::string>& v) {
                std::string s;
                for (size_t i = 0; i < v.size(); ++i) s += (i ? " " : "") + v[i];
                return s;
            };
            o << (p ? "," : "") << "\n  {\n    \"offset\": " << num(offset, 3) << ",\n    \"text\": " << js(join(text))
              << ",\n    \"ph_seq\": " << js(join(phSeq)) << ",\n    \"ph_dur\": " << js(join(phDur)) << ",\n    \"ph_num\": " << js(join(phNum))
              << ",\n    \"note_seq\": " << js(join(seq)) << ",\n    \"note_dur\": " << js(join(dur)) << ",\n    \"note_slur\": " << js(join(slur))
              << ",\n    \"f0_seq\": " << js(join(f0)) << ",\n    \"f0_timestep\": \"0.005\"\n  }";
            prevEnd = cursor;
        }
    }
    o << "\n]\n";
    noteCommonLosses(tracks, report, true);
    report.notes.push_back("Each word is its own phoneme: run the script through the voicebank's dictionary (in OpenUtau or DiffScope) before rendering.");
    if (voices > 1) report.notes.push_back("A DiffSinger script holds one voice: only the first layer with notes was written.");
    report.notes.push_back("Volume, pan and the tempo are not kept: the script is in seconds.");
    if (breaths > 0) report.notes.push_back("Breath notes were left out.");
    return o.str();
}

/// DiffScope project (.dspx 1.0.0, dspx.diffscope.org), uncompressed: 480 ticks per quarter, one track
/// with one singing clip per layer, the gain in dB as the reference library (opendspx) writes it.
std::string writeDspx(const Project& project, ExportReport& report) {
    int breaths = 0;
    const auto tracks = outTracks(project, breaths);
    std::ostringstream o;
    o << "{\n  \"$schema\": \"https://dspx.diffscope.org/schema/1.0.0/dspx.schema.json\",\n  \"version\": \"1.0.0\",\n  \"content\": {\n"
      << "    \"global\": {\"author\": \"\", \"centShift\": 0, \"editorId\": \"utau-floss\", \"editorName\": \"UTAU FLOSS\", \"name\": "
      << js(project.name) << "},\n    \"master\": {\"control\": {\"gain\": 0, \"mute\": false, \"pan\": 0}},\n"
      << "    \"timeline\": {\n      \"labels\": [],\n      \"tempos\": [";
    const auto tempos = allTempos(project);
    for (size_t i = 0; i < tempos.size(); ++i) {
        o << (i ? ", " : "") << "{\"pos\": " << tempos[i].tick << ", \"value\": " << num(std::clamp(tempos[i].bpm, 10.0, 1000.0), 3) << "}";
    }
    o << "],\n      \"timeSignatures\": [{\"index\": 0, \"numerator\": 4, \"denominator\": 4}]\n    },\n    \"tracks\": [";
    bool firstTrack = true;
    bool bent = false;
    for (const OutTrack& t : tracks) {
        if (t.notes.empty()) continue;
        bent = bent || !relativePitch(t, project, 10).empty();
        const double gain = t.track->volume > 0.0 ? std::max(-96.0, 20.0 * std::log10(t.track->volume)) : -96.0;
        const int end = t.notes.back().start + t.notes.back().length;
        o << (firstTrack ? "" : ",") << "\n      {\n        \"name\": " << js(t.track->name) << ",\n        \"control\": {\"gain\": "
          << num(gain, 2) << ", \"pan\": " << num(std::clamp(t.track->pan, -1.0, 1.0), 3) << ", \"mute\": " << (t.track->muted ? "true" : "false")
          << ", \"solo\": " << (t.track->solo ? "true" : "false") << "},\n        \"clips\": [\n          {\n            \"type\": \"singing\",\n"
          << "            \"name\": " << js(t.track->name) << ",\n            \"control\": {\"gain\": 0, \"mute\": false, \"pan\": 0},\n"
          << "            \"time\": {\"pos\": 0, \"length\": 0, \"clipStart\": 0, \"clipLen\": " << end + kTicksPerBeat * 4 << "},\n"
          << "            \"notes\": [";
        firstTrack = false;
        for (size_t i = 0; i < t.notes.size(); ++i) {
            const OutNote& n = t.notes[i];
            o << (i ? "," : "") << "\n              {\"pos\": " << n.start << ", \"length\": " << n.length << ", \"keyNum\": " << n.key
              << ", \"centShift\": 0, \"language\": \"\", \"lyric\": " << js(n.lyric)
              << ", \"pronunciation\": {\"original\": \"\", \"edited\": \"\"}, \"phonemes\": {\"original\": [], \"edited\": []}, "
              << "\"vibrato\": {\"start\": 0, \"end\": 1, \"amp\": 0, \"freq\": 0, \"phase\": 0, \"offset\": 0, \"points\": {\"amp\": [], \"freq\": []}}, "
              << "\"workspace\": {}}";
        }
        o << "\n            ],\n            \"params\": {},\n            \"sources\": null,\n            \"workspace\": {}\n          }\n        ],\n"
          << "        \"workspace\": {}\n      }";
    }
    o << "\n    ],\n    \"workspace\": {}\n  }\n}\n";
    noteCommonLosses(tracks, report, true);
    if (bent) report.notes.push_back("The pitch line is not written: DiffScope makes its own from the notes.");
    report.notes.push_back("No singer is chosen: pick one in DiffScope.");
    if (breaths > 0) report.notes.push_back("Breath notes were left out.");
    return o.str();
}

// ------------------------------------------------------------------ CCS (CeVIO)

/// CeVIO's LogF0: the natural log of the frequency in Hz, in frames of 5 ms counted from the start of
/// its timeline (the measure before the song included). A Data element holds one value for Repeat
/// frames (1 when left out) from Index (the end of the one before when left out); Length is the end of
/// the last one plus 500. As UtaFormatix reads and writes it. Empty when the line never leaves the notes.
std::string ccsLogF0(const OutTrack& t, const Project& project, double prefixSec) {
    if (relativePitch(t, project, 10).empty()) return {};
    const TempoMap tempo = tempoMapOf(project);
    constexpr double kFrame = 0.005;
    struct Run { long long index = 0, repeat = 1; double value = 0.0; };
    std::vector<Run> runs;
    for (const OutNote& n : t.notes) {
        PitchCursor cursor(t.sorted, n.index, tempo, project.mode2);
        const double from = tempo.secondsAt(n.start), to = tempo.secondsAt(n.start + n.length);
        for (long long frame = static_cast<long long>(std::ceil((from + prefixSec) / kFrame));
             frame * kFrame - prefixSec < to; ++frame) {
            const double line = cursor.at(frame * kFrame - prefixSec);
            if (!std::isfinite(line)) continue;
            const double hz = 440.0 * std::pow(2.0, (line - 69.0) / 12.0);
            const double value = std::round(std::log(hz) * 1e6) / 1e6;
            if (!runs.empty() && runs.back().index + runs.back().repeat == frame && runs.back().value == value) {
                ++runs.back().repeat;
            } else if (!runs.empty() && runs.back().index + runs.back().repeat > frame) {
                continue; // two notes on one frame: the first keeps it
            } else {
                runs.push_back({frame, 1, value});
            }
        }
    }
    if (runs.empty()) return {};
    std::ostringstream o;
    o << "            <Parameter>\n              <LogF0 Length=\"" << runs.back().index + runs.back().repeat + 500 << "\">\n";
    long long next = -1;
    for (const Run& r : runs) {
        o << "                <Data";
        if (r.index != next) o << " Index=\"" << r.index << "\"";
        if (r.repeat != 1) o << " Repeat=\"" << r.repeat << "\"";
        o << ">" << num(r.value, 6) << "</Data>\n";
        next = r.index + r.repeat;
    }
    o << "              </LogF0>\n            </Parameter>\n";
    return o.str();
}

std::string writeCcs(const Project& project, ExportReport& report) {
    int breaths = 0;
    const auto tracks = outTracks(project, breaths);
    constexpr int kClock = 2;               // 960 per quarter
    const int prefix = kTicksPerBeat * 4 * kClock; // one measure before the song
    std::ostringstream o;
    o << "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<Scenario Code=\"7251BC4B6168E7B2992FA620BD3E1E77\">\n"
         "  <Generation>\n    <Author Version=\"3.2.21.2\" />\n    <TTS Version=\"3.1.0\">\n      <Dictionary Version=\"1.4.0\" />\n"
         "      <SoundSources />\n    </TTS>\n    <SVSS Version=\"3.0.5\">\n      <Dictionary Version=\"1.0.0\" />\n"
         "      <SoundSources />\n    </SVSS>\n  </Generation>\n  <Sequence Id=\"\">\n    <Scene Id=\"\">\n      <Units>\n";
    std::vector<std::string> groups;
    // The measure before the song, at the first tempo.
    const double prefixSec = 4.0 * 60.0 / TempoMap::clampBpm(allTempos(project).front().bpm);
    bool pitchWritten = false;
    for (const OutTrack& t : tracks) {
        if (t.notes.empty()) continue;
        const std::string group = uuid();
        groups.push_back(group);
        o << "        <Unit Version=\"1.0\" Id=\"\" Category=\"SingerSong\" Group=\"" << group
          << "\" StartTime=\"00:00:00\" Duration=\"00:10:00\" CastId=\"\" Language=\"Japanese\">\n"
             "          <Song Version=\"1.02\">\n            <Tempo>\n";
        for (const auto& tc : allTempos(project)) {
            o << "              <Sound Clock=\"" << (tc.tick == 0 ? 0 : tc.tick * kClock + prefix) << "\" Tempo=\"" << num(tc.bpm, 2) << "\" />\n";
        }
        o << "            </Tempo>\n            <Beat>\n              <Time Clock=\"0\" Beats=\"4\" BeatType=\"4\" />\n            </Beat>\n"
             "            <Score>\n              <Key Clock=\"0\" Fifths=\"0\" Mode=\"0\" />\n";
        for (const OutNote& n : t.notes) {
            o << "              <Note Clock=\"" << n.start * kClock + prefix << "\" PitchStep=\"" << n.key % 12 << "\" PitchOctave=\""
              << n.key / 12 - 1 << "\" Duration=\"" << n.length * kClock << "\" Lyric=\"" << xmlEscape(n.lyric == "-" ? "ー" : n.lyric)
              << "\" />\n";
        }
        o << "            </Score>\n";
        const std::string logF0 = ccsLogF0(t, project, prefixSec);
        pitchWritten = pitchWritten || !logF0.empty();
        o << logF0 << "          </Song>\n        </Unit>\n";
    }
    o << "      </Units>\n      <Groups>\n";
    size_t g = 0;
    for (const OutTrack& t : tracks) {
        if (t.notes.empty()) continue;
        o << "        <Group Version=\"1.0\" Id=\"" << groups[g++] << "\" Category=\"SingerSong\" Name=\"" << xmlEscape(t.track->name)
          << "\" Color=\"#FFAF1F14\" Volume=\"0\" Pan=\"" << num(t.track->pan * 100.0, 0) << "\" IsSolo=\"" << (t.track->solo ? "true" : "false")
          << "\" IsMuted=\"" << (t.track->muted ? "true" : "false") << "\" CastId=\"\" Language=\"Japanese\" />\n";
    }
    o << "      </Groups>\n      <SoundSetting Rhythm=\"4/4\" Tempo=\"" << num(project.tempo, 2) << "\" MasterVolume=\"0\" />\n"
         "    </Scene>\n  </Sequence>\n</Scenario>\n";
    noteCommonLosses(tracks, report, true);
    report.notes.push_back(pitchWritten ? "The pitch line is written as CeVIO's own (LogF0), every 5 ms; where a layer's line "
                                          "never leaves the notes, CeVIO makes its own."
                                        : "The pitch line never leaves the notes: CeVIO makes its own from them.");
    report.notes.push_back("Choose the cast in CeVIO after opening the file.");
    if (breaths > 0) report.notes.push_back("Breath notes were left out.");
    return o.str();
}

// ------------------------------------------------------------------ MIDI

void varLen(std::string& out, uint32_t v) {
    char buf[5];
    int n = 0;
    buf[n++] = static_cast<char>(v & 0x7f);
    while ((v >>= 7) > 0) buf[n++] = static_cast<char>(0x80 | (v & 0x7f));
    while (n > 0) out += buf[--n];
}

std::string chunk(const char* id, const std::string& body) {
    std::string out(id, 4);
    const uint32_t n = static_cast<uint32_t>(body.size());
    out += static_cast<char>(n >> 24); out += static_cast<char>(n >> 16); out += static_cast<char>(n >> 8); out += static_cast<char>(n);
    return out + body;
}

std::string writeMidi(const Project& project, ExportReport& report) {
    int breaths = 0;
    const auto tracks = outTracks(project, breaths);
    constexpr int kSensitivity = 12; // semitones of the full pitch-bend range
    std::string file = "MThd";
    const uint16_t ntracks = static_cast<uint16_t>(1 + tracks.size());
    file += std::string("\0\0\0\6\0\1", 6);
    file += static_cast<char>(ntracks >> 8); file += static_cast<char>(ntracks & 0xff);
    file += static_cast<char>(kTicksPerBeat >> 8); file += static_cast<char>(kTicksPerBeat & 0xff);
    // Tempo track.
    {
        std::string body;
        int at = 0;
        const auto meta = [&](int tick, uint8_t type, const std::string& data) {
            varLen(body, static_cast<uint32_t>(tick - at));
            at = tick;
            body += '\xff'; body += static_cast<char>(type);
            varLen(body, static_cast<uint32_t>(data.size()));
            body += data;
        };
        meta(0, 0x03, project.name);
        meta(0, 0x58, std::string("\x04\x02\x18\x08", 4));
        for (const auto& t : allTempos(project)) {
            const uint32_t us = static_cast<uint32_t>(std::lround(60000000.0 / std::max(1.0, t.bpm)));
            meta(t.tick, 0x51, std::string{static_cast<char>(us >> 16), static_cast<char>(us >> 8), static_cast<char>(us)});
        }
        meta(at, 0x2f, "");
        file += chunk("MTrk", body);
    }
    bool bent = false;
    for (size_t ti = 0; ti < tracks.size(); ++ti) {
        const OutTrack& t = tracks[ti];
        const uint8_t ch = static_cast<uint8_t>(ti % 16 == 9 ? 15 : ti % 16);
        struct Ev { int tick; int order; std::string bytes; };
        std::vector<Ev> evs;
        const auto meta = [](uint8_t type, const std::string& data) {
            std::string b = "\xff";
            b += static_cast<char>(type);
            varLen(b, static_cast<uint32_t>(data.size()));
            return b + data;
        };
        evs.push_back({0, 0, meta(0x03, t.track->name)});
        // Pitch-bend range by RPN 0.
        const auto cc = [ch](uint8_t c, uint8_t v) { return std::string{static_cast<char>(0xb0 | ch), static_cast<char>(c), static_cast<char>(v)}; };
        evs.push_back({0, 1, cc(101, 0) + std::string("\0", 1) + cc(100, 0).substr(1) + std::string("\0", 1) +
                                  cc(6, kSensitivity).substr(1) + std::string("\0", 1) + cc(38, 0).substr(1)});
        evs.push_back({0, 1, cc(7, static_cast<uint8_t>(std::clamp(std::lround(t.track->volume * 100), 0L, 127L)))});
        evs.push_back({0, 1, cc(10, static_cast<uint8_t>(std::clamp(std::lround(64 + t.track->pan * 63), 0L, 127L)))});
        for (const OutNote& n : t.notes) {
            evs.push_back({n.start, 3, meta(0x05, n.lyric)});
            evs.push_back({n.start, 4, std::string{static_cast<char>(0x90 | ch), static_cast<char>(n.key), static_cast<char>(vocaloidVelocity(n.source->velocity) * 100 / 64 > 127 ? 127 : std::max(1, vocaloidVelocity(n.source->velocity) * 100 / 64))}});
            evs.push_back({n.start + n.length, 2, std::string{static_cast<char>(0x80 | ch), static_cast<char>(n.key), 0}});
        }
        const auto pitch = thinned(relativePitch(t, project, 10), 2.0);
        int last = 8192;
        for (const auto& p : pitch) {
            const int v = std::clamp(static_cast<int>(std::lround(8192 + p.cents / 100.0 / kSensitivity * 8192)), 0, 16383);
            if (v == last) continue;
            last = v;
            bent = true;
            evs.push_back({p.tick, 1, std::string{static_cast<char>(0xe0 | ch), static_cast<char>(v & 0x7f), static_cast<char>(v >> 7)}});
        }
        if (last != 8192) evs.push_back({lastTick(tracks), 1, std::string{static_cast<char>(0xe0 | ch), 0, 0x40}});
        std::stable_sort(evs.begin(), evs.end(), [](const Ev& a, const Ev& b) { return a.tick != b.tick ? a.tick < b.tick : a.order < b.order; });
        std::string body;
        int at = 0;
        for (const Ev& e : evs) {
            // The RPN entry is several events glued together: each needs its own zero delta.
            varLen(body, static_cast<uint32_t>(e.tick - at));
            at = e.tick;
            body += e.bytes;
        }
        varLen(body, 0);
        body += std::string("\xff\x2f\x00", 3);
        file += chunk("MTrk", body);
    }
    noteCommonLosses(tracks, report, false);
    if (bent) report.notes.push_back("The pitch line is written as pitch-bend events (range ±12 semitones).");
    report.notes.push_back("Lyrics are written as lyric events at the notes.");
    return file;
}

// ------------------------------------------------------------------ MusicXML

std::string writeMusicXml(const Project& project, ExportReport& report) {
    int breaths = 0;
    const auto tracks = outTracks(project, breaths);
    constexpr int kMeasure = kTicksPerBeat * 4;
    const int songEnd = lastTick(tracks);
    const int measures = std::max(1, (songEnd + kMeasure - 1) / kMeasure);
    static const char* const kSteps[] = {"C", "C", "D", "D", "E", "F", "F", "G", "G", "A", "A", "B"};
    static const int kAlter[] = {0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0};
    const auto typeOf = [](int ticks) -> std::string {
        static const std::pair<int, const char*> kTypes[] = {{1920, "whole"}, {960, "half"}, {480, "quarter"}, {240, "eighth"},
                                                              {120, "16th"}, {60, "32nd"}, {30, "64th"}};
        for (const auto& [t, name] : kTypes) {
            if (ticks == t) return name;
        }
        return {};
    };
    std::ostringstream o;
    o << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!DOCTYPE score-partwise PUBLIC \"-//Recordare//DTD MusicXML 3.1 Partwise//EN\" "
         "\"http://www.musicxml.org/dtds/partwise.dtd\">\n<score-partwise version=\"3.1\">\n  <work><work-title>"
      << xmlEscape(project.name) << "</work-title></work>\n  <part-list>\n";
    for (size_t ti = 0; ti < tracks.size(); ++ti) {
        o << "    <score-part id=\"P" << ti + 1 << "\"><part-name>" << xmlEscape(tracks[ti].track->name) << "</part-name></score-part>\n";
    }
    o << "  </part-list>\n";
    const auto tempos = allTempos(project);
    for (size_t ti = 0; ti < tracks.size(); ++ti) {
        const OutTrack& t = tracks[ti];
        o << "  <part id=\"P" << ti + 1 << "\">\n";
        size_t next = 0;
        for (int m = 0; m < measures; ++m) {
            const int mStart = m * kMeasure, mEnd = mStart + kMeasure;
            o << "    <measure number=\"" << m + 1 << "\">\n";
            if (m == 0) {
                o << "      <attributes><divisions>" << kTicksPerBeat << "</divisions><key><fifths>0</fifths></key>"
                     "<time><beats>4</beats><beat-type>4</beat-type></time><clef><sign>G</sign><line>2</line></clef></attributes>\n";
            }
            for (const auto& tc : tempos) {
                if (tc.tick >= mStart && tc.tick < mEnd && ti == 0) {
                    o << "      <direction placement=\"above\"><direction-type><metronome><beat-unit>quarter</beat-unit><per-minute>"
                      << num(tc.bpm, 2) << "</per-minute></metronome></direction-type><offset>" << tc.tick - mStart
                      << "</offset><sound tempo=\"" << num(tc.bpm, 2) << "\"/></direction>\n";
                }
            }
            int at = mStart;
            const auto rest = [&](int len) {
                if (len <= 0) return;
                o << "      <note><rest/><duration>" << len << "</duration>";
                if (const auto ty = typeOf(len); !ty.empty()) o << "<type>" << ty << "</type>";
                o << "</note>\n";
            };
            // Notes that sound in this measure, a piece of each, tied across the bar lines.
            while (next < t.notes.size() && t.notes[next].start < mEnd) {
                const OutNote& n = t.notes[next];
                const int from = std::max(n.start, mStart);
                const int to = std::min(n.start + n.length, mEnd);
                if (from > at) rest(from - at);
                const bool begins = from == n.start;
                const bool ends = to == n.start + n.length;
                // A held note ("-") continues the one before it: drawn tied to it.
                const bool tiedIn = !begins || n.lyric == "-";
                const bool tiedOut = !ends || (next + 1 < t.notes.size() && t.notes[next + 1].lyric == "-" &&
                                                t.notes[next + 1].start == n.start + n.length && t.notes[next + 1].key == n.key);
                o << "      <note><pitch><step>" << kSteps[n.key % 12] << "</step>";
                if (kAlter[n.key % 12]) o << "<alter>1</alter>";
                o << "<octave>" << n.key / 12 - 1 << "</octave></pitch><duration>" << to - from << "</duration>";
                if (tiedIn) o << "<tie type=\"stop\"/>";
                if (tiedOut) o << "<tie type=\"start\"/>";
                o << "<voice>1</voice>";
                if (const auto ty = typeOf(to - from); !ty.empty()) o << "<type>" << ty << "</type>";
                if (kAlter[n.key % 12]) o << "<accidental>sharp</accidental>";
                if (tiedIn || tiedOut) {
                    o << "<notations>";
                    if (tiedIn) o << "<tied type=\"stop\"/>";
                    if (tiedOut) o << "<tied type=\"start\"/>";
                    o << "</notations>";
                }
                if (begins && n.lyric != "-") o << "<lyric number=\"1\"><syllabic>single</syllabic><text>" << xmlEscape(n.lyric) << "</text></lyric>";
                o << "</note>\n";
                at = to;
                if (ends) ++next;
                else break;
            }
            rest(mEnd - at);
            o << "    </measure>\n";
        }
        o << "  </part>\n";
    }
    o << "</score-partwise>\n";
    report.notes.push_back("A score keeps notes, lyrics and tempo: pitch curves, vibratos and the other parameters are left out.");
    report.notes.push_back("Written in 4/4.");
    if (breaths > 0) report.notes.push_back("Breath notes were left out.");
    return o.str();
}

// ------------------------------------------------------------------ LRC / SRT

std::vector<ShowcasePhrase> lyricLines(const Project& project) {
    const TempoMap tempo = tempoMapOf(project);
    std::vector<ShowcaseSyllable> syllables;
    // The layer with the most sung notes carries the lyrics.
    const Track* best = nullptr;
    size_t most = 0;
    for (const Track& t : project.tracks) {
        size_t sung = 0;
        for (const Note& n : t.notes) sung += showcaseLyric(n.lyric).empty() ? 0 : 1;
        if (sung > most) { most = sung; best = &t; }
    }
    if (!best) return {};
    std::vector<Note> sorted = best->notes;
    std::stable_sort(sorted.begin(), sorted.end(), [](const Note& a, const Note& b) { return a.startTick < b.startTick; });
    for (const Note& n : sorted) {
        const double start = tempo.secondsAt(n.startTick), end = tempo.secondsAt(n.startTick + n.lengthTicks);
        if (isContinuationLyric(n.lyric) && !syllables.empty()) { syllables.back().end = end; continue; }
        const std::string text = showcaseLyric(n.lyric);
        if (text.empty()) continue;
        syllables.push_back({start, end, text});
    }
    return groupShowcasePhrases(syllables, 0.6, 40);
}

std::string clock(double sec, bool srt) {
    const long ms = std::max(0L, std::lround(sec * 1000.0));
    char buf[32];
    if (srt) std::snprintf(buf, sizeof buf, "%02ld:%02ld:%02ld,%03ld", ms / 3600000, ms / 60000 % 60, ms / 1000 % 60, ms % 1000);
    else std::snprintf(buf, sizeof buf, "%02ld:%02ld.%02ld", ms / 60000, ms / 1000 % 60, ms % 1000 / 10);
    return buf;
}

std::string writeLrc(const Project& project, ExportReport& report) {
    std::ostringstream o;
    o << "[ti:" << project.name << "]\n";
    for (const auto& p : lyricLines(project)) {
        o << "[" << clock(p.start, false) << "]" << showcasePhraseText(p) << "\n";
        o << "[" << clock(p.end, false) << "]\n";
    }
    report.notes.push_back("Only the lyrics and their times are written, from the layer with the most notes.");
    return o.str();
}

std::string writeSrt(const Project& project, ExportReport& report) {
    std::ostringstream o;
    int i = 0;
    for (const auto& p : lyricLines(project)) {
        o << ++i << "\n" << clock(p.start, true) << " --> " << clock(p.end, true) << "\n" << showcasePhraseText(p) << "\n\n";
    }
    report.notes.push_back("Only the lyrics and their times are written, from the layer with the most notes.");
    return o.str();
}

} // namespace

const std::vector<ExportFormat>& exportFormats() {
    static const std::vector<ExportFormat> kFormats = {
        {"ust", "UTAU", "ust"},
        {"ustx", "OpenUtau", "ustx"},
        {"svp", "Synthesizer V Studio", "svp"},
        {"vsqx", "VOCALOID4", "vsqx"},
        {"vpr", "VOCALOID5 / 6", "vpr"},
        {"ccs", "CeVIO", "ccs"},
        {"tlp", "TuneLab", "tlp"},
        {"ufdata", "UtaFormatix Data", "ufdata"},
        {"ds", "DiffSinger", "ds"},
        {"dspx", "DiffScope", "dspx"},
        {"mid", "MIDI", "mid"},
        {"musicxml", "MusicXML", "musicxml"},
        {"lrc", "LRC lyrics", "lrc"},
        {"srt", "SRT subtitles", "srt"},
    };
    return kFormats;
}

const ExportFormat* exportFormatForExtension(const std::string& extension) {
    std::string ext = extension;
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (!ext.empty() && ext.front() == '.') ext.erase(0, 1);
    if (ext == "midi") ext = "mid";
    if (ext == "xml") ext = "musicxml";
    for (const auto& f : exportFormats()) {
        if (f.extension == ext) return &f;
    }
    return nullptr;
}

std::string exportProjectText(const Project& project, const std::string& formatId, ExportReport& report) {
    if (formatId == "ust") return serializeUst(project);
    if (formatId == "ustx") return writeUstx(project, report);
    if (formatId == "svp") return writeSvp(project, report);
    if (formatId == "vsqx") return writeVsqx(project, report);
    if (formatId == "vpr") return writeVprJson(project, report);
    if (formatId == "ccs") return writeCcs(project, report);
    if (formatId == "tlp") return writeTlp(project, report);
    if (formatId == "ufdata") return writeUfData(project, report);
    if (formatId == "ds") return writeDs(project, report);
    if (formatId == "dspx") return writeDspx(project, report);
    if (formatId == "mid") return writeMidi(project, report);
    if (formatId == "musicxml") return writeMusicXml(project, report);
    if (formatId == "lrc") return writeLrc(project, report);
    if (formatId == "srt") return writeSrt(project, report);
    return {};
}

bool exportProject(const Project& project, const std::string& formatId, const std::string& filePath,
                   ExportReport& report, std::string& error) {
    if (formatId == "ust") {
        if (saveUstFile(filePath, project)) return true;
        error = "Could not write the file.";
        return false;
    }
    std::string data = exportProjectText(project, formatId, report);
    if (data.empty() && formatId != "lrc" && formatId != "srt") {
        error = "Unknown format: " + formatId;
        return false;
    }
    if (formatId == "vpr") data = zipOne("Project\\sequence.json", data);
    std::ofstream out(filePath, std::ios::binary | std::ios::trunc);
    if (!out || !out.write(data.data(), static_cast<std::streamsize>(data.size()))) {
        error = "Could not write the file.";
        return false;
    }
    return true;
}

} // namespace utau::core

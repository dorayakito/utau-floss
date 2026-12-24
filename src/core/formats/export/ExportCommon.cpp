// SPDX-License-Identifier: GPL-3.0-or-later
// What the export writers share: the notes as other programs see them, the pitch line, text escapes.
#include "core/formats/export/ExportCommon.hpp"

#include "core/model/PitchCurve.hpp"
#include "core/model/TempoMap.hpp"
#include "core/tools/Showcase.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <random>
#include <sstream>
#include <utility>

namespace utau::core::exportdetail {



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
std::vector<PitchSample> thinned(const std::vector<PitchSample>& in, double toleranceCents) {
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

std::string num(double v, int decimals) {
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

} // namespace utau::core::exportdetail

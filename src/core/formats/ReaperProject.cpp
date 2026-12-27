// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/formats/ReaperProject.hpp"

#include "core/model/TempoMap.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <sstream>

namespace utau::core {
namespace {

/// A number as REAPER reads it: '.' as decimal point whatever the locale, no exponent.
std::string num(double v) {
    if (!std::isfinite(v)) v = 0.0;
    char buf[64];
    const auto r = std::to_chars(buf, buf + sizeof(buf), v, std::chars_format::fixed, 10);
    std::string s(buf, r.ptr);
    // Trailing zeros of the fraction are noise in a text file.
    if (s.find('.') != std::string::npos) {
        while (s.back() == '0') s.pop_back();
        if (s.back() == '.') s.pop_back();
    }
    return s == "-0" ? "0" : s;
}

/// A random-looking GUID for the track, as REAPER writes them; it only has to be unique in the file.
std::string guid(uint64_t seed) {
    uint64_t x = seed * 0x9E3779B97F4A7C15ULL + 0x632BE59BD9B4E019ULL;
    const auto next = [&x]() {
        x ^= x >> 33;
        x *= 0xFF51AFD7ED558CCDULL;
        x ^= x >> 33;
        return x;
    };
    const uint64_t a = next(), b = next();
    char buf[48];
    std::snprintf(buf, sizeof(buf), "{%08X-%04X-%04X-%04X-%012llX}", static_cast<unsigned>(a >> 32),
                  static_cast<unsigned>((a >> 16) & 0xFFFF), static_cast<unsigned>(a & 0xFFFF),
                  static_cast<unsigned>(b >> 48), static_cast<unsigned long long>(b & 0xFFFFFFFFFFFFULL));
    return buf;
}

} // namespace

std::vector<ReaperTempo> reaperTempos(const Project& project, double fromSec) {
    const TempoMap map(project.tempo, project.tempoChanges);
    std::vector<ReaperTempo> out;
    out.push_back({0.0, map.bpmAt(map.ticksAt(std::max(0.0, fromSec)))});
    for (const TempoChange& c : project.tempoChanges) {
        const double at = map.secondsAt(c.tick) - fromSec;
        if (at <= 1e-9) continue; // in effect at the start: the first point has it
        out.push_back({at, TempoMap::clampBpm(c.bpm)});
    }
    return out;
}

std::string reaperSourceType(const std::string& path) {
    const auto dot = path.find_last_of('.');
    if (dot == std::string::npos) return {};
    std::string ext = path.substr(dot + 1);
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (ext == "wav" || ext == "wave") return "WAVE";
    if (ext == "flac") return "FLAC";
    if (ext == "mp3") return "MP3";
    if (ext == "ogg") return "VORBIS";
    return {};
}

std::string reaperAtom(const std::string& value) {
    const bool dq = value.find('"') != std::string::npos;
    const bool sq = value.find('\'') != std::string::npos;
    const bool space = value.empty() || value.find_first_of(" \t") != std::string::npos;
    if (dq && sq) {
        // No escapes in the format: a ` cannot be kept inside a `-quoted value.
        std::string s = value;
        std::replace(s.begin(), s.end(), '`', '\'');
        return "`" + s + "`";
    }
    if (dq) return "'" + value + "'";
    if (sq || space || value.front() == '<' || value.front() == '>' || value.front() == '`') return "\"" + value + "\"";
    return value;
}

std::string writeReaperProject(const ReaperProject& p) {
    std::ostringstream o;
    o << "<REAPER_PROJECT 0.1 \"6.0/UTAU FLOSS\" " << static_cast<long long>(std::time(nullptr)) << "\n";
    o << "  SAMPLERATE " << p.sampleRate << " 0 0\n";
    const double firstBpm = p.tempos.empty() ? 120.0 : p.tempos.front().bpm;
    o << "  TEMPO " << num(firstBpm) << " 4 4\n";
    o << "  <TEMPOENVEX\n";
    if (p.tempos.empty()) {
        o << "    PT 0 120 1\n";
    }
    for (const ReaperTempo& t : p.tempos) o << "    PT " << num(t.seconds) << ' ' << num(t.bpm) << " 1\n"; // 1: square, the tempo jumps
    o << "  >\n";
    uint64_t seed = 1;
    for (const ReaperTrack& t : p.tracks) {
        const std::string id = guid(seed++);
        o << "  <TRACK " << id << "\n";
        o << "    NAME " << reaperAtom(t.name) << "\n";
        if (t.color) {
            const uint32_t r = (*t.color >> 16) & 0xFF, g = (*t.color >> 8) & 0xFF, b = *t.color & 0xFF;
            o << "    PEAKCOL " << (0x1000000u + 0x10000u * b + 0x100u * g + r) << "\n"; // flag + BGR
        }
        o << "    VOLPAN " << num(t.volume) << ' ' << num(std::clamp(t.pan, -1.0, 1.0)) << " -1 -1 1\n";
        o << "    MUTESOLO " << (t.muted ? 1 : 0) << ' ' << (t.solo ? 1 : 0) << " 0\n";
        o << "    TRACKID " << id << "\n";
        for (const ReaperItem& item : t.items) {
            o << "    <ITEM\n";
            o << "      POSITION " << num(item.position) << "\n";
            o << "      LENGTH " << num(item.length) << "\n";
            o << "      LOOP 0\n";
            o << "      NAME " << reaperAtom(item.name) << "\n";
            o << "      VOLPAN " << num(item.gain) << " 0 1 -1\n";
            o << "      SOFFS " << num(item.sourceOffset) << "\n";
            std::string type = reaperSourceType(item.file);
            if (type.empty()) type = "WAVE";
            o << "      <SOURCE " << type << "\n";
            // Quoted always, as REAPER writes it; with ' when the path has a ".
            const bool dq = item.file.find('"') != std::string::npos;
            o << "        FILE " << (dq ? reaperAtom(item.file) : "\"" + item.file + "\"") << "\n";
            o << "      >\n";
            o << "    >\n";
        }
        o << "  >\n";
    }
    o << ">\n";
    return o.str();
}

} // namespace utau::core

// SPDX-License-Identifier: GPL-3.0-or-later
// VSQX (VOCALOID4) and VPR (VOCALOID5 and later), with their pitch (PIT / PBS).
#include "core/formats/export/ExportCommon.hpp"

#include "core/model/TempoMap.hpp"

#include <tuple>
#include <utility>
#include <zlib.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <sstream>

namespace utau::core::exportdetail {

namespace {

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

} // namespace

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

} // namespace utau::core::exportdetail

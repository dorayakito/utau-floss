// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/lyrics/ReferenceNotes.hpp"

#include <algorithm>
#include <cmath>

namespace utau::core {

namespace {

int median(std::vector<int> values) {
    std::nth_element(values.begin(), values.begin() + static_cast<long>(values.size() / 2), values.end());
    return values[values.size() / 2];
}

} // namespace

ReferenceResult extractReferenceNotes(const FrqData& frq, int sampleRate, double bpm,
                                      const ReferenceOptions& options) {
    ReferenceResult out;
    const size_t frames = frq.f0.size();
    if (frames == 0 || sampleRate <= 0 || frq.samplesPerFrq <= 0 || bpm <= 0.0) return out;

    const double frameMs = frq.samplesPerFrq * 1000.0 / sampleRate;
    const double ticksPerMs = bpm / 60000.0 * kTicksPerBeat;
    const int quantum = std::max(1, options.quantizeTicks);
    const auto snap = [quantum](double ticks) {
        return static_cast<int>(std::lround(ticks / quantum)) * quantum;
    };

    // A frame is voiced when it has a pitch and enough energy. Sensitivity moves the energy bar.
    double maxAmp = 0.0;
    for (double a : frq.amp) maxAmp = std::max(maxAmp, a);
    const double sens = std::clamp(options.sensitivityPct, 0, 100) / 100.0;
    const double ampBar = maxAmp * (0.02 + 0.2 * (1.0 - sens));
    std::vector<bool> voiced(frames, false);
    std::vector<int> midi(frames, 0);
    for (size_t i = 0; i < frames; ++i) {
        const double f = frq.f0[i];
        const double amp = i < frq.amp.size() ? frq.amp[i] : maxAmp;
        if (f > 0.0 && amp >= ampBar) {
            voiced[i] = true;
            midi[i] = static_cast<int>(std::lround(69.0 + 12.0 * std::log2(f / 440.0)));
            ++out.pitchPoints;
        }
    }

    // Smooth the pitch: each voiced frame takes the median note of the voiced frames around it.
    const int half = std::max(0, static_cast<int>(std::lround(options.smoothMs / frameMs / 2.0)));
    std::vector<int> smooth(frames, 0);
    for (size_t i = 0; i < frames; ++i) {
        if (!voiced[i]) continue;
        std::vector<int> window;
        const size_t from = i > static_cast<size_t>(half) ? i - static_cast<size_t>(half) : 0;
        const size_t to = std::min(frames - 1, i + static_cast<size_t>(half));
        for (size_t j = from; j <= to; ++j) {
            if (voiced[j]) window.push_back(midi[j]);
        }
        smooth[i] = median(window);
    }

    // Segments: runs of voiced frames on the same note. Unvoiced runs between them are the gaps.
    struct Segment { size_t first, last; int note; };
    std::vector<Segment> segments;
    for (size_t i = 0; i < frames;) {
        if (!voiced[i]) { ++i; continue; }
        size_t j = i;
        while (j + 1 < frames && voiced[j + 1] && smooth[j + 1] == smooth[i]) ++j;
        segments.push_back({i, j, smooth[i]});
        i = j + 1;
    }
    for (size_t k = 1; k < segments.size(); ++k) {
        const double gapMs = (segments[k].first - segments[k - 1].last - 1) * frameMs;
        if (gapMs >= 50.0) ++out.silentGaps;
    }

    for (const Segment& s : segments) {
        const int start = snap(s.first * frameMs * ticksPerMs);
        const int end = snap((s.last + 1) * frameMs * ticksPerMs);
        const int length = end - start;
        if (length < std::max(quantum, options.minTicks)) {
            ++out.discarded;
            continue;
        }
        Note note;
        note.startTick = start;
        note.lengthTicks = length;
        note.noteNum = std::clamp(s.note + 12 * options.octaveShift, 0, 127);
        note.lyric = "a";
        out.notes.push_back(note);
    }
    int id = 1;
    for (Note& n : out.notes) n.id = id++;
    return out;
}

std::vector<std::string> splitLyricSyllables(const std::string& text) {
    std::vector<std::string> out;
    std::string current;
    bool hasSpace = false;
    for (char c : text) {
        if (c == ' ' || c == '\t') hasSpace = true;
    }
    if (hasSpace) {
        std::string word;
        for (char c : text) {
            if (c == ' ' || c == '\t') {
                if (!word.empty()) out.push_back(word);
                word.clear();
            } else {
                word += c;
            }
        }
        if (!word.empty()) out.push_back(word);
        return out;
    }
    // One syllable per UTF-8 character.
    for (char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        if ((byte & 0xC0) != 0x80 && !current.empty()) {
            out.push_back(current);
            current.clear();
        }
        if (byte > ' ') current += c;
    }
    if (!current.empty()) out.push_back(current);
    return out;
}

} // namespace utau::core

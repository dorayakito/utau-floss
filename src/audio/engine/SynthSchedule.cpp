// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/engine/DspUtils.hpp"
#include "audio/engine/SynthInternal.hpp"
#include "core/lyrics/JapanesePhonemizer.hpp"
#include "core/lyrics/Phonemizer.hpp"
#include "core/model/PitchCurve.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <optional>
#include <unordered_map>
#include <utility>

namespace utau::audio::detail {

std::vector<int> buildPitchCurveCents(const std::vector<core::Note>& sortedNotes, size_t noteIndex,
                                      double startSec, double durationSec, const core::TempoMap& tempo, bool mode2) {
    // The sample of a note sounds outside the span where the note owns the pitch: its
    // preutterance plays over the end of the previous note, and the next note's glide starts
    // before this one ends. pitchLineAtTime follows the line across them, as the piano roll does.
    const int noteNum = sortedNotes[noteIndex].noteNum;
    const size_t steps = static_cast<size_t>(std::max(1.0, std::ceil((durationSec * 1000.0) / 5.0)));
    core::PitchCursor pitchLine(sortedNotes, noteIndex, tempo, mode2);
    std::vector<int> curve(steps, 0);
    for (size_t i = 0; i < steps; ++i) {
        const double tSec = startSec + static_cast<double>(i) * 0.005;
        const double pitch = pitchLine.at(tSec);
        // A NaN would be an undefined int; far bends are kept within ten octaves.
        curve[i] = std::isfinite(pitch) ? static_cast<int>(std::round(std::clamp((pitch - noteNum) * 100.0, -12000.0, 12000.0))) : 0;
    }
    return curve;
}

// Consonant velocity stretches the recorded lead-in on the same time scale
// as the resamplers. Explicit UST timings already refer to the output.
double velocityStretch(const core::Note& note) {
    return std::exp2(1.0 - std::clamp(note.velocity, 0, 200) / 100.0);
}

std::shared_ptr<const core::PhonemeTiming> phonemeTiming(const core::Note& note, const core::OtoEntry& oto,
                                                         VoicebankCache& cache, int part) {
    const int consonant = note.consonantStretchOf(part), vowel = note.vowelStretchOf(part);
    if (consonant == 100 && vowel == 100) return nullptr;
    const auto scale = [](int percent) {
        return std::clamp(percent, core::kMinPhonemeStretch, core::kMaxPhonemeStretch) / 100.0;
    };
    return std::make_shared<const core::PhonemeTiming>(*cache.getPhonemes(oto), oto.consonantMs, velocityStretch(note),
                                                       scale(consonant), scale(vowel));
}

namespace {

/// Where a point of the sample (ms from the offset) sounds, in ms from the start of the sample.
double stretchedMs(const core::PhonemeTiming* timing, double stretch, double sourceMs) {
    return timing ? timing->outAt(sourceMs) : sourceMs * stretch;
}

/// Crossfade length wanted at the head of `nxt`. An explicit VoiceOverlap is honoured
/// (5 ms anti-click floor). Otherwise it is the overlap of the oto.ini. If the user set a
/// minimum, shorter overlaps are lengthened up to it, capped at 80% of the preutterance so the previous note never
/// sounds past the incoming vowel onset (keeps plosives like "k" crisp).
double desiredCrossfadeSec(const ScheduledNote& nxt, double minCrossfadeSec) {
    constexpr double kAntiClickSec = 0.005;
    if (nxt.overlapExplicit) return std::max(kAntiClickSec, nxt.overlapSec);
    const double autoFloor = std::min(minCrossfadeSec, 0.8 * nxt.preutterSec);
    return std::max({kAntiClickSec, nxt.overlapSec, autoFloor});
}

/// CV-VC banks: a syllable's consonant is preceded by a VC transition ("a k") that carries the
/// previous vowel into it. The transition is inserted as its own item right before the CV note,
/// landing its consonant on the note start. Pitch comes from the CV note (same origIdx). When
/// no transition exists (e.g. VCV or CV banks) the schedule is left unchanged.
void insertVcTransitions(std::vector<ScheduledNote>& sched, const std::vector<core::Note>& sorted,
                         VoicebankCache& cache, const core::TempoMap& projectTempo,
                         const std::function<bool(const core::Note&)>& byPhonemizer = {}) {
    if (sched.empty() || !cache.autoVcv()) return;
    std::vector<ScheduledNote> out;
    out.reserve(sched.size() * 2);

    for (size_t k = 0; k < sched.size(); ++k) {
        ScheduledNote& cur = sched[k];
        const core::Note& curNote = sorted[cur.origIdx];
        // A note a phonemizer reads has its transitions from it.
        const bool canHaveVc = !cur.isFallback && cur.oto && cur.wav && !core::isContinuationLyric(curNote.lyric) &&
                               !(byPhonemizer && byPhonemizer(curNote));
        const std::string consonant = canHaveVc ? core::syllableConsonant(curNote.lyric) : std::string();
        const bool chosen = canHaveVc && !curNote.transitionAlias.empty();

        if (!consonant.empty() || chosen) {
            // Adjacent to the previous note with a vowel: "<vowel> <consonant>". Otherwise a
            // phrase start: "- <consonant>" (silence into the syllable).
            // The alias the user picked for this transition wins over the automatic one.
            std::string key = chosen ? curNote.transitionAlias : std::string();
            if (key.empty() && k > 0) {
                const int gapTicks = curNote.startTick - sched[k - 1].endTick;
                const double gapSec = (gapTicks > 0) ? projectTempo.secondsBetween(sched[k - 1].endTick, gapTicks) : 0.0;
                if (gapTicks >= -20 && gapSec <= 0.025) {
                    const std::string vowel = core::extractTrailingVowel(sched[k - 1].phoneme);
                    if (!vowel.empty()) key = vowel + " " + consonant;
                }
            }
            if (key.empty()) {
                // The lead-in from silence can be turned off: the syllable then starts on its own.
                if (!cache.autoStarts()) {
                    out.push_back(cur);
                    continue;
                }
                key = "- " + consonant;
            }

            const core::OtoEntry* vo = cache.findAlias(key, core::aliasPitch(curNote), curNote.voiceColor);
            std::shared_ptr<const core::WavData> vwav = vo ? cache.getWav(vo->wavFile) : nullptr;
            if (vo && vwav) {
                const double stretch = velocityStretch(curNote);
                ScheduledNote vc;
                vc.origIdx = cur.origIdx;
                vc.noteTempo = cur.noteTempo;
                vc.nominalStartSec = cur.nominalStartSec;
                vc.oto = vo;
                vc.wav = vwav;
                vc.part = cur.part - 1;
                vc.phonemes = phonemeTiming(curNote, *vo, cache, vc.part);
                // The transition's head must not start before the previous note's own start.
                const double headroom = (k > 0) ? std::max(0.0, cur.nominalStartSec - (sched[k - 1].actualStartSec + 0.01))
                                                : std::max(0.0, cur.nominalStartSec);
                // The transition must start no later than the CV it leads into, or the CV's head would
                // be written before already-emitted audio (streaming assumes item starts never decrease).
                // Prefer a longer transition head, up to the room the previous note leaves, and only
                // then shorten the CV's own preutter.
                vc.preutterSec = std::min(std::max(std::max(0.0, stretchedMs(vc.phonemes.get(), stretch, vo->preutteranceMs) / 1000.0), cur.preutterSec),
                                          headroom);
                if (cur.nominalStartSec - cur.preutterSec < vc.nominalStartSec - vc.preutterSec) {
                    cur.preutterSec = std::max(0.0, vc.preutterSec);
                    cur.actualStartSec = cur.nominalStartSec - cur.preutterSec;
                }
                // The note's own overlap is its crossfade with the previous note, which is now the
                // transition's. Between the transition and the syllable it stays automatic.
                vc.overlapSec = cur.overlapExplicit ? cur.overlapSec : std::max(0.0, stretchedMs(vc.phonemes.get(), stretch, vo->overlapMs) / 1000.0);
                vc.overlapExplicit = cur.overlapExplicit;
                cur.overlapSec = std::min(std::max(0.0, stretchedMs(cur.phonemes.get(), stretch, cur.oto->overlapMs) / 1000.0), cur.preutterSec);
                cur.overlapExplicit = false;
                vc.durSec = std::max(0.05, cur.preutterSec + 0.02);
                vc.nominalEndSec = vc.nominalStartSec + vc.durSec;
                vc.actualStartSec = vc.nominalStartSec - vc.preutterSec;
                vc.effOverlapSec = vc.overlapSec;
                out.push_back(std::move(vc));
            }
        }
        out.push_back(sched[k]);
    }
    sched = std::move(out);
}

/// What a phonemizer adds around the main sample of a note.
struct NoteSounds {
    bool sung = false; ///< The note is read by a phonemizer (else the automatic choice placed it)
    core::Phonemizer::Syllable syllable;
    std::vector<core::Phonemizer::Sound> before, after;
};

/// Places the samples a phonemizer puts before and after each note's main one. Every sample starts so
/// that the sound it leads into begins with the next sample; when they do not fit, all give up the
/// same share of their heads.
void insertPhonemizerSounds(std::vector<ScheduledNote>& sched, const std::vector<NoteSounds>& sounds,
                            const std::vector<core::Note>& sorted, VoicebankCache& cache, const core::TempoMap& projectTempo, double originSec) {
    constexpr double kShortestSec = 0.015;
    struct Part { ScheduledNote item; double lead = 0.0, rest = 0.0; }; // before and after its preutterance
    const auto make = [&](const ScheduledNote& main, const std::vector<core::Phonemizer::Sound>& wanted, bool ending) {
        const core::Note& note = sorted[main.origIdx];
        std::vector<Part> parts;
        for (const auto& w : wanted) {
            // The alias the user picked for the transition replaces the sound right before the note.
            const bool chosen = !ending && &w == &wanted.back() && !note.transitionAlias.empty();
            const core::OtoEntry* oto = cache.findAlias(chosen ? note.transitionAlias : w.alias, core::aliasPitch(note), note.voiceColor);
            auto wav = oto ? cache.getWav(oto->wavFile) : nullptr;
            if (!wav) continue;
            Part p;
            p.item.origIdx = main.origIdx;
            p.item.noteTempo = main.noteTempo;
            p.item.oto = oto;
            p.item.wav = std::move(wav);
            // Before the main sample: -1 for the nearest. After it: 1 for the first.
            const int index = static_cast<int>(&w - wanted.data());
            p.item.part = main.part + (ending ? index + 1 : index - static_cast<int>(wanted.size()));
            p.item.phonemes = phonemeTiming(note, *oto, cache, p.item.part);
            p.item.ending = ending;
            const double stretch = velocityStretch(note);
            const auto ms = [&](double source) { return stretchedMs(p.item.phonemes.get(), stretch, source); };
            p.lead = std::max(0.0, ms(oto->preutteranceMs) / 1000.0);
            p.item.overlapSec = std::max(0.0, ms(oto->overlapMs) / 1000.0);
            if (ending && &w == &wanted.back() && !w.intoNext) {
                // A final sound lasts its recording, kept from 50 to 150 ms; stretched, it grows or shrinks
                // from there by the same share, without those limits.
                const double natural = (oto->consonantMs - oto->preutteranceMs) * stretch / 1000.0;
                const double stretched = (ms(oto->consonantMs) - ms(oto->preutteranceMs)) / 1000.0;
                p.rest = std::clamp(natural, 0.05, 0.15) * (natural > 1e-6 ? std::max(0.0, stretched) / natural : 1.0);
            }
            if (w.length > 0.0) {
                const double length = w.percent ? main.durSec * w.length / 100.0 : w.length / 1000.0;
                p.rest = std::max(0.0, length - p.lead);
                p.lead = std::min(p.lead, length);
            }
            if (p.lead + p.rest < kShortestSec) p.rest = kShortestSec - p.lead;
            parts.push_back(std::move(p));
        }
        return parts;
    };
    // Lays the parts out so that the last one ends at `end`, using at most `room`.
    const auto place = [&](std::vector<Part>& parts, double end, double room, std::vector<ScheduledNote>& out) {
        while (!parts.empty() && room < kShortestSec * static_cast<double>(parts.size())) parts.erase(parts.begin());
        double total = 0.0;
        for (const Part& p : parts) total += p.lead + p.rest;
        const double scale = total > room ? room / total : 1.0;
        double start = end - total * scale;
        for (Part& p : parts) {
            ScheduledNote& item = p.item;
            const core::Note& note = sorted[item.origIdx];
            const double cutMs = p.lead * (1.0 - scale) * 1000.0;
            // The note's own STP is for its main sample.
            item.stpExtraMs = (item.phonemes ? item.phonemes->sourceAt(cutMs) : cutMs / velocityStretch(note)) - note.stpMs;
            item.preutterSec = p.lead * scale;
            item.overlapSec = std::min(item.overlapSec, item.preutterSec);
            item.effOverlapSec = item.overlapSec;
            item.actualStartSec = start;
            item.nominalStartSec = start + item.preutterSec;
            start += (p.lead + p.rest) * scale;
            item.nominalEndSec = start + 0.02; // reaches the next sample, where the crossfade ends it
            item.durSec = item.nominalEndSec - item.nominalStartSec;
            out.push_back(std::move(item));
        }
    };
    const auto joined = [&](size_t k) { // note k follows note k - 1 without a rest
        if (k == 0 || k >= sched.size()) return false;
        const int gap = sched[k].startTick - sched[k - 1].endTick;
        return gap >= -20 && (gap <= 0 || projectTempo.secondsBetween(sched[k - 1].endTick, gap) <= 0.025);
    };

    std::vector<std::vector<ScheduledNote>> before(sched.size());
    for (size_t k = 0; k < sched.size(); ++k) {
        ScheduledNote& cur = sched[k];
        if (cur.isFallback || sounds[k].before.empty()) continue;
        auto parts = make(cur, sounds[k].before, cur.inner);
        // A quarter of the previous note always stays its own.
        double floorSec = -originSec;
        if (k > 0) {
            const auto& prev = sched[k - 1];
            floorSec = joined(k) ? std::max(prev.actualStartSec + 0.01, prev.nominalStartSec + 0.25 * prev.durSec) : prev.nominalEndSec;
        }
        place(parts, cur.actualStartSec, cur.actualStartSec - floorSec, before[k]);
        if (before[k].empty()) continue;
        ScheduledNote& head = before[k].front();
        if (cur.overlapExplicit) { // the note's crossfade with the previous one is now the first sample's
            head.overlapSec = head.effOverlapSec = cur.overlapSec;
            head.overlapExplicit = true;
            cur.overlapExplicit = false;
            cur.overlapSec = std::min(cur.preutterSec, std::max(0.0, stretchedMs(cur.phonemes.get(), velocityStretch(sorted[cur.origIdx]), cur.oto->overlapMs) / 1000.0));
        }
    }

    std::vector<ScheduledNote> out;
    out.reserve(sched.size() * 3);
    for (size_t k = 0; k < sched.size(); ++k) {
        const size_t first = out.size();
        std::move(before[k].begin(), before[k].end(), std::back_inserter(out));
        std::vector<ScheduledNote> after;
        const ScheduledNote& cur = sched[k];
        if (!cur.isFallback && !sounds[k].after.empty()) {
            double end = cur.nominalEndSec;
            if (k + 1 < sched.size()) end = std::min(end, (before[k + 1].empty() ? sched[k + 1] : before[k + 1].front()).actualStartSec);
            auto parts = make(cur, sounds[k].after, true);
            place(parts, end, 0.5 * (end - cur.nominalStartSec), after);
            if (!after.empty()) after.back().nominalEndSec = std::max(after.back().nominalStartSec + 0.005, cur.nominalEndSec);
        }
        out.push_back(sched[k]);
        std::move(after.begin(), after.end(), std::back_inserter(out));
        for (size_t i = first; i < out.size(); ++i) {
            out[i].joinsPrevious = i > first || sched[k].continues;
            out[i].joinsNext = i + 1 < out.size() || (k + 1 < sched.size() && sched[k + 1].continues);
        }
    }
    sched = std::move(out);
}

/// Spreads the syllables of a word over the "+" notes after it ("+~" and "+*" only hold). The ones
/// left over share the last note evenly.
std::vector<ScheduledNote> splitSyllables(ScheduledNote whole, size_t syllables, const std::vector<core::Note>& sorted, const core::TempoMap& projectTempo) {
    const double endSec = whole.nominalEndSec;
    const int endTick = whole.endTick;
    const auto ties = std::exchange(whole.tied, {});
    std::vector<ScheduledNote> out{whole};
    for (const TiedPart& tie : ties) {
        const core::Note& note = sorted[tie.origIdx];
        if (out.size() < syllables && note.lyric == "+") {
            out.back().endTick = note.startTick;
            out.back().nominalEndSec = tie.nominalStartSec;
            ScheduledNote next = whole;
            next.origIdx = tie.origIdx;
            next.startTick = note.startTick;
            next.nominalStartSec = tie.nominalStartSec;
            next.noteTempo = projectTempo.bpmAt(note.startTick);
            next.continues = true;
            out.push_back(std::move(next));
        } else {
            out.back().tied.push_back(tie);
        }
    }
    out.back().endTick = endTick;
    out.back().nominalEndSec = endSec;
    if (const size_t pieces = syllables - out.size() + 1; pieces > 1) {
        ScheduledNote last = std::move(out.back());
        out.pop_back();
        const double start = last.nominalStartSec;
        const double step = ((last.tied.empty() ? endSec : last.tied.front().nominalStartSec) - start) / static_cast<double>(pieces);
        const int ticks = sorted[last.origIdx].lengthTicks;
        const auto tickAt = [&](size_t i) { return last.startTick + static_cast<int>(static_cast<size_t>(std::max(0, ticks)) * i / pieces); };
        for (size_t i = 0; i < pieces; ++i) {
            ScheduledNote piece = last;
            piece.startTick = tickAt(i);
            piece.nominalStartSec = start + step * static_cast<double>(i);
            if (i + 1 < pieces) {
                piece.tied.clear();
                piece.endTick = tickAt(i + 1);
                piece.nominalEndSec = start + step * static_cast<double>(i + 1);
            }
            if (i > 0) piece.continues = piece.inner = piece.ending = true;
            out.push_back(std::move(piece));
        }
    }
    for (ScheduledNote& s : out) s.durSec = std::max(0.01, s.nominalEndSec - s.nominalStartSec);
    return out;
}

} // namespace

/// Pass 1 + 2 of rendering: resolves aliases, preutterance/overlap and the actual
/// start/end of every audible note. Shared by rendering and the UI's transition view.
std::vector<ScheduledNote> buildSchedule(const core::Project& project, const std::vector<core::Note>& sorted,
                                         VoicebankCache& cache, int startTick, double originSec, double minCrossfadeSec) {
    const core::TempoMap tempo = core::tempoMapOf(project);
    // Pass 1: Note filtering, alias resolution, & timeline scheduling
    std::vector<ScheduledNote> sched;
    sched.reserve(sorted.size());

    // A seek still needs the preceding phoneme for VCV and resumed "+" notes.
    // Resolve context before clipping the already elapsed audio below.
    size_t first = 0;
    if (startTick > 0) {
        while (first < sorted.size() && sorted[first].startTick + sorted[first].lengthTicks <= startTick) ++first;
        while (first > 0) {
            const auto& lyric = sorted[--first].lyric;
            if (lyric != "R" && lyric != "r" && !lyric.empty() && !core::isContinuationLyric(lyric)) break;
        }
    }
    // Each note may have a phonemizer of its own; most share one, so the lookups are remembered.
    std::unordered_map<std::string, std::shared_ptr<const core::Phonemizer>> phonemizers;
    const auto phonemizerOf = [&](const core::Note& n) {
        auto it = phonemizers.find(n.phonemizer);
        if (it == phonemizers.end()) it = phonemizers.emplace(n.phonemizer, cache.phonemizerFor(n.phonemizer)).first;
        return it->second;
    };
    // The release and the breath a phonemizer puts where a phrase ends can each be turned off.
    const bool keepReleases = cache.autoReleases(), keepBreaths = cache.autoBreaths();
    const auto trimEnding = [&](std::vector<core::Phonemizer::Sound>& end, const core::Phonemizer::Syllable& syllable) {
        if (keepReleases && keepBreaths) return;
        const bool open = syllable.finals.empty();
        std::erase_if(end, [&](const core::Phonemizer::Sound& s) {
            if (s.intoNext) return false;
            if (core::isBreathAlias(s.alias)) return !keepBreaths;
            return !keepReleases && open && core::isReleaseAlias(s.alias);
        });
    };
    std::vector<NoteSounds> sounds; // one per item of `sched`
    bool anyPhonemizer = false, anyAutomatic = false;
    const auto rest = [](const core::Note& n) { return n.lyric == "R" || n.lyric == "r" || n.lyric.empty(); };
    for (size_t origIdx = first; origIdx < sorted.size(); ++origIdx) {
        const auto& note = sorted[origIdx];
        if (rest(note)) {
            continue;
        }
        // Sung as part of the note it extends (added to that item below).
        if (core::isTiedToPrevious(sorted, origIdx, tempo)) continue;
        size_t lastIdx = origIdx;
        while (core::isTiedToPrevious(sorted, lastIdx + 1, tempo)) ++lastIdx;
        const core::Note& lastNote = sorted[lastIdx];

        ScheduledNote item;
        item.origIdx = origIdx;
        item.startTick = note.startTick;
        item.endTick = lastNote.startTick + lastNote.lengthTicks;
        item.phoneme = note.lyric;
        item.noteTempo = tempo.bpmAt(note.startTick);
        item.nominalStartSec = tempo.secondsAt(note.startTick) - originSec;
        item.durSec = std::max(0.01, tempo.secondsBetween(note.startTick, note.lengthTicks));
        for (size_t i = origIdx + 1; i <= lastIdx; ++i) {
            const double partStart = tempo.secondsAt(sorted[i].startTick) - originSec;
            const double partDur = tempo.secondsBetween(sorted[i].startTick, sorted[i].lengthTicks);
            item.tied.push_back({i, partStart});
            item.durSec = std::max(item.durSec, partStart + partDur - item.nominalStartSec);
        }
        item.nominalEndSec = item.nominalStartSec + item.durSec;

        std::vector<ScheduledNote> items;
        std::vector<core::Phonemizer::Syllable> syllables;
        const auto phonemizer = phonemizerOf(note);
        if (phonemizer && !core::isContinuationLyric(note.lyric)) syllables = phonemizer->read(note.lyric);
        if (syllables.size() > 1) items = splitSyllables(std::move(item), syllables.size(), sorted, tempo);
        else items.push_back(std::move(item));

        for (size_t part = 0; part < items.size(); ++part) {
            ScheduledNote& item = items[part];
            const core::Note& note = sorted[item.origIdx];
            const bool resumed = part == 0 && core::isContinuationLyric(note.lyric);
            const size_t k = sched.size();
            std::string prevLyric;
            int gapTicks = 0;
            double gapSec = 0.0;
            if (k > 0) {
                gapTicks = item.startTick - sched[k - 1].endTick;
                gapSec = (gapTicks > 0) ? tempo.secondsBetween(sched[k - 1].endTick, gapTicks) : 0.0;
                if (gapTicks >= -20 && gapSec <= 0.025) {
                    prevLyric = sched[k - 1].phoneme;
                }
            }

            if (phonemizer) {
                NoteSounds s;
                s.sung = true;
                anyPhonemizer = true;
                if (resumed) {
                    if (k > 0) s.syllable = sounds[k - 1].syllable;
                } else {
                    s.syllable = syllables[part];
                    // The next syllable sung, if it comes right after this one.
                    std::optional<core::Phonemizer::Syllable> next;
                    if (part + 1 < syllables.size()) {
                        next = syllables[part + 1];
                    } else if (size_t i = lastIdx + 1; i < sorted.size() && !rest(sorted[i]) && !core::isContinuationLyric(sorted[i].lyric)) {
                        const int gap = sorted[i].startTick - item.endTick;
                        if (gap >= -20 && (gap <= 0 || tempo.secondsBetween(item.endTick, gap) <= 0.025)) next = phonemizer->read(sorted[i].lyric).front();
                    }
                    const bool prevSung = !prevLyric.empty() && sounds[k - 1].sung;
                    auto found = phonemizer->sing(prevSung ? &sounds[k - 1].syllable : nullptr, s.syllable, next ? &*next : nullptr,
                                                  [&](const std::string& a) { return cache.findAlias(a, core::aliasPitch(note), note.voiceColor) != nullptr; });
                    if (!next) trimEnding(found.end, s.syllable);
                    // The lead-in from silence ("- k", "-k") at a phrase start can be turned off.
                    if (!prevSung && !cache.autoStarts() && found.note.size() > 1) {
                        std::erase_if(found.note, [&](const core::Phonemizer::Sound& x) {
                            return &x != &found.note.back() && core::isPhraseStartAlias(x.alias);
                        });
                    }
                    if (found.hold && k > 0 && !sched[k - 1].isFallback) {
                        // Sung by the sample of the note before, as if this one were a "+".
                        ScheduledNote& held = sched[k - 1];
                        if (item.origIdx != held.origIdx) held.tied.push_back({item.origIdx, item.nominalStartSec});
                        held.tied.insert(held.tied.end(), item.tied.begin(), item.tied.end());
                        held.endTick = item.endTick;
                        held.nominalEndSec = std::max(held.nominalEndSec, item.nominalEndSec);
                        held.durSec = held.nominalEndSec - held.nominalStartSec;
                        sounds[k - 1].syllable = std::move(s.syllable);
                        sounds[k - 1].after = std::move(found.end);
                        continue;
                    }
                    // Without a formula for it, the lyric may still be an alias.
                    item.oto = cache.findAlias(!found.note.empty() ? found.note.back().alias : s.syllable.part ? std::string() : note.lyric, core::aliasPitch(note), note.voiceColor);
                    if (!found.note.empty()) found.note.pop_back();
                    s.before = std::move(found.note);
                    s.after = std::move(found.end);
                }
                sounds.push_back(std::move(s));
            } else {
                item.oto = cache.findOto(note.lyric, core::aliasPitch(note), prevLyric, note.voiceColor);
                anyAutomatic = true;
                sounds.emplace_back(); // one entry per item, so that they line up with `sched`
            }
            if (item.oto) {
                item.wav = cache.getWav(item.oto->wavFile);
            }
            item.isFallback = !(item.oto && item.wav);

            const double stretch = velocityStretch(note);
            // A later syllable in the same note is a sample of its own, with its own lengths.
            item.part = item.inner ? 100 * static_cast<int>(part) : 0;
            if (!item.isFallback) {
                item.phonemes = phonemeTiming(note, *item.oto, cache, item.part);
                const double leadInMs = stretchedMs(item.phonemes.get(), stretch, item.oto->preutteranceMs);
                item.stretchedLeadMs = leadInMs - item.oto->preutteranceMs * stretch;
                // A set preutterance is the one of the sounds at their own length: a longer consonant still
                // starts earlier, and the vowel stays on the beat.
                item.preutterSec = note.preUtteranceOverrideMs.has_value() && !item.inner
                    ? std::max(0.0, (*note.preUtteranceOverrideMs + item.stretchedLeadMs) / 1000.0)
                    : std::max(0.0, leadInMs / 1000.0);
                item.overlapExplicit = note.voiceOverlapOverrideMs.has_value() && !item.inner;
                item.overlapSec = item.overlapExplicit
                    ? std::max(0.0, *note.voiceOverlapOverrideMs / 1000.0)
                    : std::max(0.0, stretchedMs(item.phonemes.get(), stretch, item.oto->overlapMs) / 1000.0);
            } else {
                item.preutterSec = 0.0;
                item.overlapSec = 0.0;
            }

            // The note's STP is for its first syllable.
            if (item.inner) item.stpExtraMs = -note.stpMs;
            if (k > 0) {
                const double prevDurSec = sched[k - 1].durSec;
                double availPrevSec = 0.0;
                if (gapTicks < 0) {
                    const double prevFloorSec = std::max(
                        sched[k - 1].actualStartSec + 0.01,
                        sched[k - 1].nominalStartSec + prevDurSec * 0.5);
                    availPrevSec = std::max(0.0, item.nominalStartSec - prevFloorSec);
                } else if (gapSec > 0.025) {
                    availPrevSec = gapSec;
                } else {
                    availPrevSec = gapSec + prevDurSec * 0.5;
                }

                if (item.preutterSec > availPrevSec && item.preutterSec > 1e-4) {
                    const double cutMs = (item.preutterSec - availPrevSec) * 1000.0;
                    const double stpMs = item.inner ? 0.0 : note.stpMs;
                    item.stpExtraMs += item.phonemes
                        ? item.phonemes->sourceAt(item.phonemes->outAt(stpMs) + cutMs) - stpMs
                        : cutMs / stretch;
                    // The skipped head (stp) keeps the sample's own timing: the lead-in becomes what fits,
                    // and the crossfade with the previous note is limited to that lead-in instead of
                    // being squeezed. The previous note then keeps sounding until this note starts.
                    item.preutterSec = availPrevSec;
                    item.overlapSec = std::min(item.overlapSec, item.preutterSec);
                }
                if (gapTicks < 0 && item.nominalStartSec - item.preutterSec < sched[k - 1].actualStartSec + 0.01) {
                    item.preutterSec = std::max(0.0, item.nominalStartSec - (sched[k - 1].actualStartSec + 0.01));
                    if (item.preutterSec == 0.0 && item.nominalStartSec <= sched[k - 1].actualStartSec + 0.01) {
                        item.overlapSec = 0.0;
                    }
                }
            }

            // Continuation that is not adjacent to what it extends (a gap in between): resume the
            // previous sample past its consonant (stp), so the vowel returns without a new attack.
            if (resumed && k > 0) item.phoneme = sched[k - 1].phoneme;
            if (resumed && k > 0 && !sched[k - 1].isFallback &&
                sched[k - 1].oto && sched[k - 1].wav) {
                const auto& prevNote = sched[k - 1];
                item.oto = prevNote.oto;
                item.wav = prevNote.wav;
                item.isFallback = false;
                item.stretchedLeadMs = 0.0;
                item.phonemes = nullptr; // resumed past the fixed region
                // A short lead-in equal to the crossfade gives the legato join; there is no consonant.
                // Never shorter than the 5 ms anti-click floor, even when the previous oto has no overlap.
                item.overlapSec = std::clamp(prevNote.overlapSec, 0.005, 0.010);
                item.preutterSec = item.overlapSec;
                item.overlapExplicit = false;
                item.stpExtraMs = prevNote.oto->consonantMs;
            }

            item.actualStartSec = item.nominalStartSec - item.preutterSec;
            item.effOverlapSec = item.overlapSec;
            sched.push_back(std::move(item));
        }
    }

    if (anyPhonemizer) insertPhonemizerSounds(sched, sounds, sorted, cache, tempo, originSec);
    if (anyAutomatic) {
        insertVcTransitions(sched, sorted, cache, tempo,
                            anyPhonemizer ? std::function<bool(const core::Note&)>([&](const core::Note& n) { return phonemizerOf(n) != nullptr; })
                                          : std::function<bool(const core::Note&)>());
    }

    // Right-to-left resolution of actualEndSec[k], effOverlapSec[k+1], and hasNextOverlap[k]
    if (!sched.empty()) {
        const size_t n = sched.size();
        for (auto& s : sched) {
            s.effOverlapSec = s.overlapSec;
        }
        sched[n - 1].actualEndSec = sched[n - 1].nominalEndSec;
        sched[n - 1].hasNextOverlap = false;
        for (size_t k = n - 1; k-- > 0;) {
            auto& cur = sched[k];
            auto& nxt = sched[k + 1];
            if (nxt.actualStartSec < cur.nominalEndSec && nxt.actualStartSec > cur.actualStartSec) {
                const double resolvedNextDur = std::max(0.01, nxt.actualEndSec - nxt.actualStartSec);
                double effOvl = std::min(desiredCrossfadeSec(nxt, minCrossfadeSec), 0.75 * resolvedNextDur);
                cur.actualEndSec = std::max(cur.actualStartSec + 0.01, nxt.actualStartSec + effOvl);
                effOvl = std::clamp(cur.actualEndSec - nxt.actualStartSec, 0.0, resolvedNextDur);
                nxt.effOverlapSec = effOvl;
                cur.hasNextOverlap = (effOvl > 0.0);
            } else {
                cur.actualEndSec = cur.nominalEndSec;
                cur.hasNextOverlap = false;
            }
        }

        std::erase_if(sched, [](const auto& s) { return s.actualEndSec <= 0.0; });
    }

    return sched;
}

} // namespace utau::audio::detail

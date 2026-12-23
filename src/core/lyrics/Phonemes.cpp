// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/lyrics/Phonemes.hpp"

#include "core/lyrics/JapanesePhonemizer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>
#include <string_view>

namespace utau::core {

namespace {

// ---- Alias -------------------------------------------------------------------

struct Symbol {
    char32_t code = 0;
    std::string text;
};

std::vector<Symbol> symbolsOf(const std::string& s) {
    std::vector<Symbol> out;
    for (size_t i = 0; i < s.size();) {
        const auto c = static_cast<unsigned char>(s[i]);
        size_t n = c < 0x80 ? 1 : c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2;
        n = std::min(n, s.size() - i);
        char32_t code = n == 1 ? c : c & (0xFF >> (n + 1));
        for (size_t k = 1; k < n; ++k) code = (code << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
        out.push_back({code, s.substr(i, n)});
        i += n;
    }
    return out;
}

bool isKana(char32_t c) { return c >= 0x3041 && c <= 0x30FF; }
bool isLetter(char32_t c) { // "ç" and "ñ" too
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0x24F && c != 0xD7 && c != 0xF7);
}
bool isDigit(char32_t c) { return c >= '0' && c <= '9'; }

bool isVowelSymbol(char32_t c) {
    if (c < 0x80) return std::string_view("aeiouAEIOU@&").find(static_cast<char>(c)) != std::string_view::npos;
    // Accented Latin vowels: À-Æ È-Ï Ò-Ö Ù-Ü, and the same in lower case.
    const char32_t l = c >= 0xC0 && c <= 0xDE ? c + 0x20 : c;
    return (l >= 0xE0 && l <= 0xE6) || (l >= 0xE8 && l <= 0xEF) || (l >= 0xF2 && l <= 0xF6) || (l >= 0xF9 && l <= 0xFC);
}

/// Alias without the folder prefix ("F4_か") and the pitch at the end ("か_F4", "kaC#4").
std::string bareAlias(const std::string& alias) {
    const auto pitchAt = [](std::string_view s) { // length of a pitch name at the end of s
        size_t i = s.size();
        while (i > 0 && isDigit(static_cast<unsigned char>(s[i - 1]))) --i;
        if (i == s.size() || i == 0) return size_t(0);
        if (s[i - 1] == '#' || s[i - 1] == 'b') --i;
        return i > 0 && s[i - 1] >= 'A' && s[i - 1] <= 'G' ? s.size() - i + 1 : size_t(0);
    };
    std::string_view s = alias;
    if (const size_t us = s.find('_'); us != std::string_view::npos && us > 0 && pitchAt(s.substr(0, us)) == us) {
        s.remove_prefix(us + 1);
    }
    if (const size_t n = pitchAt(s); n > 0 && n < s.size()) s.remove_suffix(n);
    return std::string(s);
}

void add(std::vector<PhonemeName>& out, PhonemeKind kind, const std::string& label, bool join) {
    if (join && !out.empty() && out.back().kind == kind) out.back().label += label;
    else out.push_back({kind, label});
}

void readKana(const std::vector<Symbol>& word, size_t& i, std::vector<PhonemeName>& out) {
    const auto hiragana = [](const Symbol& s) {
        if (s.code < 0x30A1 || s.code > 0x30F3) return s.text;
        const char32_t c = s.code - 0x60;
        return std::string{static_cast<char>(0xE0 | (c >> 12)), static_cast<char>(0x80 | ((c >> 6) & 0x3F)),
                           static_cast<char>(0x80 | (c & 0x3F))};
    };
    const std::string first = hiragana(word[i++]);
    if (first == "ん") return add(out, PhonemeKind::Vowel, "n", false);
    if (first == "っ" || first == "ー" || first == "・" || first == "゛" || first == "゜") return;
    std::string syllable = first;
    if (i < word.size() && isKana(word[i].code)) {
        const std::string next = hiragana(word[i]);
        if (std::string_view("ぁぃぅぇぉゃゅょゎ").find(next) != std::string_view::npos) {
            syllable += next;
            ++i;
        }
    }
    const std::string vowel = extractTrailingVowel(syllable);
    std::string consonant = syllableConsonant(syllable);
    // syllableConsonant leaves out the n of なにぬねの ("a n" is ん in a transition); here it is a sound.
    if (consonant.empty() && std::string_view("なにぬねの").find(syllable) != std::string_view::npos) consonant = "n";
    const bool known = !consonant.empty() || std::string_view("あいうえおぁぃぅぇぉ").find(syllable) != std::string_view::npos;
    if (!known && !vowel.empty()) consonant = syllable; // unusual syllable: a consonant, spelled in kana
    if (!consonant.empty()) add(out, PhonemeKind::Consonant, consonant, true);
    if (!vowel.empty()) add(out, PhonemeKind::Vowel, vowel, false);
}

// ---- Sound -------------------------------------------------------------------

constexpr double kHopMs = 5.0;
constexpr double kMaxRegionMs = 4000.0;
constexpr std::array<double, 10> kBandsHz{150, 300, 500, 800, 1200, 1800, 2600, 3700, 5500, 8000};

struct Frames {
    std::vector<std::array<double, kBandsHz.size()>> bands; ///< dB
    std::vector<double> vowel;   ///< -1 (consonant) .. 1 (vowel)
    std::vector<double> silence; ///< -1 .. 1
    std::vector<double> change;  ///< 0..1: how much the spectrum changes at the start of each frame
};

Frames measure(const WavData& wav, size_t begin, size_t end) {
    const double rate = wav.sampleRate;
    const double hop = rate * kHopMs / 1000.0;
    const size_t count = static_cast<size_t>(static_cast<double>(end - begin) / hop);
    Frames f;
    if (count < 4) return f;

    std::vector<std::array<double, kBandsHz.size()>> power(count);
    for (size_t b = 0; b < kBandsHz.size(); ++b) {
        if (kBandsHz[b] > rate * 0.45) {
            for (auto& p : power) p[b] = 0.0;
            continue;
        }
        // Band-pass biquad, unit gain at the centre.
        const double w = 2.0 * std::numbers::pi * kBandsHz[b] / rate;
        const double alpha = std::sin(w) / (2.0 * 1.8);
        const double a0 = 1.0 + alpha, gain = alpha / a0, a1 = -2.0 * std::cos(w) / a0, a2 = (1.0 - alpha) / a0;
        double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
        const size_t warm = std::min(begin, static_cast<size_t>(rate * 0.02));
        for (size_t i = begin - warm; i < end; ++i) {
            const double x = wav.samples[i];
            const double y = gain * (x - x2) - a1 * y1 - a2 * y2;
            x2 = x1; x1 = x; y2 = y1; y1 = y;
            if (i < begin) continue;
            const size_t k = static_cast<size_t>(static_cast<double>(i - begin) / hop);
            if (k < count) power[k][b] += y * y / hop;
        }
    }

    // Smoothed over three hops, so single glottal pulses do not show.
    f.bands.resize(count);
    std::vector<double> sonorant(count), hiss(count), total(count);
    const auto dB = [](double p) { return 10.0 * std::log10(p + 1e-9); };
    for (size_t k = 0; k < count; ++k) {
        double body = 0.0, high = 0.0, all = 0.0;
        for (size_t b = 0; b < kBandsHz.size(); ++b) {
            double sum = 0.0;
            int n = 0;
            for (size_t j = k > 0 ? k - 1 : 0; j <= std::min(count - 1, k + 1); ++j) { sum += power[j][b]; ++n; }
            const double p = sum / n;
            f.bands[k][b] = dB(p);
            all += p;
            if (b >= 2 && b <= 6) body += p;
            if (b >= 7) high += p;
        }
        sonorant[k] = dB(body);
        hiss[k] = dB(high);
        total[k] = dB(all);
    }
    const auto loud = [](std::vector<double> v) {
        const size_t at = v.size() * 9 / 10;
        std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(at), v.end());
        return v[at];
    };
    const double top = loud(sonorant), topTotal = loud(total);
    for (size_t k = 0; k < count; ++k) {
        double v = std::clamp((sonorant[k] - top + 11.0) / 6.0, -1.0, 1.0);
        if (hiss[k] > sonorant[k]) v = std::min(v, -0.5);
        f.vowel.push_back(v);
        f.silence.push_back(std::clamp((topTotal - 32.0 - total[k]) / 8.0, -1.0, 1.0));
    }

    f.change.assign(count, 0.0);
    constexpr size_t kReach = 4;
    const double floor = topTotal - 45.0;
    for (size_t k = 1; k < count; ++k) {
        const size_t lo = k > kReach ? k - kReach : 0, hi = std::min(count, k + kReach);
        for (size_t b = 0; b < kBandsHz.size(); ++b) {
            double before = 0.0, after = 0.0;
            for (size_t j = lo; j < k; ++j) before += std::max(floor, f.bands[j][b]);
            for (size_t j = k; j < hi; ++j) after += std::max(floor, f.bands[j][b]);
            f.change[k] += std::abs(after / static_cast<double>(hi - k) - before / static_cast<double>(k - lo));
        }
    }
    const double most = *std::max_element(f.change.begin(), f.change.end());
    if (most > 0.0) for (double& c : f.change) c /= most;
    return f;
}

/// Boundary where the note begins: the start of its vowel, or of the consonant in "a k".
size_t onsetBoundary(const std::vector<PhonemeName>& names) {
    size_t last = 0;
    for (size_t i = 1; i < names.size(); ++i) {
        if (names[i].kind == PhonemeKind::Vowel) last = i;
    }
    if (last > 0) return last;
    for (size_t i = 1; i < names.size(); ++i) {
        if (names[i].kind == PhonemeKind::Consonant) return i;
    }
    return 0;
}

struct Split {
    std::vector<size_t> starts; ///< First frame of each sound
    double score = -std::numeric_limits<double>::infinity();
};

/// Best place for every boundary (dynamic programming over frames).
Split split(const Frames& f, const std::vector<PhonemeName>& names, double onsetMs) {
    constexpr size_t kShortest = 3;
    constexpr double kChangeWeight = 8.0, kHintWeight = 6.0, kHintMs = 35.0;
    const size_t frames = f.vowel.size(), sounds = names.size();
    Split out;
    if (sounds == 0 || frames < sounds * kShortest) return out;

    const size_t onset = onsetMs > 0.0 ? onsetBoundary(names) : 0;
    const auto fit = [&](size_t sound, size_t k) {
        switch (names[sound].kind) {
        case PhonemeKind::Vowel: return f.vowel[k];
        case PhonemeKind::Consonant: return -f.vowel[k];
        case PhonemeKind::Silence: return f.silence[k];
        }
        return 0.0;
    };
    const double none = -std::numeric_limits<double>::infinity();
    std::vector<std::vector<double>> best(sounds, std::vector<double>(frames + 1, none));
    std::vector<std::vector<size_t>> from(sounds, std::vector<size_t>(frames + 1, 0));
    for (size_t s = 0; s < sounds; ++s) {
        std::vector<double> sum(frames + 1, 0.0);
        for (size_t k = 0; k < frames; ++k) sum[k + 1] = sum[k] + fit(s, k);
        double open = none;
        size_t openAt = 0;
        for (size_t end = kShortest; end <= frames; ++end) {
            const size_t start = end - kShortest;
            double value = none;
            if (s == 0) {
                if (start == 0) value = 0.0;
            } else if (best[s - 1][start] > none) {
                value = best[s - 1][start] + kChangeWeight * f.change[start] - sum[start];
                if (s == onset) {
                    const double off = (static_cast<double>(start) * kHopMs - onsetMs) / kHintMs;
                    value -= kHintWeight * std::min(9.0, off * off);
                }
            }
            if (value > open) { open = value; openAt = start; }
            if (open > none) { best[s][end] = open + sum[end]; from[s][end] = openAt; }
        }
    }
    out.score = best[sounds - 1][frames];
    out.starts.resize(sounds);
    size_t end = frames;
    for (size_t s = sounds; s-- > 0;) { out.starts[s] = from[s][end]; end = out.starts[s]; }
    return out;
}

} // namespace

std::vector<PhonemeName> phonemesOfAlias(const std::string& alias) {
    const std::vector<Symbol> all = symbolsOf(bareAlias(alias));
    std::vector<std::vector<Symbol>> words(1);
    for (const Symbol& s : all) {
        if (s.code == ' ') words.emplace_back();
        else words.back().push_back(s);
    }
    std::erase_if(words, [](const auto& w) { return w.empty(); });

    std::vector<PhonemeName> out;
    for (size_t w = 0; w < words.size(); ++w) {
        const auto& word = words[w];
        bool start = true;    // of a run of letters
        for (size_t i = 0; i < word.size();) {
            const char32_t c = word[i].code;
            if (isKana(c)) { readKana(word, i, out); start = true; continue; }
            const bool vowel = isVowelSymbol(c);
            if (!vowel && !isLetter(c)) {
                // "a -", "rh-": the sound ends in silence. Other marks say nothing.
                if (c == '-' && i + 1 == word.size() && w + 1 == words.size() && !out.empty()) {
                    add(out, PhonemeKind::Silence, "-", true);
                }
                ++i;
                start = true;
                continue;
            }
            if (!out.empty() && start && i > 0 && isKana(word[i - 1].code)) break; // "かR": a mark, not a sound
            size_t end = i;
            std::string label;
            if (vowel) {
                while (end < word.size() && isVowelSymbol(word[end].code)) label += word[end++].text;
                // What closes the vowel belongs to it: nasal vowels ("an", "ong"), "eh", "ay".
                size_t tail = end;
                while (tail < word.size() && isLetter(word[tail].code) && !isVowelSymbol(word[tail].code)) ++tail;
                std::string coda;
                for (size_t k = end; k < tail; ++k) coda += word[k].text;
                if (tail == word.size() || !isVowelSymbol(word[tail].code)) {
                    for (const std::string_view close : {"ng", "n", "m", "h", "y", "w"}) {
                        if (coda.rfind(close, 0) != 0) continue;
                        label += close;
                        end += close.size();
                        break;
                    }
                }
                add(out, PhonemeKind::Vowel, label, false);
            } else {
                while (end < word.size() && isLetter(word[end].code) && !isVowelSymbol(word[end].code)) label += word[end++].text;
                // "n" alone is the syllabic one ("n か") unless it opens the vowel that follows ("n a").
                const bool nasal = word.size() == 1 && (c == 'n' || c == 'N');
                const bool opens = w + 1 < words.size() && (isVowelSymbol(words[w + 1][0].code));
                if (nasal && !opens) add(out, PhonemeKind::Vowel, label, false);
                else add(out, PhonemeKind::Consonant, label, true);
            }
            i = end;
            start = false;
        }
    }
    return out;
}

std::string aliasWithoutAffixes(const std::string& alias, const std::vector<std::string>& prefixes,
                                const std::vector<std::string>& suffixes) {
    std::string_view s = alias;
    size_t cut = 0;
    for (const auto& p : prefixes) {
        if (p.size() > cut && p.size() < s.size() && s.starts_with(p)) cut = p.size();
    }
    s.remove_prefix(cut);
    cut = 0;
    for (const auto& x : suffixes) {
        if (x.size() > cut && x.size() < s.size() && s.ends_with(x)) cut = x.size();
    }
    s.remove_suffix(cut);
    return std::string(s);
}

std::vector<PhonemeSegment> detectPhonemes(const WavData& wav, const OtoEntry& oto, bool usePreutterance) {
    if (wav.sampleRate <= 0 || wav.samples.empty()) return {};
    const double perMs = wav.sampleRate / 1000.0;
    const double lengthMs = static_cast<double>(wav.samples.size()) / perMs;
    const double begin = std::clamp(oto.offsetMs, 0.0, lengthMs);
    const double cut = oto.cutoffMs < 0.0 ? begin - oto.cutoffMs : lengthMs - oto.cutoffMs;
    const double end = std::clamp(cut, begin, lengthMs);
    // Long held vowels say nothing new.
    const double region = std::min(end - begin, kMaxRegionMs);
    const Frames f = measure(wav, static_cast<size_t>(begin * perMs), static_cast<size_t>((begin + region) * perMs));
    if (f.vowel.empty()) return {};

    const double hint = usePreutterance && oto.preutteranceMs < region ? oto.preutteranceMs : 0.0;
    std::vector<PhonemeName> names = phonemesOfAlias(oto.alias);
    Split best = split(f, names, hint);
    if (best.starts.empty()) {
        // The alias does not tell: take the order that explains the audio best, the simplest if equal.
        const PhonemeName v{PhonemeKind::Vowel, "V"}, c{PhonemeKind::Consonant, "C"};
        for (const auto& order : {std::vector{v}, std::vector{c}, std::vector{c, v}, std::vector{v, c}, std::vector{v, c, v}}) {
            Split s = split(f, order, hint);
            s.score -= 16.0 * static_cast<double>(order.size());
            if (!s.starts.empty() && s.score > best.score) { best = s; names = order; }
        }
    }
    std::vector<PhonemeSegment> out;
    for (size_t i = 0; i < best.starts.size(); ++i) {
        const bool last = i + 1 == best.starts.size();
        out.push_back({names[i].kind, names[i].label, static_cast<double>(best.starts[i]) * kHopMs,
                       last ? end - begin : static_cast<double>(best.starts[i + 1]) * kHopMs, false});
    }
    bool vowelAfter = false;
    for (size_t i = out.size(); i-- > 0;) {
        if (out[i].kind != PhonemeKind::Vowel) continue;
        out[i].lead = vowelAfter;
        vowelAfter = true;
    }
    return out;
}

PhonemeTiming::PhonemeTiming(const std::vector<PhonemeSegment>& segments, double fixedMs, double velocityStretch,
                             double consonant, double vowel)
    : m_velocityStretch(std::max(1e-3, velocityStretch)) {
    m_points.push_back({0.0, 0.0});
    const auto extend = [&](double to, double scale) {
        const Point& p = m_points.back();
        if (to - p.sourceMs < 1e-6) return;
        m_points.push_back({p.outMs + (to - p.sourceMs) * m_velocityStretch * scale, to});
    };
    for (const PhonemeSegment& s : segments) {
        extend(std::min(s.startMs, fixedMs), 1.0);
        const double scale = s.kind == PhonemeKind::Consonant ? consonant
            : s.kind == PhonemeKind::Vowel && !s.lead         ? vowel
                                                              : 1.0;
        extend(std::min(s.endMs, fixedMs), std::max(1e-3, scale));
    }
    extend(fixedMs, 1.0);
}

double PhonemeTiming::outAt(double sourceMs) const {
    if (sourceMs <= 0.0) return sourceMs * m_velocityStretch;
    for (size_t i = 1; i < m_points.size(); ++i) {
        const Point &a = m_points[i - 1], &b = m_points[i];
        if (sourceMs <= b.sourceMs) return a.outMs + (sourceMs - a.sourceMs) * (b.outMs - a.outMs) / (b.sourceMs - a.sourceMs);
    }
    return m_points.back().outMs + (sourceMs - m_points.back().sourceMs) * m_velocityStretch;
}

double PhonemeTiming::sourceAt(double outMs) const {
    if (outMs <= 0.0) return outMs / m_velocityStretch;
    for (size_t i = 1; i < m_points.size(); ++i) {
        const Point &a = m_points[i - 1], &b = m_points[i];
        if (outMs <= b.outMs) return a.sourceMs + (outMs - a.outMs) * (b.sourceMs - a.sourceMs) / (b.outMs - a.outMs);
    }
    return m_points.back().sourceMs + (outMs - m_points.back().outMs) / m_velocityStretch;
}

} // namespace utau::core

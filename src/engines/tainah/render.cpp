// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
#include "render.h"

#include "analysis_cache.h"
#include "common.h"
#include "formants.h"
#include "pitch_curve.h"
#include "timing.h"
#include "world_model.h"

#include <limits>
#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

namespace tainah {
namespace {

// Linear interpolation between two neighbouring source bins.
struct BinSource {
    int left = 0, right = 0;
    double fraction = 0.0;
};

BinSource bin_source(double source_bin, int bins) {
    BinSource s;
    s.left = static_cast<int>(source_bin);
    s.right = std::min(s.left + 1, bins - 1);
    s.fraction = source_bin - s.left;
    return s;
}

double piecewise(double x, const double *xs, const double *ys, int n) {
    if (x <= xs[0]) return ys[0];
    for (int i = 1; i < n; ++i) {
        if (x <= xs[i]) {
            const double span = xs[i] - xs[i - 1];
            const double t = span > 1e-9 ? (x - xs[i - 1]) / span : 0.0;
            return ys[i - 1] + t * (ys[i] - ys[i - 1]);
        }
    }
    return ys[n - 1];
}

double db_to_power(double db) { return std::pow(10.0, db / 10.0); }

// Median voiced F0 over the oto.ini region, 0 when it has no voiced frame.
double median_voiced_f0(const SourceModel &m, size_t start, size_t end, uint32_t sample_rate) {
    std::vector<double> voiced;
    const double last = double(m.frames() - 1);
    const size_t first_frame = static_cast<size_t>(std::clamp((start * 1000.0 / sample_rate) / m.frame_period, 0.0, last));
    const size_t end_frame = static_cast<size_t>(std::clamp((end * 1000.0 / sample_rate) / m.frame_period, 0.0, double(m.frames())));
    for (size_t k = first_frame; k < end_frame; ++k)
        if (m.f0[k] > 0.0) voiced.push_back(m.f0[k]);
    if (voiced.empty()) return 0.0;
    const size_t mid = voiced.size() / 2;
    std::nth_element(voiced.begin(), voiced.begin() + mid, voiced.end());
    return voiced[mid];
}

// ---- Time-invariant per-bin shaping -----------------------------------------

struct StaticShaping {
    std::vector<double> filter;     // envelope gain per bin
    std::vector<double> air_weight; // extra aperiodicity per bin
};

double warmth_gain(double warmth, double hz) {
    if (std::abs(warmth) <= 1e-6) return 1.0;
    const double w = warmth / 100.0;
    return db_to_power(4.0 * w * std::exp(-0.5 * sqr((hz - 220.0) / 100.0)));
}

StaticShaping build_static_shaping(const RenderParams &p, int bins, int fft_size) {
    const auto *o = p.o;
    StaticShaping s;
    s.filter.resize(bins);
    s.air_weight.assign(bins, 0.0);
    for (int bin = 0; bin < bins; ++bin) {
        const double hz = double(bin) * o->sample_rate / fft_size;
        const double tilt = std::pow(std::max(1.0, hz / 1000.0), -std::clamp(o->gender, -100.0, 100.0) / 200.0);
        const double high_cut = o->high_frequency_cutoff > 0 && hz > o->high_frequency_cutoff ?
            std::exp(-6.0 * (hz - o->high_frequency_cutoff) / o->sample_rate) : 1.0;
        double air_boost = 1.0;
        if (p.airiness > 1e-6) {
            const double a = p.airiness / 100.0;
            const double trans = std::clamp((hz - 3200.0) / 3800.0, 0.0, 1.0);
            s.air_weight[bin] = a * 0.85 * trans;
            const double shelf_db = 2.5 * a * std::clamp((hz - 4500.0) / 4000.0, 0.0, 1.0);
            air_boost = db_to_power(shelf_db);
        }
        s.filter[bin] = tilt * high_cut * warmth_gain(p.warmth, hz) * air_boost;
    }
    return s;
}

// ---- Vocal tension -----------------------------------------------------------

// Tension is how hard the vocal folds close. Pressed: a weak fundamental, strong upper harmonics,
// little breath. Lax: the opposite. So it tilts the voiced spectrum around the note being sung, which
// reaches every vowel, and keeps the frame's power so that it does not work as a volume control.
void apply_tension(double tension, double f0, double bin_hz, std::vector<double> &envelope,
                   std::vector<double> &aperiodicity) {
    const double t = std::clamp(tension / 100.0, -1.0, 1.0);
    if (std::abs(t) < 0.0025 || f0 <= 0.0) return; // unvoiced frames have no folds to tense
    constexpr double kTop = 3000.0;
    const double low_db = t > 0 ? -8.0 * t : -3.0 * t;
    const double high_db = t > 0 ? 10.0 * t : 14.0 * t;
    const double span = std::log(std::max(2.0, kTop / f0));
    const auto tilt = [&](double hz) {
        const double x = std::clamp(std::log(std::max(hz, f0) / f0) / span, 0.0, 1.0);
        return db_to_power(low_db + (high_db - low_db) * x);
    };
    // Only the harmonics sound: the level before and after is read there, not between them.
    double before = 0.0, after = 0.0;
    for (double hz = f0; hz < bin_hz * double(envelope.size() - 1); hz += f0) {
        const size_t bin = static_cast<size_t>(std::lround(hz / bin_hz));
        before += envelope[bin];
        after += envelope[bin] * tilt(hz);
    }
    if (after <= 0.0) return;
    const double gain = before / after;
    for (size_t bin = 0; bin < envelope.size(); ++bin) {
        const double hz = double(bin) * bin_hz;
        envelope[bin] *= tilt(hz) * gain;
        const double ap = aperiodicity[bin];
        aperiodicity[bin] = t > 0 ? ap * (1.0 - 0.5 * t)
                                  : ap - 0.35 * t * std::clamp((hz - 1000.0) / 3000.0, 0.0, 1.0) * (1.0 - ap);
    }
}

// ---- Vowel formant warp ------------------------------------------------------

struct VowelPlan {
    FormantEstimate source;          // analysed F1-F3 of the source vowel
    double t1 = 0, t2 = 0, t3 = 0;   // target formants
    double t4 = 0;                   // upper anchor, kept fixed
    std::vector<double> eq_gain;     // nasality, rhotic and singer's formant EQ
    double transition_start_ms = 0.0;
    double transition_duration_ms = 80.0;
};

// Acoustic nasality at full strength (dB per Hz): low nasal pole ~270 Hz, anti-formant notch ~1.38*F1,
// F1 damping. It grows linearly with the amount.
double nasal_db(double hz, double t1) {
    return 3.5 * std::exp(-0.5 * sqr((hz - 270.0) / 75.0)) - 6.0 * std::exp(-0.5 * sqr((hz - (t1 * 1.38)) / 110.0)) -
           3.0 * std::exp(-0.5 * sqr((hz - t1) / 90.0)) - 2.0 * std::clamp((hz - 2600.0) / 1800.0, 0.0, 1.0);
}

// Value of a curve at `time` (render timeline), held at its ends.
double curve_at(const lt_curve_point *c, uint32_t n, double time) {
    if (time <= c[0].time_ms) return c[0].value;
    for (uint32_t i = 1; i < n; ++i) {
        if (time > c[i].time_ms) continue;
        const double f = (time - c[i-1].time_ms) / (c[i].time_ms - c[i-1].time_ms);
        return c[i-1].value + f * (c[i].value - c[i-1].value);
    }
    return c[n-1].value;
}

// A per-bin gain that follows a curve: rebuilt only when the value moves by a step, which the
// curves of a sung note do a few times per note, not at every frame.
struct CurveGain {
    std::vector<double> db_full; // dB per bin at full amount
    std::vector<double> gain;
    double built = std::numeric_limits<double>::quiet_NaN();
    double step = 0.5;
    const std::vector<double> &at(double amount) {
        const double q = std::round(amount / step) * step;
        if (q == built) return gain;
        built = q;
        gain.resize(db_full.size());
        for (size_t b = 0; b < db_full.size(); ++b) gain[b] = db_to_power(q * db_full[b]);
        return gain;
    }
};

std::vector<double> vowel_eq(const RenderParams &p, const VowelPlan &v, int bins, int fft_size) {
    std::vector<double> gain(bins, 1.0);
    const double rhotic = p.f3_ratio < 0.88 ? std::clamp((0.88 - p.f3_ratio) / 0.38, 0.0, 1.0) : 0.0;
    for (int bin = 0; bin < bins; ++bin) {
        const double hz = double(bin) * p.o->sample_rate / fft_size;
        double db = 0.0;
        if (p.nasality > 1e-6 && !p.nasality_curve_count) db += p.nasality * nasal_db(hz, v.t1);
        if (rhotic > 1e-6) {
            // Retroflex/rhotic R: merged F2-F3 boost and sublingual notch above F3.
            db += 3.8 * rhotic * std::exp(-0.5 * sqr((hz - v.t3) / 160.0));
            db -= 4.5 * rhotic * std::exp(-0.5 * sqr((hz - (v.t3 + 550.0)) / 260.0));
        }
        if (std::abs(p.singers_formant) > 1e-6) {
            // Singer's formant (~3 kHz ring / projection).
            db += 6.5 * p.singers_formant * std::exp(-0.5 * sqr((hz - 3000.0) / 420.0));
        }
        gain[bin] = db_to_power(db);
    }
    return gain;
}

VowelPlan plan_vowel(const RenderParams &p, const SourceModel &m, size_t start, double source_duration, double larynx_ratio) {
    const auto *o = p.o;
    VowelPlan v;
    const double region_start = start * 1000.0 / o->sample_rate;
    v.source = estimate_formants(m, region_start + std::clamp(o->consonant_ms, 0.0, source_duration),
                                 region_start + source_duration);
    if (!v.source.ok) { v.source.f1 = 500.0; v.source.f2 = 1500.0; v.source.f3 = 2500.0; }
    const auto &e = v.source;
    const double nyquist = o->sample_rate / 2.0;
    v.t3 = std::clamp(e.f3 * p.f3_ratio * larynx_ratio, std::max(e.f2 * p.f2_ratio * larynx_ratio + 250.0, 1500.0), nyquist * 0.9);
    v.t1 = std::clamp(e.f1 * p.f1_ratio * larynx_ratio, 150.0, std::min(v.t3 - 450.0, 1150.0));
    v.t2 = std::clamp(e.f2 * p.f2_ratio * larynx_ratio, std::max(v.t1 + 250.0, 550.0), std::min(v.t3 - 200.0, 3400.0));
    v.t4 = std::clamp((e.f3 + 1200.0) * larynx_ratio, v.t3 + 300.0, nyquist * 0.95);
    v.eq_gain = vowel_eq(p, v, m.bins, m.fft_size);
    // The warp starts shortly before the consonant boundary.
    const double boundary = p.has_target_consonant ? p.target_consonant_ms : std::max(0.0, o->consonant_ms);
    const double lead = std::min(boundary * 0.65, 55.0);
    v.transition_start_ms = std::max(0.0, boundary - lead);
    v.transition_duration_ms = std::max(70.0, lead + 55.0);
    return v;
}

double vowel_weight(const VowelPlan &v, double time) {
    if (time <= v.transition_start_ms) return 0.0;
    if (time >= v.transition_start_ms + v.transition_duration_ms) return 1.0;
    const double u = (time - v.transition_start_ms) / v.transition_duration_ms;
    return 0.5 * (1.0 - std::cos(3.14159265358979323846 * u));
}

// ---- Per-frame voice effects -------------------------------------------------

// Modulation depth at `time` (ms on the render timeline): the curve when present, else the scalar.
double modulation_depth_at(const RenderParams &p, double time) {
    if (!p.modulation_curve_count) return p.modulation_depth;
    const lt_curve_point *c = p.modulation_curve;
    const uint32_t n = p.modulation_curve_count;
    if (time <= c[0].time_ms) return c[0].value;
    for (uint32_t i = 1; i < n; ++i) {
        if (time > c[i].time_ms) continue;
        const double f = (time - c[i-1].time_ms) / (c[i].time_ms - c[i-1].time_ms);
        return c[i-1].value + f * (c[i].value - c[i-1].value);
    }
    return c[n-1].value;
}

// True when modulation can be non-zero anywhere in the render.
bool modulation_active(const RenderParams &p) {
    if (p.modulation_depth > 1e-6) return true;
    for (uint32_t i = 0; i < p.modulation_curve_count; ++i) {
        if (p.modulation_curve[i].value > 1e-6) return true;
    }
    return false;
}

// Multiplier on target F0 following the source's own F0 movement (vibrato blend).
double modulation_multiplier(double depth, double source_f0, double source_median) {
    if (depth <= 1e-6 || source_median <= 20.0 || source_f0 <= 20.0) return 1.0;
    return 1.0 + (depth / 100.0) * (source_f0 / source_median - 1.0);
}

struct Humanize { double jitter_cents = 0.0, shimmer_gain = 1.0; };

Humanize humanize_at(double amount, double time) {
    Humanize h;
    if (amount <= 1e-6 || time <= 15.0) return h;
    const double a = amount / 100.0;
    const double sec = time / 1000.0;
    const double flutter = std::sin(2.0 * kPi * 4.6 * sec) * 0.5 +
                           std::sin(2.0 * kPi * 5.8 * sec + 1.2) * 0.35 +
                           std::sin(2.0 * kPi * 7.1 * sec + 2.4) * 0.15;
    h.jitter_cents = a * 12.0 * flutter;
    const double shimmer_db = a * 0.6 * std::sin(2.0 * kPi * 5.2 * sec + 0.7);
    h.shimmer_gain = std::pow(10.0, shimmer_db / 20.0);
    return h;
}

struct Growl { double amplitude = 1.0, breath = 0.0; };

Growl growl_at(double amount, double source_f0, double time, size_t frame) {
    Growl g;
    if (amount <= 1e-6 || source_f0 <= 0.0) return g;
    const double a = amount / 100.0;
    const double chaos = std::sin(2.0 * kPi * 55.0 * (time / 1000.0));
    g.amplitude = 1.0 - a * 0.35 * (1.0 + chaos);
    g.breath = a * 0.25 * (0.5 + 0.5 * std::sin(17.3 * frame));
    return g;
}

constexpr double kSibilanceLow = 5000.0, kSibilanceHigh = 9500.0;
bool in_sibilance_band(double hz) { return hz >= kSibilanceLow && hz <= kSibilanceHigh; }

// Dynamic de-esser: attenuation of the sibilance band, stronger when it
// dominates the frame and for unvoiced frames.
double deesser_gain(double amount, const float *envelope, int bins, double source_f0, uint32_t sample_rate, int fft_size) {
    if (amount <= 1e-6) return 1.0;
    double sibilance = 0.0, total = 0.0;
    for (int b = 0; b < bins; ++b) {
        const double hz = double(b) * sample_rate / fft_size;
        total += envelope[b];
        if (in_sibilance_band(hz)) sibilance += envelope[b];
    }
    if (total <= 1e-12) return 1.0;
    const double ratio = sibilance / total;
    const double dominance = source_f0 > 0.0 ? std::min(1.0, ratio * 20.0 + 0.25) : std::min(1.0, ratio * 5.0 + 0.50);
    return std::pow(10.0, -(amount / 100.0) * 12.0 * dominance / 20.0);
}

// ---- Output post-processing --------------------------------------------------

void apply_saturation(float *pcm, uint64_t length, double saturation) {
    if (std::abs(saturation) <= 1e-6) return;
    const double s = saturation / 100.0;
    if (s > 0.0) {
        // Normalised tanh drive.
        const double alpha = 1.0 + s * 2.5;
        const double inv_tanh_alpha = 1.0 / std::tanh(alpha);
        for (uint64_t i = 0; i < length; ++i) {
            const double x = std::clamp(double(pcm[i]), -1.0, 1.0);
            pcm[i] = static_cast<float>(std::tanh(alpha * x) * inv_tanh_alpha);
        }
    } else {
        // Gentle peak softening.
        const double att = -s * 0.2;
        for (uint64_t i = 0; i < length; ++i) {
            const double x = pcm[i];
            pcm[i] = static_cast<float>(x * (1.0 - att * std::abs(x)));
        }
    }
}

// Boost or soften the first 60 ms of the note.
void apply_attack_edge(float *pcm, uint64_t length, uint32_t sample_rate, double attack_edge) {
    if (std::abs(attack_edge) <= 1e-6) return;
    const double e = attack_edge / 100.0;
    for (uint64_t i = 0; i < length; ++i) {
        const double t_ms = i * 1000.0 / sample_rate;
        if (t_ms > 60.0) break;
        const double gain = e > 0 ? 1.0 + e * 0.65 * std::exp(-t_ms / 15.0)
                                  : 1.0 - (-e) * 0.75 * std::exp(-t_ms / 12.0);
        pcm[i] = static_cast<float>(pcm[i] * gain);
    }
}

} // namespace

int32_t render(const RenderParams &p, lt_pcm *out, lt_error *error) {
    const auto *o = p.o;
    const auto output_length = static_cast<uint64_t>(std::llround(o->duration_ms * o->sample_rate / 1000.0));
    if (!output_length || output_length > INT32_MAX) {
        set_error(error, kInvalidArgument, "requested duration out of range"); return kInvalidArgument;
    }
    size_t start = 0, end = 0;
    if (!source_region(o, start, end)) {
        set_error(error, kInsufficientCoverage, "oto.ini source region has insufficient coverage"); return kInsufficientCoverage;
    }
    int32_t analysis_status = kOk;
    const std::shared_ptr<const SourceModel> source = obtain_analysis(o, error, analysis_status);
    if (!source) return analysis_status ? analysis_status : kInsufficientCoverage;

    const int bins = source->bins;
    const int fft_size = source->fft_size;
    const double frame_period = source->frame_period;
    const double source_duration = (end - start) * 1000.0 / o->sample_rate;
    const double region_start_ms = start * 1000.0 / o->sample_rate;
    const double nyquist = o->sample_rate / 2.0;

    const double source_f0_median = modulation_active(p) || std::abs(p.adaptive_larynx) > 1e-6 ?
        median_voiced_f0(*source, start, end, o->sample_rate) : 0.0;

    // Adaptive larynx: formants follow a fraction of the pitch change.
    double larynx_ratio = 1.0;
    if (std::abs(p.adaptive_larynx) > 1e-6 && source_f0_median > 20.0 && o->pitch_hz > 20.0) {
        const double target_pitch = o->pitch_hz * std::pow(2.0, o->pitch_cents / 1200.0);
        larynx_ratio = std::clamp(std::pow(target_pitch / source_f0_median, (p.adaptive_larynx / 100.0) * 0.18), 0.5, 2.0);
    }
    const double formant_ratio = std::pow(2.0, p.formant_shift / 400.0) * larynx_ratio;

    const StaticShaping shaping = build_static_shaping(p, bins, fft_size);
    // Curves: per-bin gains at full amount, scaled to the curve's value at each frame.
    CurveGain nasal;
    VowelPlan vowel;
    std::vector<BinSource> bin_map(bins);
    if (p.vowel_active) {
        vowel = plan_vowel(p, *source, start, source_duration, larynx_ratio);
        if (p.nasality_curve_count) {
            nasal.db_full.resize(bins);
            nasal.step = 0.005; // nasality is 0..1 here
            for (int bin = 0; bin < bins; ++bin) nasal.db_full[bin] = nasal_db(double(bin) * o->sample_rate / fft_size, vowel.t1);
        }
    } else {
        for (int bin = 0; bin < bins; ++bin)
            bin_map[bin] = bin_source(std::clamp(bin / formant_ratio, 0.0, double(bins - 1)), bins);
    }
    std::vector<double> eq_gain(bins, 1.0);
    const double breath = std::clamp(o->breathiness / 100.0, 0.0, 0.95);

    WorldModel target;
    target.sample_rate = source->sample_rate;
    target.frame_period = frame_period;
    target.fft_size = fft_size;
    target.bins = bins;
    const size_t frames = static_cast<size_t>(std::ceil(o->duration_ms / frame_period)) + 2;
    target.f0.reserve(frames);
    target.spectrogram.reserve(frames);
    target.aperiodicity.reserve(frames);

    for (size_t i = 0; i < frames; ++i) {
        if (cancelled(o)) { set_error(error, kCancelled, "render cancelled"); return kCancelled; }
        const double time = std::min(o->duration_ms, i * frame_period);
        const double mapped = source_time(o, time, source_duration);
        const double pos = std::clamp((region_start_ms + mapped) / frame_period, 0.0, double(source->frames() - 1));
        const size_t left = static_cast<size_t>(pos);
        const size_t right = std::min(left + 1, source->frames() - 1);
        const double f = pos - left;
        // Voicing follows the left frame: interpolation must not voice an
        // unvoiced consonant merely because the next frame has an F0.
        const double source_f0 = source->f0[left];

        const Humanize human = humanize_at(p.humanize, time);
        const double growl_amount = p.growl_curve_count ? curve_at(p.growl_curve, p.growl_curve_count, time) : p.growl;
        const Growl growl = growl_at(growl_amount, source_f0, time, i);
        const double target_f0 = o->pitch_hz *
            std::pow(2.0, (pitch_cents(o, time) + o->pitch_cents + human.jitter_cents) / 1200.0) *
            modulation_multiplier(modulation_depth_at(p, time), source_f0, source_f0_median);
        target.f0.push_back(source_f0 > 0 ? std::clamp(target_f0, o->f0_floor, o->f0_ceiling) : 0.0);

        const double deess = deesser_gain(p.deesser, source->spectrogram[left], bins, source_f0, o->sample_rate, fft_size);
        const double frame_gain = human.shimmer_gain * growl.amplitude;

        if (p.vowel_active) {
            // Warp the frequency axis from the source formants towards the targets.
            const double w = vowel_weight(vowel, time);
            const auto &e = vowel.source;
            const double src_anchors[6] = {0.0, e.f1, e.f2, e.f3, vowel.t4, nyquist};
            const double dst_anchors[6] = {0.0, (1.0 - w) * e.f1 + w * vowel.t1, (1.0 - w) * e.f2 + w * vowel.t2,
                                           (1.0 - w) * e.f3 + w * vowel.t3, vowel.t4, nyquist};
            const std::vector<double> *nasal_mult = p.nasality_curve_count
                ? &nasal.at(curve_at(p.nasality_curve, p.nasality_curve_count, time) / 100.0) : nullptr;
            for (int bin = 0; bin < bins; ++bin) {
                const double hz = double(bin) * o->sample_rate / fft_size;
                const double warped_hz = piecewise(hz, dst_anchors, src_anchors, 6);
                bin_map[bin] = bin_source(std::clamp((warped_hz / formant_ratio) * (fft_size / double(o->sample_rate)), 0.0, double(bins - 1)), bins);
                eq_gain[bin] = (1.0 - w) + w * vowel.eq_gain[bin] * (nasal_mult ? (*nasal_mult)[bin] : 1.0);
            }
        }

        const float *env_l = source->spectrogram[left], *env_r = source->spectrogram[right];
        const float *ap_source = source->aperiodicity[f > 0.5 ? right : left];
        auto &envelope = target.spectrogram.emplace_back(bins);
        auto &aperiodicity = target.aperiodicity.emplace_back(bins);
        for (int bin = 0; bin < bins; ++bin) {
            const BinSource &s = bin_map[bin];
            const double spectrum_left = env_l[s.left] * (1.0 - s.fraction) + env_l[s.right] * s.fraction;
            const double spectrum_right = env_r[s.left] * (1.0 - s.fraction) + env_r[s.right] * s.fraction;
            const double spectrum = spectrum_left * (1.0 - f) + spectrum_right * f;
            const double hz = double(bin) * o->sample_rate / fft_size;
            const double deess_mult = in_sibilance_band(hz) ? deess : 1.0;
            envelope[bin] = std::max(0.0, spectrum * eq_gain[bin] * shaping.filter[bin] * frame_gain * deess_mult);
            const double ap = ap_source[bin];
            const double combined_breath = std::clamp(breath + shaping.air_weight[bin] + growl.breath, 0.0, 0.98);
            aperiodicity[bin] = std::clamp(ap + combined_breath * (1.0 - ap), 0.0, 1.0);
        }
        const double tension = p.tension_curve_count ? curve_at(p.tension_curve, p.tension_curve_count, time) : p.tension;
        apply_tension(tension, target.f0.back(), double(o->sample_rate) / fft_size, envelope, aperiodicity);
    }
    if (cancelled(o)) { set_error(error, kCancelled, "render cancelled"); return kCancelled; }

    const std::vector<double> rendered = synthesize(target, static_cast<int>(output_length));
    auto buffer = std::make_unique<float[]>(static_cast<size_t>(output_length));
    for (uint64_t i = 0; i < output_length; ++i) {
        if (!std::isfinite(rendered[i])) {
            set_error(error, kSynthesisFailed, "WORLD synthesis returned non-finite PCM"); return kSynthesisFailed;
        }
        buffer[i] = static_cast<float>(rendered[i]);
    }
    apply_saturation(buffer.get(), output_length, p.saturation);
    apply_attack_edge(buffer.get(), output_length, o->sample_rate, p.attack_edge);
    double peak = 0.0;
    for (uint64_t i = 0; i < output_length; ++i) peak = std::max(peak, double(std::abs(buffer[i])));
    if (peak <= 1e-5) { set_error(error, kSilence, "WORLD synthesis returned silence"); return kSilence; }
    if (cancelled(o)) { set_error(error, kCancelled, "render cancelled"); return kCancelled; }
    out->samples = buffer.release();
    out->length = output_length;
    out->sample_rate = o->sample_rate;
    return kOk;
}

} // namespace tainah

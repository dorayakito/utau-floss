// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// The built-in effects. Each one allocates in prepare() only; process() works on the buffers it was
// given and skips what is set to do nothing (an EQ band at 0 dB, a mix at 0), so that a chain of
// them costs little next to the voice synthesis itself.
#include "audio/fx/Effect.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <numbers>

namespace utau::audio::fx {

namespace {

constexpr double kPi = std::numbers::pi;

double dbToGain(double db) { return std::pow(10.0, db / 20.0); }
double gainToDb(double g) { return 20.0 * std::log10(std::max(g, 1e-12)); }

/// Coefficient of a one-pole smoother that gets 63% of the way in `ms`.
double onePole(double ms, double sampleRate) {
    return ms <= 0.0 ? 1.0 : 1.0 - std::exp(-1.0 / (ms * 0.001 * sampleRate));
}

/// Small random numbers that are the same at every render, so that two renders of a song match
/// (the note cache and A/B comparisons depend on it).
struct Random {
    std::uint32_t state = 0x9E3779B9u;
    float next() { // -1..1
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return static_cast<float>(state) / 2147483648.0f - 1.0f;
    }
};

// ---- Biquad (transposed direct form II) --------------------------------------------------------

struct Biquad {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    double z1 = 0, z2 = 0;

    void reset() { z1 = z2 = 0; }
    float run(float in) {
        const double x = in;
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return static_cast<float>(y);
    }
    void set(double nb0, double nb1, double nb2, double a0, double na1, double na2) {
        b0 = nb0 / a0; b1 = nb1 / a0; b2 = nb2 / a0; a1 = na1 / a0; a2 = na2 / a0;
    }
    // RBJ cookbook
    void peaking(double sr, double hz, double q, double db) {
        const double A = std::pow(10.0, db / 40.0), w = 2 * kPi * hz / sr, alpha = std::sin(w) / (2 * q), c = std::cos(w);
        set(1 + alpha * A, -2 * c, 1 - alpha * A, 1 + alpha / A, -2 * c, 1 - alpha / A);
    }
    void lowpass(double sr, double hz, double q = 0.70710678) {
        const double w = 2 * kPi * std::min(hz, sr * 0.49) / sr, alpha = std::sin(w) / (2 * q), c = std::cos(w);
        set((1 - c) / 2, 1 - c, (1 - c) / 2, 1 + alpha, -2 * c, 1 - alpha);
    }
    void highpass(double sr, double hz, double q = 0.70710678) {
        const double w = 2 * kPi * std::min(hz, sr * 0.49) / sr, alpha = std::sin(w) / (2 * q), c = std::cos(w);
        set((1 + c) / 2, -(1 + c), (1 + c) / 2, 1 + alpha, -2 * c, 1 - alpha);
    }
    void lowShelf(double sr, double hz, double db) {
        const double A = std::pow(10.0, db / 40.0), w = 2 * kPi * hz / sr, c = std::cos(w), s = std::sin(w);
        const double alpha = s / 2 * std::sqrt(2.0), k = 2 * std::sqrt(A) * alpha;
        set(A * ((A + 1) - (A - 1) * c + k), 2 * A * ((A - 1) - (A + 1) * c), A * ((A + 1) - (A - 1) * c - k),
            (A + 1) + (A - 1) * c + k, -2 * ((A - 1) + (A + 1) * c), (A + 1) + (A - 1) * c - k);
    }
    void highShelf(double sr, double hz, double db) {
        const double A = std::pow(10.0, db / 40.0), w = 2 * kPi * hz / sr, c = std::cos(w), s = std::sin(w);
        const double alpha = s / 2 * std::sqrt(2.0), k = 2 * std::sqrt(A) * alpha;
        set(A * ((A + 1) + (A - 1) * c + k), -2 * A * ((A - 1) + (A + 1) * c), A * ((A + 1) + (A - 1) * c - k),
            (A + 1) - (A - 1) * c + k, 2 * ((A - 1) - (A + 1) * c), (A + 1) - (A - 1) * c - k);
    }
};

/// Linkwitz-Riley 4th order split: two Butterworth pairs. low + high sums back flat in magnitude.
struct Crossover {
    Biquad lp[2], hp[2];
    void set(double sr, double hz) {
        for (auto& f : lp) f.lowpass(sr, hz);
        for (auto& f : hp) f.highpass(sr, hz);
    }
    void reset() {
        for (auto& f : lp) f.reset();
        for (auto& f : hp) f.reset();
    }
    void split(float in, float& low, float& high) {
        low = lp[1].run(lp[0].run(in));
        high = hp[1].run(hp[0].run(in));
    }
};

/// A delay line with a fractional read.
struct DelayLine {
    std::vector<float> buf;
    size_t pos = 0;
    void resize(size_t n) {
        buf.assign(std::max<size_t>(n, 4), 0.0f);
        pos = 0;
    }
    void reset() {
        std::fill(buf.begin(), buf.end(), 0.0f);
        pos = 0;
    }
    void push(float x) {
        buf[pos] = x;
        if (++pos == buf.size()) pos = 0;
    }
    /// The sample written `delay` samples ago (1 = the last one).
    float read(double delay) const {
        const double d = std::clamp(delay, 1.0, static_cast<double>(buf.size() - 2));
        const size_t whole = static_cast<size_t>(d);
        const float frac = static_cast<float>(d - whole);
        const size_t n = buf.size();
        const float a = buf[(pos + n - whole) % n];
        const float b = buf[(pos + n - whole - 1) % n];
        return a + (b - a) * frac;
    }
    float readInt(size_t delay) const {
        const size_t n = buf.size();
        return buf[(pos + n - std::clamp<size_t>(delay, 1, n - 1)) % n];
    }
};

void meter(std::atomic<float>& m, const float* l, const float* r, int n) {
    float peak = 0.0f;
    for (int i = 0; i < n; ++i) peak = std::max({peak, std::abs(l[i]), std::abs(r[i])});
    m.store(std::max(peak, m.load(std::memory_order_relaxed) * 0.9f), std::memory_order_relaxed);
}

// ---- Reverb: an 8-line feedback delay network ---------------------------------------------------

class Reverb final : public Effect {
public:
    void prepare(const Context& c) override {
        m_sr = c.sampleRate;
        const double scale = m_sr / 48000.0;
        // Lengths with no common factor, so the echoes do not line up; room for "size" 2x.
        static constexpr std::array<int, 8> base{1557, 1617, 1491, 1422, 1277, 1356, 1188, 1116};
        for (size_t i = 0; i < 8; ++i) {
            m_lines[i].resize(static_cast<size_t>(base[i] * scale * 2.2) + 8);
            m_baseLen[i] = base[i] * scale;
        }
        static constexpr std::array<int, 4> diff{142, 107, 379, 277};
        for (size_t i = 0; i < 4; ++i) {
            m_diffusers[i].resize(static_cast<size_t>(diff[i] * scale) + 4);
            m_diffLen[i] = static_cast<size_t>(diff[i] * scale);
        }
        m_pre.resize(static_cast<size_t>(0.25 * m_sr) + 8);
        update();
        reset();
    }
    void reset() override {
        for (auto& l : m_lines) l.reset();
        for (auto& d : m_diffusers) d.reset();
        m_pre.reset();
        m_damp.fill(0.0);
        m_lowcutL.reset();
        m_lowcutR.reset();
    }
    void setParam(const std::string& id, double v) override {
        if (id == "mix") m_mix = v / 100.0;
        else if (id == "predelay") m_predelayMs = v;
        else if (id == "size") m_size = v / 100.0;
        else if (id == "decay") m_decay = v;
        else if (id == "damping") m_dampAmount = v / 100.0;
        else if (id == "lowcut") m_lowcutHz = v;
        else if (id == "width") m_width = v / 100.0;
        if (m_sr > 0) update();
    }
    double tailSeconds() const override { return m_mix <= 0.0 ? 0.0 : std::min(12.0, m_decay * 1.3 + m_predelayMs / 1000.0); }

    void process(float* left, float* right, int frames) override {
        meter(meterIn, left, right, frames);
        if (m_mix <= 0.0) {
            meter(meterOut, left, right, frames);
            return;
        }
        const double dry = std::cos(m_mix * kPi / 2), wet = std::sin(m_mix * kPi / 2);
        for (int i = 0; i < frames; ++i) {
            const float in = 0.5f * (left[i] + right[i]);
            m_pre.push(in);
            float x = m_predelay > 1.0 ? m_pre.read(m_predelay) : in;
            // Input diffusion: four allpasses smear the attack into a cloud.
            for (size_t d = 0; d < 4; ++d) {
                const float delayed = m_diffusers[d].readInt(m_diffLen[d]);
                const float v = x + 0.6f * delayed;
                m_diffusers[d].push(v);
                x = delayed - 0.6f * v;
            }
            // Read the lines, mix them through a Householder matrix (energy stays the same), feed back.
            std::array<double, 8> out{};
            double sum = 0.0;
            for (size_t k = 0; k < 8; ++k) {
                out[k] = m_lines[k].readInt(m_len[k]);
                sum += out[k];
            }
            const double house = sum * (2.0 / 8.0);
            for (size_t k = 0; k < 8; ++k) {
                double fb = (out[k] - house) * m_gain[k];
                m_damp[k] += m_dampCoef * (fb - m_damp[k]); // high frequencies die sooner
                fb = m_damp[k];
                m_lines[k].push(static_cast<float>(fb + x * 0.35));
            }
            float wl = static_cast<float>((out[0] + out[2] + out[4] + out[6]) * 0.5);
            float wr = static_cast<float>((out[1] + out[3] + out[5] + out[7]) * 0.5);
            const float mid = 0.5f * (wl + wr), side = 0.5f * (wl - wr) * static_cast<float>(m_width);
            wl = m_lowcutL.run(mid + side);
            wr = m_lowcutR.run(mid - side);
            left[i] = static_cast<float>(left[i] * dry + wl * wet);
            right[i] = static_cast<float>(right[i] * dry + wr * wet);
        }
        meter(meterOut, left, right, frames);
    }

private:
    void update() {
        const double scale = 0.5 + 1.5 * m_size;
        for (size_t k = 0; k < 8; ++k) {
            m_len[k] = std::clamp<size_t>(static_cast<size_t>(m_baseLen[k] * scale), 16, m_lines[k].buf.size() - 2);
            // Gain for a 60 dB fall in `decay` seconds over this line's length.
            m_gain[k] = std::pow(10.0, -3.0 * m_len[k] / (m_sr * std::max(0.1, m_decay)));
        }
        m_dampCoef = 1.0 - 0.85 * m_dampAmount;
        m_predelay = m_predelayMs * 0.001 * m_sr;
        m_lowcutL.highpass(m_sr, std::max(10.0, m_lowcutHz));
        m_lowcutR.highpass(m_sr, std::max(10.0, m_lowcutHz));
    }

    double m_sr = 0;
    std::array<DelayLine, 8> m_lines;
    std::array<double, 8> m_baseLen{}, m_gain{}, m_damp{};
    std::array<size_t, 8> m_len{};
    std::array<DelayLine, 4> m_diffusers;
    std::array<size_t, 4> m_diffLen{};
    DelayLine m_pre;
    Biquad m_lowcutL, m_lowcutR;
    double m_mix = 0.25, m_predelayMs = 20, m_size = 0.6, m_decay = 2.2, m_dampAmount = 0.5, m_lowcutHz = 150, m_width = 1.0;
    double m_dampCoef = 0.5, m_predelay = 0;
};

// ---- Delay ---------------------------------------------------------------------------------------

class Delay final : public Effect {
public:
    void prepare(const Context& c) override {
        m_sr = c.sampleRate;
        m_tempo = c.tempo;
        m_l.resize(static_cast<size_t>(2.1 * m_sr));
        m_r.resize(static_cast<size_t>(2.1 * m_sr));
        update();
        reset();
    }
    void reset() override {
        m_l.reset();
        m_r.reset();
        for (auto* f : {&m_hpL, &m_hpR, &m_lpL, &m_lpR}) f->reset();
    }
    void setParam(const std::string& id, double v) override {
        if (id == "time") m_timeMs = v;
        else if (id == "sync") m_sync = static_cast<int>(std::lround(v));
        else if (id == "feedback") m_feedback = v / 100.0;
        else if (id == "pingpong") m_pingpong = v >= 0.5;
        else if (id == "lowcut") m_lowcut = v;
        else if (id == "highcut") m_highcut = v;
        else if (id == "mix") m_mix = v / 100.0;
        if (m_sr > 0) update();
    }
    double tailSeconds() const override {
        if (m_mix <= 0.0) return 0.0;
        const double repeats = m_feedback > 0.01 ? std::log(0.001) / std::log(m_feedback) : 1.0;
        return std::min(12.0, (repeats + 1.0) * m_delay / m_sr);
    }
    void process(float* left, float* right, int frames) override {
        meter(meterIn, left, right, frames);
        if (m_mix <= 0.0) {
            meter(meterOut, left, right, frames);
            return;
        }
        const float wet = static_cast<float>(m_mix), dry = static_cast<float>(1.0 - 0.5 * m_mix);
        const float fb = static_cast<float>(m_feedback);
        for (int i = 0; i < frames; ++i) {
            const float dl = m_l.read(m_delay), dr = m_r.read(m_delay);
            const float tl = m_lpL.run(m_hpL.run(dl)), tr = m_lpR.run(m_hpR.run(dr));
            if (m_pingpong) {
                // The first echo goes left, the next right, and so on.
                m_l.push(0.5f * (left[i] + right[i]) + tr * fb);
                m_r.push(tl * fb);
            } else {
                m_l.push(left[i] + tl * fb);
                m_r.push(right[i] + tr * fb);
            }
            left[i] = left[i] * dry + dl * wet;
            right[i] = right[i] * dry + dr * wet;
        }
        meter(meterOut, left, right, frames);
    }

private:
    void update() {
        static constexpr double beats[] = {0, 1.0 / 4, 1.0 / 3, 3.0 / 8, 1.0 / 2, 2.0 / 3, 3.0 / 4, 1.0, 1.5, 2.0};
        const double ms = m_sync > 0 && m_sync < 10 ? 60000.0 / std::max(20.0, m_tempo) * beats[m_sync] : m_timeMs;
        m_delay = std::clamp(ms * 0.001 * m_sr, 2.0, 2.0 * m_sr);
        m_hpL.highpass(m_sr, m_lowcut);
        m_hpR.highpass(m_sr, m_lowcut);
        m_lpL.lowpass(m_sr, m_highcut);
        m_lpR.lowpass(m_sr, m_highcut);
    }
    double m_sr = 0, m_tempo = 120;
    DelayLine m_l, m_r;
    Biquad m_hpL, m_hpR, m_lpL, m_lpR;
    double m_timeMs = 350, m_feedback = 0.35, m_lowcut = 120, m_highcut = 6000, m_mix = 0.25, m_delay = 1000;
    int m_sync = 0;
    bool m_pingpong = false;
};

// ---- Vocal tuning: pitch detection and correction to a scale ------------------------------------

class Tuner final : public Effect {
public:
    void prepare(const Context& c) override {
        m_sr = c.sampleRate;
        // The analysis runs at half the rate (a voice has no pitch above 1.2 kHz): a quarter of the
        // work, on a 40 ms window every 10 ms.
        m_ar = m_sr / 2.0;
        m_window = static_cast<int>(0.040 * m_ar);
        m_hop = static_cast<int>(0.010 * m_ar);
        m_decim.lowpass(m_sr, 4000.0);
        m_ring.assign(static_cast<size_t>(m_window) * 2, 0.0f);
        m_diff.assign(static_cast<size_t>(m_window / 2) + 2, 0.0f);
        m_raw.assign(m_diff.size(), 0.0f);
        m_grain = static_cast<int>(0.030 * m_sr);
        m_shiftL.resize(static_cast<size_t>(m_grain) * 3);
        m_shiftR.resize(static_cast<size_t>(m_grain) * 3);
        reset();
    }
    void reset() override {
        std::fill(m_ring.begin(), m_ring.end(), 0.0f);
        m_ringPos = 0;
        m_sinceHop = 0;
        m_odd = false;
        m_decim.reset();
        m_ratio = m_targetRatio = 1.0;
        m_phase = 0.0;
        m_shiftL.reset();
        m_shiftR.reset();
        m_lastMidi = -1.0;
    }
    void setParam(const std::string& id, double v) override {
        if (id == "amount") m_amount = v / 100.0;
        else if (id == "speed") m_speedMs = v;
        else if (id == "key") m_key = static_cast<int>(std::lround(v));
        else if (id == "scale") m_scale = static_cast<int>(std::lround(v));
        else if (id == "mix") m_mix = v / 100.0;
    }
    void process(float* left, float* right, int frames) override {
        meter(meterIn, left, right, frames);
        if (m_amount <= 0.0 || m_mix <= 0.0) {
            meter(meterOut, left, right, frames);
            return;
        }
        const double smooth = onePole(std::max(0.5, m_speedMs), m_sr);
        float reduction = 0.0f;
        for (int i = 0; i < frames; ++i) {
            const float mono = m_decim.run(0.5f * (left[i] + right[i]));
            m_odd = !m_odd;
            if (m_odd) { // every other sample goes to the analysis
                m_ring[static_cast<size_t>(m_ringPos)] = mono;
                m_ring[static_cast<size_t>(m_ringPos + m_window)] = mono; // a straight copy for the analysis
                if (++m_ringPos == m_window) m_ringPos = 0;
                if (++m_sinceHop >= m_hop) {
                    m_sinceHop = 0;
                    analyse();
                }
            }
            m_ratio += smooth * (m_targetRatio - m_ratio);
            reduction = static_cast<float>(1200.0 * std::log2(m_ratio));
            // Two read heads half a grain apart, each fading in and out (Hann): the sound is read
            // faster or slower than it is written, which moves the pitch without changing the time.
            m_shiftL.push(left[i]);
            m_shiftR.push(right[i]);
            m_phase += (1.0 - m_ratio) / m_grain;
            m_phase -= std::floor(m_phase);
            const double p2 = m_phase + 0.5 - std::floor(m_phase + 0.5);
            const double d1 = 2.0 + m_phase * m_grain, d2 = 2.0 + p2 * m_grain;
            const float w1 = static_cast<float>(0.5 - 0.5 * std::cos(2 * kPi * m_phase));
            const float w2 = 1.0f - w1;
            const float sl = m_shiftL.read(d1) * w1 + m_shiftL.read(d2) * w2;
            const float sr = m_shiftR.read(d1) * w1 + m_shiftR.read(d2) * w2;
            const float mix = static_cast<float>(m_mix);
            left[i] = left[i] * (1.0f - mix) + sl * mix;
            right[i] = right[i] * (1.0f - mix) + sr * mix;
        }
        meterReductionDb.store(reduction, std::memory_order_relaxed); // here: the correction, in cents
        meter(meterOut, left, right, frames);
    }

private:
    /// YIN on the last window: the period whose difference function dips first below the threshold.
    void analyse() {
        const int half = m_window / 2;
        const float* x = m_ring.data() + m_ringPos; // oldest sample first, thanks to the copy
        double energy = 0.0;
        for (int j = 0; j < m_window; ++j) energy += double(x[j]) * x[j];
        if (energy / m_window < 1e-6) { // silence: let go slowly
            m_targetRatio = 1.0;
            return;
        }
        const int minLag = static_cast<int>(m_ar / 1200.0), maxLag = std::min(half, static_cast<int>(m_ar / 60.0));
        double running = 0.0;
        int found = -1;
        for (int lag = 1; lag <= maxLag; ++lag) {
            double d = 0.0;
            for (int j = 0; j < half; ++j) {
                const double v = double(x[j]) - x[j + lag];
                d += v * v;
            }
            running += d;
            const double cmnd = running > 0 ? d * lag / running : 1.0;
            m_diff[static_cast<size_t>(lag)] = static_cast<float>(cmnd);
            m_raw[static_cast<size_t>(lag)] = static_cast<float>(d);
            if (found < 0) {
                if (lag > minLag && cmnd < 0.15) found = lag;
            } else if (cmnd > m_diff[static_cast<size_t>(lag - 1)]) {
                found = lag - 1; // the bottom of the dip; this lag, one past it, is filled in too
                break;
            } else if (lag == maxLag) {
                found = lag;
            }
        }
        if (found < 0) {
            m_targetRatio += (1.0 - m_targetRatio) * 0.2; // unvoiced: no correction
            return;
        }
        // Parabolic interpolation around the dip, on the plain difference (the normalised one is
        // tilted, which would put the dip a little early and the pitch a few cents sharp).
        double lag = found;
        if (found > 1 && found < maxLag) {
            const double a = m_raw[static_cast<size_t>(found - 1)], b = m_raw[static_cast<size_t>(found)], c = m_raw[static_cast<size_t>(found + 1)];
            const double den = a - 2 * b + c;
            if (std::abs(den) > 1e-9) lag += 0.5 * (a - c) / den;
        }
        const double hz = m_ar / lag;
        const double midi = 69.0 + 12.0 * std::log2(hz / 440.0);
        const double target = nearestInScale(midi);
        const double cents = (target - midi) * 100.0 * m_amount;
        m_targetRatio = std::pow(2.0, cents / 1200.0);
        m_lastMidi = midi;
    }
    double nearestInScale(double midi) const {
        static constexpr bool major[12] = {1, 0, 1, 0, 1, 1, 0, 1, 0, 1, 0, 1};
        static constexpr bool minor[12] = {1, 0, 1, 1, 0, 1, 0, 1, 1, 0, 1, 0};
        double best = std::round(midi), bestDist = 1e9;
        for (int n = static_cast<int>(std::floor(midi)) - 2; n <= static_cast<int>(std::ceil(midi)) + 2; ++n) {
            const int degree = ((n - m_key) % 12 + 12) % 12;
            if (m_scale == 1 && !major[degree]) continue;
            if (m_scale == 2 && !minor[degree]) continue;
            const double dist = std::abs(n - midi);
            if (dist < bestDist) bestDist = dist, best = n;
        }
        return best;
    }

    double m_sr = 0, m_ar = 0;
    Biquad m_decim;
    bool m_odd = false;
    int m_window = 0, m_hop = 0, m_grain = 0, m_ringPos = 0, m_sinceHop = 0;
    std::vector<float> m_ring, m_diff, m_raw;
    DelayLine m_shiftL, m_shiftR;
    double m_ratio = 1.0, m_targetRatio = 1.0, m_phase = 0.0, m_lastMidi = -1.0;
    double m_amount = 1.0, m_speedMs = 40.0, m_mix = 1.0;
    int m_key = 0, m_scale = 0;
};

// ---- 31-band graphic EQ ----------------------------------------------------------------------------

class Eq31 final : public Effect {
public:
    void prepare(const Context& c) override {
        m_sr = c.sampleRate;
        update();
        reset();
    }
    void reset() override {
        for (auto& b : m_l) b.reset();
        for (auto& b : m_r) b.reset();
    }
    void setParam(const std::string& id, double v) override {
        if (id == "output") m_output = v;
        else if (id.size() > 1 && id[0] == 'g') {
            const int band = std::atoi(id.c_str() + 1);
            if (band >= 0 && band < 31) m_gain[static_cast<size_t>(band)] = v;
        }
        if (m_sr > 0) update();
    }
    void process(float* left, float* right, int frames) override {
        meter(meterIn, left, right, frames);
        // Only the bands that do something are run.
        for (size_t k = 0; k < m_active.size(); ++k) {
            Biquad& bl = m_l[m_active[k]];
            Biquad& br = m_r[m_active[k]];
            for (int i = 0; i < frames; ++i) {
                left[i] = bl.run(left[i]);
                right[i] = br.run(right[i]);
            }
        }
        if (m_outGain != 1.0f) {
            for (int i = 0; i < frames; ++i) {
                left[i] *= m_outGain;
                right[i] *= m_outGain;
            }
        }
        meter(meterOut, left, right, frames);
    }

private:
    void update() {
        m_active.clear();
        const auto& f = eq31Frequencies();
        for (size_t k = 0; k < 31; ++k) {
            if (std::abs(m_gain[k]) < 0.05 || f[k] > m_sr * 0.45) continue;
            m_l[k].peaking(m_sr, f[k], 4.32, m_gain[k]); // third-octave bandwidth
            m_r[k].peaking(m_sr, f[k], 4.32, m_gain[k]);
            m_active.push_back(k);
        }
        m_outGain = static_cast<float>(dbToGain(m_output));
    }
    double m_sr = 0;
    std::array<double, 31> m_gain{};
    std::array<Biquad, 31> m_l, m_r;
    std::vector<size_t> m_active;
    double m_output = 0.0;
    float m_outGain = 1.0f;
};

// ---- Compressor ------------------------------------------------------------------------------------

/// Gain computer with a soft knee, in dB.
double compressDb(double inDb, double threshold, double ratio, double knee) {
    const double over = inDb - threshold;
    if (knee > 0.0 && std::abs(over) <= knee / 2) return (1.0 / ratio - 1.0) * (over + knee / 2) * (over + knee / 2) / (2 * knee);
    if (over <= 0.0) return 0.0;
    return over * (1.0 / ratio - 1.0);
}

struct Envelope {
    double env = -120.0, attack = 0, release = 0;
    void set(double sr, double attackMs, double releaseMs) {
        attack = onePole(attackMs, sr);
        release = onePole(releaseMs, sr);
    }
    double follow(double db) {
        env += (db > env ? attack : release) * (db - env);
        return env;
    }
};

class Compressor final : public Effect {
public:
    void prepare(const Context& c) override {
        m_sr = c.sampleRate;
        m_env.set(m_sr, m_attack, m_release);
        reset();
    }
    void reset() override { m_env.env = -120.0; }
    void setParam(const std::string& id, double v) override {
        if (id == "threshold") m_threshold = v;
        else if (id == "ratio") m_ratio = std::max(1.0, v);
        else if (id == "attack") m_attack = v;
        else if (id == "release") m_release = v;
        else if (id == "knee") m_knee = v;
        else if (id == "makeup") m_makeup = v;
        else if (id == "mix") m_mix = v / 100.0;
        if (m_sr > 0) m_env.set(m_sr, m_attack, m_release);
    }
    void process(float* left, float* right, int frames) override {
        meter(meterIn, left, right, frames);
        const double makeup = dbToGain(m_makeup);
        double most = 0.0;
        for (int i = 0; i < frames; ++i) {
            // Stereo linked: the louder side decides, so the image does not move.
            const double level = gainToDb(std::max(std::abs(left[i]), std::abs(right[i])));
            const double reduce = compressDb(m_env.follow(level), m_threshold, m_ratio, m_knee);
            most = std::min(most, reduce);
            const float g = static_cast<float>(dbToGain(reduce) * makeup);
            const float mix = static_cast<float>(m_mix);
            left[i] = left[i] * (1.0f - mix + mix * g);
            right[i] = right[i] * (1.0f - mix + mix * g);
        }
        meterReductionDb.store(static_cast<float>(-most), std::memory_order_relaxed);
        meter(meterOut, left, right, frames);
    }

private:
    double m_sr = 0;
    Envelope m_env;
    double m_threshold = -18, m_ratio = 4, m_attack = 10, m_release = 120, m_knee = 6, m_makeup = 0, m_mix = 1.0;
};

// ---- Multiband compressor (three bands) -----------------------------------------------------------

class MultibandCompressor final : public Effect {
public:
    void prepare(const Context& c) override {
        m_sr = c.sampleRate;
        update();
        reset();
    }
    void reset() override {
        for (auto& x : m_xLow) x.reset();
        for (auto& x : m_xHigh) x.reset();
        for (auto& e : m_env) e.env = -120.0;
    }
    void setParam(const std::string& id, double v) override {
        if (id == "xlow") m_xlowHz = v;
        else if (id == "xhigh") m_xhighHz = v;
        else if (id == "attack") m_attack = v;
        else if (id == "release") m_release = v;
        else if (id == "mix") m_mix = v / 100.0;
        else {
            static const char* const bands[] = {"low", "mid", "high"};
            for (size_t b = 0; b < 3; ++b) {
                const std::string p = bands[b];
                if (id == p + "Thr") m_thr[b] = v;
                else if (id == p + "Ratio") m_ratio[b] = std::max(1.0, v);
                else if (id == p + "Gain") m_gain[b] = v;
            }
        }
        if (m_sr > 0) update();
    }
    void process(float* left, float* right, int frames) override {
        meter(meterIn, left, right, frames);
        const float mix = static_cast<float>(m_mix);
        double most = 0.0;
        for (int i = 0; i < frames; ++i) {
            float band[2][3];
            const float in[2] = {left[i], right[i]};
            for (int ch = 0; ch < 2; ++ch) {
                float low, rest, mid, high;
                m_xLow[ch].split(in[ch], low, rest);
                m_xHigh[ch].split(rest, mid, high);
                band[ch][0] = low;
                band[ch][1] = mid;
                band[ch][2] = high;
            }
            float out[2] = {0.0f, 0.0f};
            for (size_t b = 0; b < 3; ++b) {
                const double level = gainToDb(std::max(std::abs(band[0][b]), std::abs(band[1][b])));
                const double reduce = compressDb(m_env[b].follow(level), m_thr[b], m_ratio[b], 6.0);
                most = std::min(most, reduce);
                const float g = static_cast<float>(dbToGain(reduce + m_gain[b]));
                out[0] += band[0][b] * g;
                out[1] += band[1][b] * g;
            }
            left[i] = left[i] * (1.0f - mix) + out[0] * mix;
            right[i] = right[i] * (1.0f - mix) + out[1] * mix;
        }
        meterReductionDb.store(static_cast<float>(-most), std::memory_order_relaxed);
        meter(meterOut, left, right, frames);
    }

private:
    void update() {
        const double lo = std::clamp(m_xlowHz, 40.0, m_sr * 0.2), hi = std::clamp(m_xhighHz, lo * 1.5, m_sr * 0.45);
        for (auto& x : m_xLow) x.set(m_sr, lo);
        for (auto& x : m_xHigh) x.set(m_sr, hi);
        for (auto& e : m_env) e.set(m_sr, m_attack, m_release);
    }
    double m_sr = 0;
    Crossover m_xLow[2], m_xHigh[2];
    Envelope m_env[3];
    double m_thr[3] = {-24, -20, -22}, m_ratio[3] = {3, 2.5, 3}, m_gain[3] = {0, 0, 0};
    double m_xlowHz = 250, m_xhighHz = 3500, m_attack = 8, m_release = 150, m_mix = 1.0;
};

// ---- Saturation (2x oversampled) -------------------------------------------------------------------

class Saturation final : public Effect {
public:
    void prepare(const Context& c) override {
        m_sr = c.sampleRate;
        update();
        reset();
    }
    void reset() override {
        for (auto* f : {&m_upL, &m_upR, &m_downL, &m_downR, &m_upL2, &m_upR2, &m_downL2, &m_downR2, &m_toneL, &m_toneR}) f->reset();
        m_dcL = m_dcR = 0.0;
    }
    void setParam(const std::string& id, double v) override {
        if (id == "drive") m_drive = v;
        else if (id == "type") m_type = static_cast<int>(std::lround(v));
        else if (id == "tone") m_tone = v;
        else if (id == "mix") m_mix = v / 100.0;
        else if (id == "output") m_output = v;
        if (m_sr > 0) update();
    }
    void process(float* left, float* right, int frames) override {
        meter(meterIn, left, right, frames);
        if (m_mix <= 0.0) {
            meter(meterOut, left, right, frames);
            return;
        }
        const float mix = static_cast<float>(m_mix);
        for (int i = 0; i < frames; ++i) {
            left[i] = left[i] * (1.0f - mix) + channel(left[i], m_upL, m_upL2, m_downL, m_downL2, m_toneL, m_dcL) * mix;
            right[i] = right[i] * (1.0f - mix) + channel(right[i], m_upR, m_upR2, m_downR, m_downR2, m_toneR, m_dcR) * mix;
        }
        meter(meterOut, left, right, frames);
    }

private:
    float shape(float x) const {
        switch (m_type) {
        case 1: { // tube: asymmetric, even harmonics
            const float y = x >= 0 ? std::tanh(x) : std::tanh(0.7f * x) / 0.7f * 0.85f;
            return y;
        }
        case 2: // soft clip (cubic), harder edge
            return std::abs(x) >= 1.0f ? (x > 0 ? 2.0f / 3.0f : -2.0f / 3.0f) : x - x * x * x / 3.0f;
        default: // tape: tanh
            return std::tanh(x);
        }
    }
    float channel(float x, Biquad& up, Biquad& up2, Biquad& down, Biquad& down2, Biquad& tone, double& dc) {
        // 2x: each input sample becomes two (zero-stuffed, low-passed), each is shaped, and the pair
        // is low-passed back before keeping one. The aliasing of the harmonics stays out of hearing.
        const float g = m_driveGain;
        const float a = up2.run(up.run(2.0f * x)) * g;
        const float b = up2.run(up.run(0.0f)) * g;
        const float sa = shape(a), sb = shape(b);
        down2.run(down.run(sa));
        float y = down2.run(down.run(sb));
        // Asymmetric shapes leave a DC offset: a gentle high-pass takes it away.
        dc += 0.0005 * (y - dc);
        y = static_cast<float>(y - dc);
        y = tone.run(y);
        return y * m_outGain;
    }
    void update() {
        const double sr2 = m_sr * 2.0, cut = std::min(20000.0, m_sr * 0.45);
        for (auto* f : {&m_upL, &m_upR, &m_downL, &m_downR}) f->lowpass(sr2, cut, 0.54);
        for (auto* f : {&m_upL2, &m_upR2, &m_downL2, &m_downR2}) f->lowpass(sr2, cut, 1.31);
        // Tone: a tilt around 1 kHz.
        const double tilt = m_tone / 100.0 * 6.0;
        m_toneL.highShelf(m_sr, 1000.0, tilt);
        m_toneR.highShelf(m_sr, 1000.0, tilt);
        m_driveGain = static_cast<float>(dbToGain(m_drive));
        // Louder input, louder output: the output knob, minus roughly what the drive added.
        m_outGain = static_cast<float>(dbToGain(m_output - m_drive * 0.45));
    }
    double m_sr = 0;
    Biquad m_upL, m_upR, m_downL, m_downR, m_upL2, m_upR2, m_downL2, m_downR2, m_toneL, m_toneR;
    double m_dcL = 0, m_dcR = 0;
    double m_drive = 12, m_tone = 0, m_mix = 1.0, m_output = 0;
    int m_type = 0;
    float m_driveGain = 1.0f, m_outGain = 1.0f;
};

// ---- Vinyl -----------------------------------------------------------------------------------------

class Vinyl final : public Effect {
public:
    void prepare(const Context& c) override {
        m_sr = c.sampleRate;
        m_wowL.resize(static_cast<size_t>(0.05 * m_sr));
        m_wowR.resize(static_cast<size_t>(0.05 * m_sr));
        update();
        reset();
    }
    void reset() override {
        m_wowL.reset();
        m_wowR.reset();
        for (auto* f : {&m_hpL, &m_hpR, &m_lpL, &m_lpR, &m_hissLp, &m_crackleLp}) f->reset();
        m_rng = Random{};
        m_t = 0.0;
        m_click = 0.0f;
    }
    void setParam(const std::string& id, double v) override {
        if (id == "crackle") m_crackle = v / 100.0;
        else if (id == "hiss") m_hiss = v / 100.0;
        else if (id == "wow") m_wow = v / 100.0;
        else if (id == "flutter") m_flutter = v / 100.0;
        else if (id == "bandwidth") m_bandwidth = v;
        else if (id == "mono") m_mono = v / 100.0;
        else if (id == "mix") m_mix = v / 100.0;
        if (m_sr > 0) update();
    }
    void process(float* left, float* right, int frames) override {
        meter(meterIn, left, right, frames);
        if (m_mix <= 0.0) {
            meter(meterOut, left, right, frames);
            return;
        }
        const float mix = static_cast<float>(m_mix);
        const double base = 0.012 * m_sr; // the heads sit 12 ms back, room to move both ways
        for (int i = 0; i < frames; ++i) {
            // Wow (slow, ~0.55 Hz) and flutter (fast, ~6 Hz) move the read point: the pitch wavers.
            m_t += 1.0 / m_sr;
            const double mod = m_wow * 0.0025 * m_sr * std::sin(2 * kPi * 0.55 * m_t) +
                               m_flutter * 0.0003 * m_sr * std::sin(2 * kPi * 6.1 * m_t + 0.7 * std::sin(2 * kPi * 0.3 * m_t));
            m_wowL.push(left[i]);
            m_wowR.push(right[i]);
            float l = m_wowL.read(base + mod), r = m_wowR.read(base + mod);
            const float m = 0.5f * (l + r);
            l = l + (m - l) * static_cast<float>(m_mono);
            r = r + (m - r) * static_cast<float>(m_mono);
            l = m_lpL.run(m_hpL.run(l));
            r = m_lpR.run(m_hpR.run(r));
            // Crackle: rare clicks of random size, each a short decaying burst.
            if (m_crackle > 0.0 && (m_rng.next() * 0.5f + 0.5f) < m_crackle * 0.0006f) m_click = m_rng.next() * static_cast<float>(0.25 + 0.5 * m_crackle);
            const float click = m_crackleLp.run(m_click * (m_rng.next() * 0.5f + 0.5f));
            m_click *= 0.82f;
            const float hiss = m_hissLp.run(m_rng.next()) * static_cast<float>(m_hiss * 0.02);
            l += click + hiss;
            r += click * 0.9f + hiss;
            left[i] = left[i] * (1.0f - mix) + l * mix;
            right[i] = right[i] * (1.0f - mix) + r * mix;
        }
        meter(meterOut, left, right, frames);
    }

private:
    void update() {
        m_hpL.highpass(m_sr, 45.0);
        m_hpR.highpass(m_sr, 45.0);
        m_lpL.lowpass(m_sr, m_bandwidth);
        m_lpR.lowpass(m_sr, m_bandwidth);
        m_hissLp.lowpass(m_sr, 7000.0);
        m_crackleLp.lowpass(m_sr, 3500.0);
    }
    double m_sr = 0, m_t = 0;
    DelayLine m_wowL, m_wowR;
    Biquad m_hpL, m_hpR, m_lpL, m_lpR, m_hissLp, m_crackleLp;
    Random m_rng;
    float m_click = 0.0f;
    double m_crackle = 0.3, m_hiss = 0.2, m_wow = 0.3, m_flutter = 0.2, m_bandwidth = 9000, m_mono = 0.3, m_mix = 1.0;
};

// ---- Stereo widener --------------------------------------------------------------------------------

class Widener final : public Effect {
public:
    void prepare(const Context& c) override {
        m_sr = c.sampleRate;
        m_decorr.resize(static_cast<size_t>(0.04 * m_sr));
        update();
        reset();
    }
    void reset() override {
        m_decorr.reset();
        for (auto* f : {&m_bassL, &m_bassR, &m_sideHp}) f->reset();
    }
    void setParam(const std::string& id, double v) override {
        if (id == "width") m_width = v / 100.0;
        else if (id == "spread") m_spread = v / 100.0;
        else if (id == "time") m_timeMs = v;
        else if (id == "bassmono") m_bassHz = v;
        if (m_sr > 0) update();
    }
    void process(float* left, float* right, int frames) override {
        meter(meterIn, left, right, frames);
        for (int i = 0; i < frames; ++i) {
            const float mid = 0.5f * (left[i] + right[i]);
            float side = 0.5f * (left[i] - right[i]) * static_cast<float>(m_width);
            // A mono voice has no side to widen: a delayed copy, added to one side and taken from the
            // other, makes one that cancels out again when the song is heard in mono.
            m_decorr.push(mid);
            if (m_spread > 0.0) side += m_sideHp.run(m_decorr.read(m_delay)) * static_cast<float>(m_spread * 0.7);
            float l = mid + side, r = mid - side;
            if (m_bassHz > 20.0) {
                // Below the bass frequency, both sides are the same (low end stays centred).
                const float lowL = m_bassL.run(l), lowR = m_bassR.run(r);
                const float lowMid = 0.5f * (lowL + lowR);
                l = l - lowL + lowMid;
                r = r - lowR + lowMid;
            }
            left[i] = l;
            right[i] = r;
        }
        meter(meterOut, left, right, frames);
    }

private:
    void update() {
        m_delay = std::clamp(m_timeMs * 0.001 * m_sr, 1.0, double(m_decorr.buf.size() - 2));
        m_bassL.lowpass(m_sr, std::max(20.0, m_bassHz));
        m_bassR.lowpass(m_sr, std::max(20.0, m_bassHz));
        m_sideHp.highpass(m_sr, std::max(80.0, m_bassHz));
    }
    double m_sr = 0;
    DelayLine m_decorr;
    Biquad m_bassL, m_bassR, m_sideHp;
    double m_width = 1.5, m_spread = 0.4, m_timeMs = 14, m_bassHz = 150, m_delay = 600;
};

ParamInfo P(std::string id, std::string name, double min, double max, double def, std::string unit = {}, bool log = false) {
    ParamInfo p;
    p.id = std::move(id);
    p.name = std::move(name);
    p.min = min;
    p.max = max;
    p.def = def;
    p.unit = std::move(unit);
    p.logScale = log;
    return p;
}

ParamInfo Choice(std::string id, std::string name, std::vector<std::string> choices, int def) {
    ParamInfo p = P(std::move(id), std::move(name), 0, static_cast<double>(choices.size() - 1), def);
    p.choices = std::move(choices);
    return p;
}

} // namespace

const std::vector<double>& eq31Frequencies() {
    static const std::vector<double> f{20, 25, 31.5, 40, 50, 63, 80, 100, 125, 160, 200, 250, 315, 400, 500, 630,
                                       800, 1000, 1250, 1600, 2000, 2500, 3150, 4000, 5000, 6300, 8000, 10000, 12500, 16000, 20000};
    return f;
}

const std::vector<BuiltinInfo>& builtinEffects() {
    static const std::vector<BuiltinInfo> list = [] {
        std::vector<BuiltinInfo> v;
        v.push_back({"reverb", "Reverb", "A room around the voice: size, decay and how bright the tail is.",
                     {P("mix", "Mix", 0, 100, 25, "%"), P("predelay", "Pre-delay", 0, 200, 20, "ms"), P("size", "Size", 0, 100, 60, "%"),
                      P("decay", "Decay", 0.2, 10, 2.2, "s", true), P("damping", "Damping", 0, 100, 50, "%"),
                      P("lowcut", "Low cut", 20, 1000, 150, "Hz", true), P("width", "Width", 0, 100, 100, "%")}});
        v.push_back({"delay", "Delay", "Echoes, free or in time with the song, optionally bouncing left and right.",
                     {P("time", "Time", 1, 2000, 350, "ms", true),
                      Choice("sync", "Sync", {"Free", "1/16", "1/8T", "1/16.", "1/8", "1/4T", "1/8.", "1/4", "1/4.", "1/2"}, 0),
                      P("feedback", "Feedback", 0, 95, 35, "%"), Choice("pingpong", "Ping-pong", {"Off", "On"}, 0),
                      P("lowcut", "Low cut", 20, 2000, 120, "Hz", true), P("highcut", "High cut", 1000, 20000, 6000, "Hz", true),
                      P("mix", "Mix", 0, 100, 25, "%")}});
        v.push_back({"tune", "Vocal Tuning", "Pulls the pitch to the nearest note of a scale: gently, or hard and robotic at speed 0.",
                     {P("amount", "Amount", 0, 100, 100, "%"), P("speed", "Speed", 0, 400, 40, "ms"),
                      Choice("key", "Key", {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"}, 0),
                      Choice("scale", "Scale", {"Chromatic", "Major", "Minor"}, 0), P("mix", "Mix", 0, 100, 100, "%")}});
        {
            BuiltinInfo eq{"eq31", "31-Band EQ", "A graphic equalizer, one band per third of an octave from 20 Hz to 20 kHz.", {}};
            const auto& f = eq31Frequencies();
            for (size_t k = 0; k < f.size(); ++k) {
                const std::string name = f[k] >= 1000 ? (std::to_string(f[k] / 1000.0).substr(0, f[k] >= 10000 ? 4 : 3) + "k") : std::to_string(static_cast<int>(f[k]));
                std::string clean = name;
                if (clean.size() > 2 && clean.find('.') != std::string::npos && clean[clean.size() - 2] == '0') clean.erase(clean.size() - 3, 2);
                eq.params.push_back(P("g" + std::to_string(k), (f[k] == 31.5 ? "31.5" : clean), -12, 12, 0, "dB"));
            }
            eq.params.push_back(P("output", "Output", -12, 12, 0, "dB"));
            v.push_back(std::move(eq));
        }
        v.push_back({"comp", "Compressor", "Evens out the loud and soft parts.",
                     {P("threshold", "Threshold", -60, 0, -18, "dB"), P("ratio", "Ratio", 1, 20, 4, ":1", true),
                      P("attack", "Attack", 0.1, 100, 10, "ms", true), P("release", "Release", 10, 1000, 120, "ms", true),
                      P("knee", "Knee", 0, 24, 6, "dB"), P("makeup", "Makeup", 0, 24, 0, "dB"), P("mix", "Mix", 0, 100, 100, "%")}});
        v.push_back({"mbcomp", "Multiband Compressor", "Three compressors, one for the lows, one for the mids, one for the highs.",
                     {P("xlow", "Low / Mid", 60, 1000, 250, "Hz", true), P("xhigh", "Mid / High", 1000, 12000, 3500, "Hz", true),
                      P("lowThr", "Threshold", -60, 0, -24, "dB"), P("lowRatio", "Ratio", 1, 20, 3, ":1", true), P("lowGain", "Gain", -12, 12, 0, "dB"),
                      P("midThr", "Threshold", -60, 0, -20, "dB"), P("midRatio", "Ratio", 1, 20, 2.5, ":1", true), P("midGain", "Gain", -12, 12, 0, "dB"),
                      P("highThr", "Threshold", -60, 0, -22, "dB"), P("highRatio", "Ratio", 1, 20, 3, ":1", true), P("highGain", "Gain", -12, 12, 0, "dB"),
                      P("attack", "Attack", 0.1, 100, 8, "ms", true), P("release", "Release", 10, 1000, 150, "ms", true), P("mix", "Mix", 0, 100, 100, "%")}});
        v.push_back({"saturate", "Saturation", "Warmth and grit: tape, tube or a harder clip.",
                     {P("drive", "Drive", 0, 36, 12, "dB"), Choice("type", "Character", {"Tape", "Tube", "Clip"}, 0),
                      P("tone", "Tone", -100, 100, 0, "%"), P("mix", "Mix", 0, 100, 100, "%"), P("output", "Output", -24, 12, 0, "dB")}});
        v.push_back({"vinyl", "Vinyl", "An old record: crackle, hiss, wavering speed and a narrower band.",
                     {P("crackle", "Crackle", 0, 100, 30, "%"), P("hiss", "Hiss", 0, 100, 20, "%"), P("wow", "Wow", 0, 100, 30, "%"),
                      P("flutter", "Flutter", 0, 100, 20, "%"), P("bandwidth", "Bandwidth", 2000, 20000, 9000, "Hz", true),
                      P("mono", "Mono", 0, 100, 30, "%"), P("mix", "Mix", 0, 100, 100, "%")}});
        v.push_back({"widen", "Stereo Widener", "A wider voice that still sounds right in mono; the lows stay in the centre.",
                     {P("width", "Width", 0, 200, 150, "%"), P("spread", "Spread", 0, 100, 40, "%"), P("time", "Spread time", 1, 30, 14, "ms"),
                      P("bassmono", "Bass mono", 0, 500, 150, "Hz")}});
        return v;
    }();
    return list;
}

const BuiltinInfo* findBuiltin(const std::string& kind) {
    for (const auto& b : builtinEffects()) {
        if (b.kind == kind) return &b;
    }
    return nullptr;
}

std::unique_ptr<Effect> createBuiltin(const std::string& kind) {
    std::unique_ptr<Effect> fx;
    if (kind == "reverb") fx = std::make_unique<Reverb>();
    else if (kind == "delay") fx = std::make_unique<Delay>();
    else if (kind == "tune") fx = std::make_unique<Tuner>();
    else if (kind == "eq31") fx = std::make_unique<Eq31>();
    else if (kind == "comp") fx = std::make_unique<Compressor>();
    else if (kind == "mbcomp") fx = std::make_unique<MultibandCompressor>();
    else if (kind == "saturate") fx = std::make_unique<Saturation>();
    else if (kind == "vinyl") fx = std::make_unique<Vinyl>();
    else if (kind == "widen") fx = std::make_unique<Widener>();
    if (fx) {
        // Start from the defaults, so a slot that names only some values gets the rest right.
        for (const auto& p : findBuiltin(kind)->params) fx->setParam(p.id, p.def);
    }
    return fx;
}

} // namespace utau::audio::fx

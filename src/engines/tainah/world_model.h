// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
#pragma once
// Thin C++ layer over the WORLD vocoder: whole-recording analysis into an
// F0 / spectral envelope / aperiodicity model, and synthesis back to PCM.
#include <cstddef>
#include <vector>

namespace tainah {

enum class F0Method { Harvest = 1, Dio = 2 };

struct AnalysisSettings {
    double frame_period_ms = 5.0;
    double f0_floor = 55.0;
    double f0_ceiling = 1760.0;
    F0Method method = F0Method::Harvest;
};

struct WorldModel {
    int sample_rate = 0;
    double frame_period = 0.0; // ms
    int fft_size = 0;
    int bins = 0;              // fft_size / 2 + 1
    std::vector<double> f0;    // Hz per frame, 0 when unvoiced
    std::vector<std::vector<double>> spectrogram;
    std::vector<std::vector<double>> aperiodicity;

    size_t frames() const { return f0.size(); }
    bool complete() const {
        return f0.size() >= 2 && spectrogram.size() == f0.size() &&
            aperiodicity.size() == f0.size() && bins > 0;
    }
    double bin_hz() const { return double(sample_rate) / fft_size; }
};

// Frames x bins in single precision: rounding is some 140 dB below the signal,
// and half the size keeps a whole voicebank within reach of the caches.
class FloatRows {
public:
    FloatRows() = default;
    FloatRows(size_t rows, int bins) : bins_(size_t(bins)), values_(rows * size_t(bins)) {}
    explicit FloatRows(const std::vector<std::vector<double>> &from)
        : FloatRows(from.size(), from.empty() ? 0 : int(from.front().size())) {
        auto to = values_.begin();
        for (const auto &row : from) for (double x : row) *to++ = static_cast<float>(x);
    }
    const float *operator[](size_t row) const { return values_.data() + row * bins_; }
    std::vector<float> &values() { return values_; }
    const std::vector<float> &values() const { return values_; }

private:
    size_t bins_ = 0;
    std::vector<float> values_;
};

// The analysis of a recording as it is kept and read by the renderer.
struct SourceModel {
    int sample_rate = 0;
    double frame_period = 0.0;
    int fft_size = 0;
    int bins = 0;
    std::vector<double> f0;
    FloatRows spectrogram, aperiodicity;

    SourceModel() = default;
    explicit SourceModel(const WorldModel &m)
        : sample_rate(m.sample_rate), frame_period(m.frame_period), fft_size(m.fft_size), bins(m.bins),
          f0(m.f0), spectrogram(m.spectrogram), aperiodicity(m.aperiodicity) {}
    size_t frames() const { return f0.size(); }
    double bin_hz() const { return double(sample_rate) / fft_size; }
};

// F0 (Harvest, or DIO refined by StoneMask), CheapTrick envelope and D4C
// aperiodicity for the complete signal.
WorldModel analyze(const std::vector<double> &signal, int sample_rate, const AnalysisSettings &settings);

// WORLD synthesis of exactly `length` samples; all zeros for an empty model.
std::vector<double> synthesize(const WorldModel &model, int length);

// The vendored WORLD keeps its random generator state per thread and every
// entry point reseeds it, so analysis and synthesis run concurrently without
// changing the PCM.

} // namespace tainah

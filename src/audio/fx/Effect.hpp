// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// Effects on a layer's voice: the built-in ones (reverb, delay, vocal tuning, 31-band EQ, compressor,
// multiband compressor, saturation, vinyl, stereo widener) and VST3 plugins, behind one interface.
#pragma once

#include <atomic>
#include <memory>
#include <string>
#include <vector>

namespace utau::audio::fx {

/// A value an effect can be set to.
struct ParamInfo {
    std::string id;     ///< Saved in the project; never translated
    std::string name;   ///< Shown (English; the UI translates it)
    double min = 0.0, max = 1.0, def = 0.0;
    std::string unit;   ///< "dB", "ms", "Hz", "%", "s", ":1" or empty
    bool logScale = false;       ///< Hz and times: the knob moves in ratios
    std::vector<std::string> choices; ///< Not empty: a list (the value is the index)
};

/// What the render knows when it prepares an effect.
struct Context {
    double sampleRate = 44100.0;
    int maxBlock = 512;
    double tempo = 120.0;
    bool offline = true; ///< Export or play: the effect may take its time
};

class Effect {
public:
    virtual ~Effect() = default;
    /// Called before the first block, out of the audio path: may allocate.
    virtual void prepare(const Context& context) = 0;
    /// Back to silence (tails, filters), for a render that starts over.
    virtual void reset() = 0;
    /// Processes `frames` stereo frames in place. Never allocates, never blocks.
    virtual void process(float* left, float* right, int frames) = 0;
    virtual void setParam(const std::string& id, double value) = 0;
    /// How long it keeps sounding after the input stops (reverb, delay).
    virtual double tailSeconds() const { return 0.0; }

    /// For the UI: how much it is reducing now (compressors), in dB, 0 = none.
    std::atomic<float> meterReductionDb{0.0f};
    /// For the UI: level in and out, peak, linear.
    std::atomic<float> meterIn{0.0f}, meterOut{0.0f};
};

struct BuiltinInfo {
    std::string kind;
    std::string name;
    std::string description;
    std::vector<ParamInfo> params;
};

/// The built-in effects, in the order they are offered.
const std::vector<BuiltinInfo>& builtinEffects();
const BuiltinInfo* findBuiltin(const std::string& kind);
std::unique_ptr<Effect> createBuiltin(const std::string& kind);

/// The ISO third-octave centres of the 31-band EQ, 20 Hz to 20 kHz.
const std::vector<double>& eq31Frequencies();

} // namespace utau::audio::fx

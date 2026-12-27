// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// The built-in effects: they make no NaN or runaway level, do nothing when set to nothing, keep their
// tails, are cheap, and their slots survive a save and load of the project.
#include "audio/fx/EffectChain.hpp"
#include "core/formats/UstParser.hpp"
#include "core/formats/UstWriter.hpp"

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <numbers>
#include <vector>

using namespace utau;
using namespace utau::audio;

namespace {
void check(bool pass, const std::string& label) {
    if (pass) return;
    std::cerr << "Effects test failed: " << label << '\n';
    std::exit(1);
}

constexpr int kRate = 44100;

/// A sung-like test signal: a 220 Hz tone with harmonics and a little vibrato, 0.5 s on, 0.5 s off.
std::vector<float> voice(size_t frames) {
    std::vector<float> v(frames);
    double phase = 0.0;
    for (size_t i = 0; i < frames; ++i) {
        const double t = static_cast<double>(i) / kRate;
        const double hz = 220.0 * std::pow(2.0, 0.3 / 12.0 * std::sin(2 * std::numbers::pi * 5.5 * t));
        phase += 2 * std::numbers::pi * hz / kRate;
        const bool on = std::fmod(t, 1.0) < 0.5;
        v[i] = on ? static_cast<float>(0.3 * std::sin(phase) + 0.15 * std::sin(2 * phase) + 0.08 * std::sin(3 * phase)) : 0.0f;
    }
    return v;
}

double peak(const std::vector<float>& a) {
    double p = 0.0;
    for (float x : a) p = std::max(p, static_cast<double>(std::abs(x)));
    return p;
}

bool finite(const std::vector<float>& a) {
    for (float x : a) {
        if (!std::isfinite(x)) return false;
    }
    return true;
}
} // namespace

int main() {
    const fx::Context ctx{kRate, 512, 120.0, true};
    const auto input = voice(kRate * 3);

    // Every effect, with its defaults and with its values at the extremes.
    for (const auto& info : fx::builtinEffects()) {
        for (int setting = 0; setting < 3; ++setting) {
            auto effect = fx::createBuiltin(info.kind);
            check(effect != nullptr, info.kind + " is made");
            for (const auto& p : info.params) {
                if (setting == 1) effect->setParam(p.id, p.max);
                if (setting == 2) effect->setParam(p.id, p.min);
            }
            effect->prepare(ctx);
            auto l = input, r = input;
            // Odd block sizes: nothing may assume a full block.
            for (size_t at = 0; at < l.size();) {
                const int n = static_cast<int>(std::min<size_t>(l.size() - at, 37 + (at / 37) % 480));
                effect->process(l.data() + at, r.data() + at, n);
                at += static_cast<size_t>(n);
            }
            const std::string label = info.kind + " setting " + std::to_string(setting);
            check(finite(l) && finite(r), label + ": no NaN");
            // (All 31 EQ bands at +12 dB is meant to be loud: the bands overlap.)
            const double ceiling = info.kind == "eq31" && setting == 1 ? 64.0 : 8.0;
            check(peak(l) < ceiling && peak(r) < ceiling, label + ": level stays bounded");
        }
    }

    // A chain of all of them, with the bypass on, leaves the signal as it was.
    std::vector<core::EffectSlot> slots;
    for (const auto& info : fx::builtinEffects()) {
        core::EffectSlot s;
        s.kind = info.kind;
        s.name = info.name;
        s.bypass = true;
        slots.push_back(s);
    }
    {
        auto chain = fx::EffectChain::build(slots, ctx);
        auto l = input, r = input;
        chain->process(l.data(), r.data(), l.size());
        check(l == input && r == input, "bypassed chain is transparent");
        check(chain->tailSeconds() == 0.0, "bypassed chain has no tail");
    }

    // The EQ with every band at 0 dB, and a reverb or delay at mix 0, do nothing at all.
    for (const char* kind : {"eq31", "reverb", "delay"}) {
        core::EffectSlot s;
        s.kind = kind;
        if (std::string(kind) != "eq31") s.setParam("mix", 0.0);
        auto chain = fx::EffectChain::build({s}, ctx);
        auto l = input, r = input;
        chain->process(l.data(), r.data(), l.size());
        check(l == input && r == input, std::string(kind) + " set to nothing is transparent");
    }

    // A reverb rings on after the voice stops, and the mix adds that tail past the voice's end.
    {
        core::EffectSlot s;
        s.kind = "reverb";
        s.setParam("mix", 50);
        auto chain = fx::EffectChain::build({s}, ctx);
        check(chain->tailSeconds() > 1.0, "reverb has a tail");
        core::Track track;
        fx::TrackFx fx(chain, track);
        const std::vector<float> shortVoice(input.begin(), input.begin() + kRate / 2);
        const size_t frames = shortVoice.size() + fx.tailFrames(kRate);
        std::vector<float> stereo(frames * 2, 0.0f);
        // In uneven pieces, as streaming playback does.
        size_t at = 0;
        for (size_t piece : {1000u, 7u, 30000u}) {
            fx.mixInto(std::span(stereo).subspan(at * 2), shortVoice, at, at + piece);
            at += piece;
        }
        fx.mixInto(std::span(stereo).subspan(at * 2), shortVoice, at, frames);
        double after = 0.0;
        for (size_t i = shortVoice.size() + kRate / 10; i < shortVoice.size() + kRate / 2; ++i) after = std::max(after, static_cast<double>(std::abs(stereo[i * 2])));
        check(after > 1e-3, "tail sounds after the voice");
        check(finite(stereo), "tail has no NaN");
    }

    // Changing a value while the chain is running reaches the effect at the next block.
    {
        core::EffectSlot s;
        s.kind = "comp";
        s.setParam("threshold", 0);
        auto chain = fx::EffectChain::build({s}, ctx);
        auto l = input, r = input;
        chain->process(l.data(), r.data(), 4096);
        check(chain->effect(0)->meterReductionDb.load() < 0.5f, "no reduction above the signal");
        chain->queueParam(0, "threshold", -40);
        chain->process(l.data() + 4096, r.data() + 4096, 4096);
        check(chain->effect(0)->meterReductionDb.load() > 3.0f, "queued threshold takes effect");
    }

    // Vocal tuning pulls a tone that is 47 cents sharp of A3 (226 Hz) down to 220 Hz.
    {
        core::EffectSlot s;
        s.kind = "tune";
        s.setParam("speed", 5);
        auto chain = fx::EffectChain::build({s}, ctx);
        std::vector<float> l(kRate * 2), r;
        for (size_t i = 0; i < l.size(); ++i) l[i] = static_cast<float>(0.4 * std::sin(2 * std::numbers::pi * 226.0 * i / kRate));
        r = l;
        chain->process(l.data(), r.data(), l.size());
        // Frequency of the last second, from its upward zero crossings.
        size_t first = 0, last = 0, count = 0;
        for (size_t i = kRate + 1; i < l.size(); ++i) {
            if (l[i - 1] < 0.0f && l[i] >= 0.0f) {
                if (!count) first = i;
                last = i;
                ++count;
            }
        }
        const double hz = count > 1 ? (count - 1) * static_cast<double>(kRate) / static_cast<double>(last - first) : 0.0;
        std::cout << "Tuned 226 Hz to " << hz << " Hz\n";
        check(std::abs(hz - 220.0) < 1.5, "tuning reaches the note");
    }

    // Cost: all nine on 10 s of stereo. Not a pass/fail on speed (machines differ), but printed, and a
    // generous ceiling catches a gross regression (a filter recomputed per sample, say).
    {
        std::vector<core::EffectSlot> all = slots;
        for (auto& s : all) s.bypass = false;
        for (auto& s : all) {
            if (s.kind == "eq31") {
                for (int k = 0; k < 31; k += 2) s.setParam("g" + std::to_string(k), k % 4 ? 3.0 : -3.0);
            }
        }
        auto chain = fx::EffectChain::build(all, ctx);
        std::vector<float> l(kRate * 10), r(kRate * 10);
        const auto v = voice(l.size());
        std::copy(v.begin(), v.end(), l.begin());
        std::copy(v.begin(), v.end(), r.begin());
        const auto t0 = std::chrono::steady_clock::now();
        chain->process(l.data(), r.data(), l.size());
        const double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::cout << "All nine effects, 10 s of stereo: " << sec * 1000.0 << " ms (" << 10.0 / sec << "x real time)\n";
        check(finite(l) && finite(r), "full chain: no NaN");
        check(sec < 10.0, "full chain runs faster than real time");
    }

    // Slots are saved with the project and come back the same.
    {
        core::Project project;
        project.tracks.resize(1);
        core::Note n;
        n.id = 1;
        n.lengthTicks = 480;
        n.noteNum = 60;
        n.lyric = "a";
        project.tracks[0].notes.push_back(n);
        core::EffectSlot a;
        a.kind = "reverb";
        a.name = "Hall";
        a.setParam("mix", 33.5);
        a.setParam("decay", 4.25);
        core::EffectSlot b;
        b.kind = "vst3:/Library/Audio/Plug-Ins/VST3/Some Plugin.vst3#0123456789ABCDEF0123456789ABCDEF";
        b.name = "Some Plugin";
        b.bypass = true;
        b.state = "QUJDRA==";
        project.tracks[0].effects = {a, b};
        const core::Project back = core::parseUst(core::serializeUst(project));
        check(back.tracks.size() == 1, "one layer back");
        check(back.tracks[0].effects == project.tracks[0].effects, "effect slots round trip");
    }

    std::cout << "Effects tests passed\n";
    return 0;
}

// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// The stream as the device takes it (no device is opened): loop, count-in and metronome.
#include "audio/playback/AudioPlayer.hpp"

#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

using utau::audio::AudioPlayer;

namespace {

constexpr int kRate = 1000; // a tick is 30 frames

void check(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
}

/// The stream holds 1, 2, 3... so a sample says where it came from.
std::vector<float> counting(int n) {
    std::vector<float> v(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) v[static_cast<size_t>(i)] = static_cast<float>(i + 1);
    return v;
}

std::vector<float> read(AudioPlayer& player, int frames) {
    std::vector<float> out(static_cast<size_t>(frames));
    player.readStream(out.data(), out.size());
    return out;
}

void loop() {
    AudioPlayer player;
    player.setStreamPrimeSec(0.0);
    player.beginStream(kRate, 1, {.cursor = 3, .loopStart = 2, .loopEnd = 6});
    player.pushStreamSamples(counting(20));
    check(read(player, 9) == std::vector<float>{4, 5, 6, 3, 4, 5, 6, 3, 4}, "the stretch repeats, across blocks");
    check(read(player, 3) == std::vector<float>{5, 6, 3}, "and goes on");
    const double at = player.currentFrame();
    check(at >= 2.0 && at < 6.0, "the playhead stays inside the loop");
    check(player.isPlaying(), "a loop does not end");

    // A song that ends inside the loop: silence up to the loop's end, then round again.
    player.beginStream(kRate, 1, {.loopStart = 0, .loopEnd = 5});
    player.pushStreamSamples(counting(3));
    player.finishStream();
    check(read(player, 11) == std::vector<float>{1, 2, 3, 0, 0, 1, 2, 3, 0, 0, 1}, "silence to the end of the loop");
}

void endOfStream() {
    AudioPlayer player;
    player.setStreamPrimeSec(0.0);
    player.beginStream(kRate, 1, {});
    player.pushStreamSamples(counting(3));
    player.finishStream();
    check(read(player, 5) == std::vector<float>{1, 2, 3, 0, 0}, "without a loop the stream ends");
    check(!player.isPlaying(), "and playback stops");
}

void countInAndClicks() {
    AudioPlayer player;
    player.setStreamPrimeSec(0.0);
    player.beginStream(kRate, 1, {.countInBeat = 100, .countInBeats = 4});
    player.pushStreamSamples(std::vector<float>(1000, 0.0f));
    const auto loud = [](const std::vector<float>& v, int from, int to) {
        double sum = 0.0;
        for (int i = from; i < to; ++i) sum += std::abs(v[static_cast<size_t>(i)]);
        return sum > 0.01;
    };
    const auto lead = read(player, 250);
    check(loud(lead, 0, 30) && loud(lead, 100, 130) && loud(lead, 200, 230), "a tick on each beat of the count");
    check(!loud(lead, 40, 100), "silence between the ticks");
    check(player.currentFrame() == 0.0, "the song waits for the count");
    read(player, 160);
    check(player.currentFrame() <= 10.0, "it starts right after the four beats");

    player.beginStream(kRate, 1, {});
    player.setClicks({{50, true}, {150, false}});
    player.pushStreamSamples(std::vector<float>(1000, 0.0f));
    auto out = read(player, 60);
    const auto rest = read(player, 140);
    out.insert(out.end(), rest.begin(), rest.end());
    check(!loud(out, 0, 50) && loud(out, 50, 60) && loud(out, 60, 80), "a tick cut by a block goes on in the next");
    check(!loud(out, 90, 150) && loud(out, 150, 180), "each tick on its frame");
}

/// Layers are mixed as they are heard: volume, pan and mute change what is already rendered.
void layers() {
    namespace fx = utau::audio::fx;
    AudioPlayer player;
    player.setStreamPrimeSec(0.0);
    const auto stereo = [&](size_t frames) {
        std::vector<float> out(frames * 2);
        player.readStream(out.data(), frames);
        return out;
    };
    player.beginStream(kRate, 2, {});
    player.setStreamLayers({{nullptr, {0.5f, 0.5f}}, {nullptr, {1.0f, 0.0f}}});
    const std::vector<float> a(400, 0.4f), b(100, 0.2f); // the second one ends first
    player.pushLayerSamples(400, {a, b});
    const auto near = [](float x, float y) { return std::abs(x - y) < 1e-5f; };
    auto out = stereo(50);
    check(near(out[0], 0.4f) && near(out[1], 0.2f) && near(out[98], 0.4f), "two layers, each with its volume and pan");
    player.setLayerGains(0, {1.0f, 1.0f});
    out = stereo(10); // ten milliseconds at this rate
    check(near(out[18], 0.6f) && near(out[19], 0.4f), "a new volume is heard in ten milliseconds");
    for (size_t i = 2; i < out.size(); i += 2) check(out[i] - out[i - 2] < 0.05f, "without a click");
    player.setLayerGains(0, {0.0f, 0.0f});
    out = stereo(20);
    check(near(out[38], 0.2f) && near(out[39], 0.0f), "a muted layer leaves the others");
    player.setLayerGains(0, {1.0f, 1.0f});
    stereo(20);
    out = stereo(10);
    check(near(out[18], 0.4f) && near(out[19], 0.4f), "a layer that ended adds nothing");
    player.finishStream();
    stereo(300);
    check(!player.isPlaying(), "the layers end with the longest");

    // What is kept of a layer: peaks over 1, quiet passages and rests, in pushes of any size.
    std::vector<float> wave(5000);
    for (size_t i = 0; i < wave.size(); ++i) {
        const float loud = i < 1500 ? 1.6f : i < 3000 ? 0.0005f : i < 4200 ? 0.0f : 0.5f;
        wave[i] = loud * std::sin(static_cast<float>(i) * 0.05f);
    }
    player.beginStream(kRate, 2, {});
    player.setStreamLayers({{nullptr, {0.5f, 0.5f}}});
    std::vector<float> kept;
    for (size_t at = 0, n = 1; at < wave.size(); at += n, n = n * 3 + 1) {
        n = std::min(n, wave.size() - at);
        player.pushLayerSamples(n, {std::span<const float>(wave).subspan(at, n)});
        const auto part = stereo(n); // also the block that is not full yet
        for (size_t i = 0; i < n; ++i) kept.push_back(part[i * 2] * 2.0f);
    }
    float worst = 0.0f, worstQuiet = 0.0f;
    for (size_t i = 0; i < wave.size(); ++i) {
        const float off = std::abs(kept[i] - wave[i]);
        worst = std::max(worst, off);
        if (i >= 2048 && i < 4096) worstQuiet = std::max(worstQuiet, off);
    }
    check(worst < 5e-5f, "a layer keeps its peaks");
    check(worstQuiet < 2e-8f, "and its quiet passages");
    player.finishStream();

    // An effect that is switched off is heard off at once, and its tail lengthens the song.
    utau::core::EffectSlot quiet, delay;
    quiet.kind = "eq31";
    quiet.params = {{"output", -12}};
    delay.kind = "delay";
    const auto chain = fx::EffectChain::build({quiet, delay}, {44100, 512, 120, false});
    player.beginStream(44100, 2, {});
    player.setStreamLayers({{chain, {}}});
    const std::vector<float> tone(4410, 0.3f);
    player.pushLayerSamples(tone.size(), {tone});
    player.finishStream();
    const float before = stereo(1000)[1998];
    check(before < 0.1f, "the voice goes through its effects");
    chain->queueBypass(0, true);
    check(stereo(1000)[1998] > before * 3.0f, "the effect goes off while it plays");
    chain->queueBypass(0, false);
    stereo(4410);
    check(player.isPlaying(), "the tail of the effect is still to come");

    // An instrumental: its volume glides too, and muted it does not hold the end.
    const auto music = std::make_shared<const std::vector<float>>(std::vector<float>(2000, 0.5f));
    player.setBackings({});
    player.beginStream(kRate, 2, {});
    player.setBackings({{music, 0, 1.0f}});
    player.pushStreamSamples(std::vector<float>(200, 0.0f));
    player.finishStream();
    check(near(stereo(20)[0], 0.5f), "the instrumental");
    player.setBackings({{music, 0, 0.5f}});
    out = stereo(10);
    check(out[0] > 0.45f && near(out[19], 0.25f), "its volume glides");
    player.setBackings({{music, 0, 0.0f}});
    stereo(200);
    check(!player.isPlaying(), "a muted instrumental does not keep it playing");

    // An instrumental with effects goes through them, and its volume comes after.
    utau::core::EffectSlot down;
    down.kind = "eq31";
    down.params = {{"output", -12}};
    const auto backingFx = fx::EffectChain::build({down}, {44100, 512, 120, false});
    player.setBackings({});
    player.beginStream(kRate, 2, {});
    player.setBackings({{music, 0, 1.0f, -1.0f, backingFx}});
    player.pushStreamSamples(std::vector<float>(2000, 0.0f));
    player.finishStream();
    check(stereo(1000)[1998] < 0.25f, "the instrumental goes through its effects");
}

} // namespace

int main() {
    try {
        layers();
        loop();
        endOfStream();
        countInAndClicks();
    } catch (const std::exception& e) {
        std::fprintf(stderr, "Player test failed: %s\n", e.what());
        return 1;
    }
    return 0;
}

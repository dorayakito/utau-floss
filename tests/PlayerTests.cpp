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

} // namespace

int main() {
    try {
        loop();
        endOfStream();
        countInAndClicks();
    } catch (const std::exception& e) {
        std::fprintf(stderr, "Player test failed: %s\n", e.what());
        return 1;
    }
    return 0;
}

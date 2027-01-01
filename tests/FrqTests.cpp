// SPDX-License-Identifier: GPL-3.0-or-later
// The .frq estimators: each one finds a known pitch, keeps silence unvoiced, and the table survives a save.
#define _USE_MATH_DEFINES // M_PI on MSVC

#include "audio/analysis/FrqAnalysis.hpp"
#include "audio/analysis/TipsMarks.hpp"
#include "core/system/TempFiles.hpp"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
using namespace utau;

void check(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}

/// 0.3 s of silence, then 1 s of a voice-like tone at `hz` (a few harmonics), then 0.3 s of silence.
core::WavData tone(double hz, int fs = 44100) {
    core::WavData wav;
    wav.sampleRate = fs;
    const int quiet = fs * 3 / 10, voiced = fs;
    wav.samples.assign(static_cast<size_t>(quiet * 2 + voiced), 0.0f);
    for (int i = 0; i < voiced; ++i) {
        const double t = static_cast<double>(i) / fs;
        double v = 0.0;
        for (int h = 1; h <= 6; ++h) v += std::sin(2.0 * M_PI * hz * h * t) / h;
        wav.samples[static_cast<size_t>(quiet + i)] = static_cast<float>(0.25 * v);
    }
    return wav;
}

void method(audio::FrqMethod m, double hz) {
    const std::string name = std::string(audio::frqMethodId(m)) + " at " + std::to_string(static_cast<int>(hz)) + " Hz";
    const auto wav = tone(hz);
    const auto frq = audio::analyzeFrq(wav, m);
    check(frq.samplesPerFrq == 256, name + ": 256 samples per frame");
    check(frq.f0.size() == (wav.samples.size() + 255) / 256 && frq.amp.size() == frq.f0.size(), name + ": one frame per 256 samples");
    // The middle of the tone, away from its edges.
    const size_t a = (wav.samples.size() * 4 / 10) / 256, b = (wav.samples.size() * 6 / 10) / 256;
    int right = 0;
    for (size_t i = a; i < b; ++i) right += std::abs(1200.0 * std::log2(std::max(frq.f0[i], 1.0) / hz)) < 30.0 ? 1 : 0;
    check(right >= static_cast<int>(b - a) * 9 / 10, name + ": pitch within 30 cents in the middle (" + std::to_string(right) + "/" + std::to_string(b - a) + ")");
    check(frq.f0[2] == 0.0 && frq.f0[frq.f0.size() - 3] == 0.0, name + ": silence is unvoiced");
    check(std::abs(1200.0 * std::log2(frq.averageF0 / hz)) < 50.0, name + ": average F0");
}

void roundTrip() {
    const auto frq = audio::analyzeFrq(tone(330.0), audio::FrqMethod::Pyin);
    const auto dir = core::uniqueTempPath("frq-test", "");
    std::filesystem::create_directories(dir);
    const std::string path = core::frqPathForWav((dir / "ka.wav").string());
    check(path.ends_with("ka_wav.frq"), "UTAU's name for the table");
    check(core::saveFrqFile(path, frq), "save");
    core::FrqData back;
    check(core::loadFrqFile(path, back), "load");
    check(back.f0 == frq.f0 && back.amp == frq.amp && back.averageF0 == frq.averageF0, "same table after a save");
    std::filesystem::remove_all(dir);
}

void ids() {
    for (int m = 0; m < audio::kFrqMethodCount; ++m) {
        const auto method = static_cast<audio::FrqMethod>(m);
        check(audio::frqMethodFromId(audio::frqMethodId(method)) == method, "method id round trip");
    }
    check(audio::frqMethodFromId("unknown") == audio::FrqMethod::Pyin, "pYIN by default");
}

} // namespace

/// The .pmk of TIPS: one mark per period, at the same point of each, and steps of 49 samples in silence.
void tipsMarks() {
    const double hz = 210.0, period = 44100.0 / hz;
    const core::WavData wav = tone(hz);
    const auto marks = audio::tipsMarks(wav, audio::analyzeFrq(wav, audio::FrqMethod::Pyin));
    size_t voiced = 0, steady = 0;
    for (size_t i = 1; i < marks.size(); ++i) {
        const double step = static_cast<double>(marks[i].position) - marks[i - 1].position;
        check(step > 0.0, "pmk: marks go forward");
        if (marks[i].period == audio::kTipsUnvoiced) continue;
        ++voiced;
        if (std::abs(step - period) <= 1.0 && std::abs(marks[i].period - period) <= 1.0) ++steady;
    }
    check(voiced > 195 && voiced < 220 && steady + 3 >= voiced, "pmk: one mark per period of the voice");
    check(marks.front().position == 49 && marks.back().position + 100 > wav.samples.size(), "pmk: covers the recording");

    namespace fs = std::filesystem;
    const std::string path = core::uniqueTempPath("marks-", ".wav").string(), made = audio::tipsMarksPath(path);
    check(made == path.substr(0, path.size() - 4) + "_wav.pmk", "pmk: name");
    check(audio::ensureTipsMarks(path, wav) && fs::file_size(made) == 14 + 8 * marks.size(), "pmk: size of the file");
    std::ifstream in(made, std::ios::binary);
    char head[14];
    in.read(head, sizeof head);
    std::uint16_t version = 0;
    double mean = 0.0;
    std::memcpy(&version, head, 2);
    std::memcpy(&mean, head + 2, 8);
    check(version == 19 && std::abs(mean - period) < 0.5, "pmk: version and mean period");
    in.close();
    std::ofstream(made) << "of the user";
    check(audio::ensureTipsMarks(path, wav) && fs::file_size(made) == 11, "pmk: one that exists is kept");
    fs::remove(made);
}

int main() {
    try {
        tipsMarks();
        ids();
        for (double hz : {110.0, 262.0, 523.0}) {
            method(audio::FrqMethod::Autocorrelation, hz);
            method(audio::FrqMethod::Pyin, hz);
            method(audio::FrqMethod::Harvest, hz);
            method(audio::FrqMethod::Dio, hz);
        }
        roundTrip();
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << "\n";
        return 1;
    }
    std::cout << "Frq tests passed\n";
    return 0;
}

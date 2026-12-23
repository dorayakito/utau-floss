// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/playback/BackingAudio.hpp"
#include "audio/playback/BackingLibrary.hpp"
#include "core/model/Models.hpp"
#include "core/formats/UstParser.hpp"
#include "core/formats/UstWriter.hpp"
#include "core/formats/WavFile.hpp"

#include <cmath>
#include <filesystem>
#include <iostream>
#include <fstream>
#include <numbers>

using namespace utau;

namespace {

int failures = 0;

void check(bool ok, const std::string& what) {
    if (ok) return;
    std::cerr << "Backing test failed: " << what << '\n';
    ++failures;
}

std::filesystem::path scratchDir() {
    auto dir = std::filesystem::temp_directory_path() / "utau-backing-tests";
    std::filesystem::create_directories(dir);
    return dir;
}

/// Zero crossings per second of the left channel between two frames: the pitch of a sine.
double frequencyOf(const audio::BackingAudio& a, size_t from, size_t to) {
    const auto& s = *a.stereo;
    int crossings = 0;
    for (size_t i = from + 1; i < to; ++i) if ((s[2 * (i - 1)] < 0) != (s[2 * i] < 0)) ++crossings;
    return crossings / 2.0 / (static_cast<double>(to - from) / audio::BackingAudio::kRate);
}

void wavAtAnotherRate() {
    // Half a second of 440 Hz, mono, at 22050 Hz: it must come out stereo at 44100.
    std::vector<float> sine(11025);
    for (size_t i = 0; i < sine.size(); ++i) sine[i] = 0.5f * std::sin(2.0 * std::numbers::pi * 440.0 * static_cast<double>(i) / 22050.0);
    const std::string path = (scratchDir() / "mono22k.wav").string();
    check(core::saveWavFile16(path, 22050, sine), "write the test wav");

    std::string error;
    const auto audio = audio::loadBackingAudio(path, &error);
    check(audio != nullptr, "load a mono wav: " + error);
    if (!audio) return;
    check(std::abs(static_cast<double>(audio->frames()) - 22050.0) < 4.0, "22050 Hz becomes 44100: frames " + std::to_string(audio->frames()));
    check(std::abs(audio->durationSec() - 0.5) < 0.001, "the duration is kept");
    const auto& s = *audio->stereo;
    bool same = true;
    for (size_t i = 0; i < audio->frames(); i += 97) same = same && s[2 * i] == s[2 * i + 1];
    check(same, "a mono file plays from both sides");
    check(std::abs(frequencyOf(*audio, 2000, 20000) - 440.0) < 10.0, "the pitch survives the rate change");
    float low = 0, high = 0;
    audio->range(0, static_cast<double>(audio->frames()), low, high);
    check(high > 0.4f && high < 0.6f && low < -0.4f && low > -0.6f, "the peaks of a 0.5 sine");
    audio->range(1e9, 2e9, low, high);
    check(low == 0.0f && high == 0.0f, "no peaks past the end");
}

void compressedFiles() {
    const std::filesystem::path data = std::filesystem::path(UTAU_SOURCE_DIR) / "tests" / "data";
    for (const char* name : {"backing_sine.mp3", "backing_sine.ogg"}) {
        std::string error;
        const auto audio = audio::loadBackingAudio((data / name).string(), &error);
        check(audio != nullptr, std::string("load ") + name + ": " + error);
        if (!audio) continue;
        check(audio->durationSec() > 0.9 && audio->durationSec() < 1.15, std::string(name) + " lasts about one second");
        check(std::abs(frequencyOf(*audio, 8000, 36000) - 440.0) < 10.0, std::string(name) + " is a 440 Hz tone");
    }
}

void refusals() {
    std::string error;
    check(audio::loadBackingAudio((scratchDir() / "missing.wav").string(), &error) == nullptr && !error.empty(), "a missing file");
    const std::string fake = (scratchDir() / "fake.mp3").string();
    { std::ofstream(fake, std::ios::binary) << "this is not audio at all, just words"; }
    check(audio::loadBackingAudio(fake, &error) == nullptr && !error.empty(), "text named .mp3");
    const std::string other = (scratchDir() / "song.flac").string();
    { std::ofstream(other, std::ios::binary) << "fLaC"; }
    check(audio::loadBackingAudio(other, &error) == nullptr, "a format that is not supported");
    check(audio::isBackingFile("a/B.MP3") && audio::isBackingFile("x.ogg") && audio::isBackingFile("x.wav") && !audio::isBackingFile("x.txt"), "file types");
}

void mixing() {
    const std::vector<float> src = {1, 1, 2, 2, 3, 3, 4, 4}; // four stereo frames
    std::vector<float> out(10, 0.5f);                          // five frames of 0.5
    audio::mixBacking(out.data(), 5, src, -1, 1.0f);           // the audio starts one frame late
    check(out[0] == 0.5f && out[2] == 1.5f && out[4] == 2.5f && out[6] == 3.5f && out[8] == 4.5f, "starts one frame late");
    std::vector<float> tail(8, 0.0f);
    audio::mixBacking(tail.data(), 4, src, 2, 0.5f);           // two frames left, at half volume
    check(tail[0] == 1.5f && tail[2] == 2.0f && tail[4] == 0.0f && tail[6] == 0.0f, "runs out, with gain");
    std::vector<float> none(4, 0.0f);
    audio::mixBacking(none.data(), 2, src, 100, 1.0f);
    audio::mixBacking(none.data(), 2, src, -100, 1.0f);
    check(none[0] == 0.0f && none[3] == 0.0f, "far outside adds nothing");
}

void inTheProjectFile() {
    core::Project project;
    project.backings = {{"/music/Song Instrumental.mp3", -123.5, -4.5, true}};
    const core::Project back = core::parseUst(core::serializeUst(project));
    check(back.backings == project.backings, "the instrumental is saved with the project");
    check(core::parseUst(core::serializeUst(core::Project{})).backings.empty(), "no instrumental, nothing saved");

    // Several: the first keeps the keys older versions read, the others are numbered from 2.
    project.backings = {{"/music/mix.wav", 0.0, 0.0, false}, {"/music/guide vocal.mp3", 250.0, -6.0, true}, {"/music/drums.ogg", -40.0, 3.0, false}};
    const std::string text = core::serializeUst(project);
    check(text.find("UtauRtBackingPath=/music/mix.wav") != std::string::npos, "the first instrumental is readable by older versions");
    check(text.find("UtauRtBacking3Path=/music/drums.ogg") != std::string::npos, "the third instrumental is numbered");
    check(core::parseUst(text).backings == project.backings, "every instrumental is saved, in order");

    // A file from an older version, with one instrumental under the plain keys, still opens.
    const core::Project old = core::parseUst("[#SETTING]\nTempo=120\nUtauRtBackingPath=/a.mp3\nUtauRtBackingOffsetMs=12\n[#0000]\nLength=480\nLyric=a\nNoteNum=60\n[#TRACKEND]\n");
    check(old.backings.size() == 1 && old.backings[0].path == "/a.mp3" && old.backings[0].offsetMs == 12.0, "older files keep their instrumental");
    // A numbered entry without a path is dropped instead of leaving an empty instrumental.
    const core::Project gap = core::parseUst("[#SETTING]\nTempo=120\nUtauRtBacking2GainDb=3\n[#0000]\nLength=480\nLyric=a\nNoteNum=60\n[#TRACKEND]\n");
    check(gap.backings.empty(), "an instrumental without a file is dropped");
}

void library() {
    audio::BackingLibrary lib;
    auto toLoad = lib.keepOnly({"/a.wav", "/b.wav"});
    check(toLoad.size() == 2, "the files the project names are loaded");
    for (const auto& p : toLoad) lib.startLoading(p);
    check(lib.keepOnly({"/a.wav", "/b.wav"}).empty(), "not twice while on their way");
    check(lib.loadingCount() == 2 && lib.loading("/a.wav"), "both are loading");

    lib.loaded("/a.wav", std::make_shared<audio::BackingAudio>());
    lib.failed("/b.wav", true);
    check(lib.has("/a.wav") && lib.find("/a.wav") && !lib.loading("/a.wav"), "a decoded file is kept");
    check(lib.missing("/b.wav") && !lib.find("/b.wav") && lib.loadingCount() == 0, "a failed one is remembered");
    check(lib.keepOnly({"/a.wav", "/b.wav"}).empty(), "a missing file is not tried again");

    check(lib.keepOnly({"/a.wav"}).empty() && !lib.missing("/b.wav"), "a file the project drops is forgotten");
    check(lib.keepOnly({"/a.wav", "/b.wav"}).size() == 1, "and tried again if named again");
    check(lib.keepOnly({}).empty() && !lib.has("/a.wav"), "decoded files the project drops are let go");

    lib.startLoading("/c.wav");
    lib.failed("/c.wav", false);
    check(!lib.missing("/c.wav") && lib.loadingCount() == 0, "a file the user chose can be tried at once");
}

} // namespace

int main() {
    wavAtAnotherRate();
    compressedFiles();
    refusals();
    mixing();
    inTheProjectFile();
    library();
    if (failures == 0) std::cout << "Backing tests passed\n";
    return failures == 0 ? 0 : 1;
}

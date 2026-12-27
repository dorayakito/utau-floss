// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/resamplers/NeuralResampler.hpp"
#include "audio/resamplers/SampleLinks.hpp"
#include "core/system/TempFiles.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>

using namespace utau;
namespace fs = std::filesystem;

namespace {

void check(bool pass, const char* label) {
    if (pass) return;
    std::cerr << "Neural test failed: " << label << '\n';
    std::exit(1);
}

bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

void config() {
    const std::string packaged =
        "models_dir: \"models\"\n"
        "f0:\n"
        "  backend: auto\n"
        "  mode: hybrid\n"
        "  model: \"fcpe.onnx\"\n"
        "vocoder:\n"
        "  model: \"pc_nsf_hifigan.onnx\"\n"
        "  hnsep_model: \"hnsep.onnx\"\n"
        "cache:\n"
        "  dir: null\n";
    const std::string out = audio::NeuralResampler::makeConfig(packaged, "/m/voc.onnx", "/m/f0.onnx");
    check(has(out, "  mode: score\n") && !has(out, "hybrid"), "the pitch follows the notes only");
    check(has(out, "  model: \"/m/f0.onnx\"\n"), "pitch model path, in the f0 section");
    check(has(out, "  model: \"/m/voc.onnx\"\n"), "vocoder path, in the vocoder section");
    check(has(out, "  hnsep_model: \"hnsep.onnx\"\n"), "other keys stay");
    check(has(out, "models_dir: \"models\"\n") && has(out, "  backend: auto\n") && has(out, "  dir: null\n"),
          "the rest of the file stays");
}

void links() {
    const fs::path root = core::uniqueTempPath("neural_", "");
    const fs::path bankA = root / "a", bankB = root / "b", cache = root / "cache";
    fs::create_directories(bankA);
    fs::create_directories(bankB);
    std::ofstream(bankA / "_a.wav") << "one";
    std::ofstream(bankB / "_a.wav") << "two!";
    const std::string a = audio::linkSample(bankA / "_a.wav", cache);
    const std::string b = audio::linkSample(bankB / "_a.wav", cache);
    check(!a.empty() && !b.empty() && a != b, "two recordings with the same name get folders of their own");
    check(audio::linkSample(bankA / "_a.wav", cache) == a, "the same recording keeps its folder");
    check(fs::path(a).filename() == "_a.wav", "the link keeps the file name");
    std::ifstream in(a);
    std::string text;
    in >> text;
    check(text == "one", "the link reads the recording");
    check(std::distance(fs::directory_iterator(bankA), fs::directory_iterator()) == 1, "the voicebank folder stays clean");
    std::ofstream(fs::path(a).parent_path() / "_a.nrc") << "analysis";
    std::ofstream(fs::path(b).parent_path() / "_a.nrc") << "analysis";
    in.close(); // Windows does not remove a file that is still open
    audio::trimSampleCache(cache, 0);
    check(fs::is_empty(cache), "trimming to nothing empties the cache");
    check(fs::exists(bankA / "_a.wav"), "trimming never touches the voicebank");
    std::error_code ec;
    fs::remove_all(root, ec);
}

} // namespace

int main() {
    config();
    links();
    std::cout << "Neural tests passed\n";
}

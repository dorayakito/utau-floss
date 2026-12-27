// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/analysis/VocalTranscriber.hpp"
#include "audio/resamplers/RateConverter.hpp"

#include "core/formats/JsonLite.hpp"
#include "core/tools/OnnxModel.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <limits>
#include <memory>
#include <sstream>

namespace utau::audio::transcribe {

namespace {

constexpr int kGameRate = 44100;
constexpr int kRmvpeRate = 16000;
constexpr double kRmvpeStepSec = 0.01; // 160 samples at 16 kHz
constexpr float kRmvpeThreshold = 0.03f;

using core::OnnxModel;

std::string readFile(const std::string& path, size_t limit = 1 << 20) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return {};
    std::string text(limit, '\0');
    f.read(text.data(), static_cast<std::streamsize>(limit));
    text.resize(static_cast<size_t>(f.gcount()));
    return text;
}

/// The value of `key: value` in a flat YAML file, without quotes; empty when it is not there.
std::string yamlValue(const std::string& yaml, const std::string& key) {
    std::istringstream in(yaml);
    std::string line;
    while (std::getline(in, line)) {
        const auto colon = line.find(':');
        if (colon == std::string::npos) continue;
        std::string k = line.substr(0, colon);
        k.erase(0, k.find_first_not_of(" \t"));
        k.erase(k.find_last_not_of(" \t") + 1);
        if (k != key) continue;
        std::string v = line.substr(colon + 1);
        v.erase(0, v.find_first_not_of(" \t"));
        v.erase(v.find_last_not_of(" \t\r") + 1);
        if (v.size() >= 2 && (v.front() == '\'' || v.front() == '"') && v.back() == v.front()) v = v.substr(1, v.size() - 2);
        return v;
    }
    return {};
}

bool readGameConfig(const std::string& dir, core::json::Value& config, std::string& error) {
    const std::string text = readFile(dir + "/config.json");
    if (text.empty()) {
        error = "The GAME model is incomplete: config.json is missing. Install it again in Features.";
        return false;
    }
    std::string why;
    if (!core::json::parse(text, config, why)) {
        error = "The GAME model's config.json cannot be read: " + why;
        return false;
    }
    return true;
}

std::unique_ptr<OnnxModel> loadModel(const std::string& lib, const std::string& path, std::string& error) {
    std::string why;
    auto model = OnnxModel::load(lib, path, why);
    if (!model) error = "Cannot load " + path + ": " + why;
    return model;
}

/// Moves `out` into a vector of floats of the expected element count, or fails.
bool take(const OnnxModel::Output& out, OnnxModel::Output::Type type, size_t count, const char* name, std::string& error) {
    const size_t have = type == OnnxModel::Output::Type::Float ? out.floats.size()
                        : type == OnnxModel::Output::Type::Bool ? out.bools.size()
                                                                : out.ints.size();
    if (out.type != type || have != count) {
        error = std::string("unexpected output from the model: ") + name;
        return false;
    }
    return true;
}

struct GameModels {
    std::unique_ptr<OnnxModel> encoder, segmenter, bd2dur, estimator;
    long long language = 0;
    bool loop = true;
};

bool runGameChunk(GameModels& m, const std::vector<float>& wave, const Options& options, double chunkSec,
                  std::vector<NoteGuess>& notes, std::string& error) {
    const auto L = static_cast<std::int64_t>(wave.size());
    std::vector<OnnxModel::Output> enc;
    if (!m.encoder->run({{"waveform", {1, L}, wave, {}, {}},
                         {"duration", {1}, {static_cast<float>(static_cast<double>(L) / kGameRate)}, {}, {}}},
                        {"x_seg", "x_est", "maskT"}, enc, error)) {
        return false;
    }
    if (enc[0].shape.size() != 3 || enc[2].type != OnnxModel::Output::Type::Bool) {
        error = "unexpected output from the GAME encoder";
        return false;
    }
    const std::int64_t T = enc[0].shape[1], C = enc[0].shape[2];
    if (T <= 0) return true; // too short to hold a note
    std::vector<float>& xSeg = enc[0].floats;
    std::vector<float>& xEst = enc[1].floats;
    std::vector<std::uint8_t>& maskT = enc[2].bools;
    if (static_cast<std::int64_t>(xSeg.size()) != T * C || static_cast<std::int64_t>(maskT.size()) != T) {
        error = "unexpected output from the GAME encoder";
        return false;
    }

    // The segmenter refines its boundaries a few times, each pass starting from the last one.
    std::vector<std::uint8_t> boundaries(static_cast<size_t>(T), 0);
    const std::vector<std::uint8_t> known(static_cast<size_t>(T), 0);
    const int passes = m.loop ? std::clamp(options.steps, 1, 64) : 1;
    for (int i = 0; i < passes; ++i) {
        std::vector<OnnxModel::Input> in;
        in.push_back({"x_seg", {1, T, C}, xSeg, {}, {}});
        if (m.segmenter->hasInput("language")) in.push_back({"language", {1}, {}, {m.language}, {}});
        if (m.segmenter->hasInput("known_boundaries")) in.push_back({"known_boundaries", {1, T}, {}, {}, known});
        if (m.loop && m.segmenter->hasInput("prev_boundaries")) in.push_back({"prev_boundaries", {1, T}, {}, {}, boundaries});
        if (m.loop && m.segmenter->hasInput("t")) in.push_back({"t", {1}, {static_cast<float>(i) / passes}, {}, {}});
        in.push_back({"maskT", {1, T}, {}, {}, maskT});
        in.push_back({"threshold", {}, {options.boundaryThreshold}, {}, {}});
        in.push_back({"radius", {}, {}, {std::max<std::int64_t>(1, options.boundaryRadius)}, {}});
        std::vector<OnnxModel::Output> seg;
        if (!m.segmenter->run(in, {"boundaries"}, seg, error)) return false;
        if (!take(seg[0], OnnxModel::Output::Type::Bool, static_cast<size_t>(T), "boundaries", error)) return false;
        boundaries = std::move(seg[0].bools);
    }

    std::vector<OnnxModel::Output> dur;
    if (!m.bd2dur->run({{"boundaries", {1, T}, {}, {}, boundaries}, {"maskT", {1, T}, {}, {}, maskT}},
                       {"durations", "maskN"}, dur, error)) {
        return false;
    }
    if (dur[0].shape.size() != 2) {
        error = "unexpected output from GAME (durations)";
        return false;
    }
    const std::int64_t N = dur[0].shape[1];
    if (N <= 0) return true;
    if (!take(dur[0], OnnxModel::Output::Type::Float, static_cast<size_t>(N), "durations", error) ||
        !take(dur[1], OnnxModel::Output::Type::Bool, static_cast<size_t>(N), "maskN", error)) {
        return false;
    }

    std::vector<OnnxModel::Output> est;
    if (!m.estimator->run({{"x_est", {1, T, C}, xEst, {}, {}},
                           {"boundaries", {1, T}, {}, {}, boundaries},
                           {"maskT", {1, T}, {}, {}, maskT},
                           {"maskN", {1, N}, {}, {}, dur[1].bools},
                           {"threshold", {}, {options.presenceThreshold}, {}, {}}},
                          {"presence", "scores"}, est, error)) {
        return false;
    }
    if (!take(est[0], OnnxModel::Output::Type::Bool, static_cast<size_t>(N), "presence", error) ||
        !take(est[1], OnnxModel::Output::Type::Float, static_cast<size_t>(N), "scores", error)) {
        return false;
    }
    double cursor = chunkSec;
    for (std::int64_t i = 0; i < N && dur[1].bools[static_cast<size_t>(i)]; ++i) {
        const double d = std::max(0.0f, dur[0].floats[static_cast<size_t>(i)]);
        const float midi = est[1].floats[static_cast<size_t>(i)];
        if (est[0].bools[static_cast<size_t>(i)] && d > 0.0 && std::isfinite(midi)) notes.push_back({cursor, d, midi});
        cursor += d;
    }
    return true;
}

bool runSomeChunk(OnnxModel& model, const std::vector<float>& wave, double chunkSec, std::vector<NoteGuess>& notes,
                  std::string& error) {
    std::vector<OnnxModel::Output> out;
    if (!model.run({{"waveform", {1, static_cast<std::int64_t>(wave.size())}, wave, {}, {}}},
                   {"note_midi", "note_rest", "note_dur"}, out, error)) {
        return false;
    }
    const size_t n = out[0].floats.size();
    if (!take(out[0], OnnxModel::Output::Type::Float, n, "note_midi", error) ||
        !take(out[1], OnnxModel::Output::Type::Bool, n, "note_rest", error) ||
        !take(out[2], OnnxModel::Output::Type::Float, n, "note_dur", error)) {
        return false;
    }
    double cursor = chunkSec;
    for (size_t i = 0; i < n; ++i) {
        const double d = std::max(0.0f, out[2].floats[i]);
        if (!out[1].bools[i] && d > 0.0 && std::isfinite(out[0].floats[i])) notes.push_back({cursor, d, out[0].floats[i]});
        cursor += d;
    }
    return true;
}

bool runRmvpeChunk(OnnxModel& model, const std::vector<float>& wave16k, double chunkSec, Result& out, std::string& error) {
    std::vector<float> wave = wave16k;
    for (float& s : wave) s = std::clamp(s, -1.0f, 1.0f);
    std::vector<OnnxModel::Output> res;
    if (!model.run({{"waveform", {1, static_cast<std::int64_t>(wave.size())}, wave, {}, {}},
                    {"threshold", {}, {kRmvpeThreshold}, {}, {}}},
                   {"f0", "uv"}, res, error)) {
        return false;
    }
    const size_t n = res[0].floats.size();
    if (!take(res[0], OnnxModel::Output::Type::Float, n, "f0", error) ||
        !take(res[1], OnnxModel::Output::Type::Bool, n, "uv", error)) {
        return false;
    }
    const auto first = static_cast<long long>(std::llround(chunkSec / out.pitchStepSec));
    for (size_t i = 0; i < n; ++i) {
        const long long at = first + static_cast<long long>(i);
        if (at < 0 || at >= static_cast<long long>(out.pitchMidi.size())) continue;
        const float f0 = res[0].floats[i];
        if (res[1].bools[i] || !(f0 > 0.0f)) continue;
        out.pitchMidi[static_cast<size_t>(at)] = static_cast<float>(69.0 + 12.0 * std::log2(f0 / 440.0));
    }
    return true;
}

double medianOf(std::vector<double> v) {
    std::nth_element(v.begin(), v.begin() + static_cast<long>(v.size() / 2), v.end());
    return v[v.size() / 2];
}

} // namespace

std::vector<std::string> gameLanguages(const std::string& gameDir) {
    core::json::Value config;
    std::string error;
    if (!readGameConfig(gameDir, config, error)) return {};
    std::vector<std::pair<double, std::string>> byId;
    for (const auto& [code, id] : config["languages"].object) byId.push_back({id.numberOr(0.0), code});
    std::sort(byId.begin(), byId.end());
    std::vector<std::string> out;
    for (auto& item : byId) out.push_back(std::move(item.second));
    return out;
}

std::vector<std::pair<size_t, size_t>> splitPhrases(const std::vector<float>& mono, int rate, double maxSec) {
    std::vector<std::pair<size_t, size_t>> pieces;
    if (mono.empty() || rate <= 0) return pieces;
    const size_t hop = static_cast<size_t>(std::max(1, rate / 100)); // 10 ms
    const size_t frames = (mono.size() + hop - 1) / hop;
    std::vector<float> rms(frames, 0.0f);
    for (size_t f = 0; f < frames; ++f) {
        double sum = 0.0;
        const size_t a = f * hop, b = std::min(mono.size(), a + hop);
        for (size_t i = a; i < b; ++i) sum += static_cast<double>(mono[i]) * mono[i];
        rms[f] = static_cast<float>(std::sqrt(sum / static_cast<double>(std::max<size_t>(1, b - a))));
    }
    // Long pieces are cut at the quietest 10 ms between half and all of the longest length.
    const size_t maxFrames = static_cast<size_t>(std::max(2.0, maxSec * 100.0));
    const size_t minFrames = maxFrames / 2;
    size_t start = 0;
    while (start < frames) {
        size_t end = frames;
        if (frames - start > maxFrames) {
            size_t best = start + minFrames;
            for (size_t f = start + minFrames; f < start + maxFrames; ++f) {
                if (rms[f] < rms[best]) best = f;
            }
            end = best + 1;
        }
        const float loudest = *std::max_element(rms.begin() + static_cast<long>(start), rms.begin() + static_cast<long>(end));
        if (loudest > 1e-3f) pieces.push_back({start * hop, std::min(mono.size(), end * hop)}); // about -60 dBFS
        start = end;
    }
    return pieces;
}

bool transcribe(const std::vector<float>& mono, int rate, const Models& models, const Options& options, Result& out,
                std::string& error, const Progress& progress) {
    out = Result{};
    const auto report = [&](double fraction, const std::string& stage) {
        if (progress && !progress(std::clamp(fraction, 0.0, 1.0), stage)) {
            error = "cancelled";
            return false;
        }
        return true;
    };
    if (mono.empty() || rate <= 0) {
        error = "The audio is empty.";
        return false;
    }
    if (models.runtimeLib.empty()) {
        error = "ONNX Runtime is not installed.";
        return false;
    }

    // Every model is fed at 44.1 kHz apart from RMVPE (16 kHz).
    const std::vector<float> wave = rate == kGameRate ? mono : convertRate(mono, rate, kGameRate);
    const auto pieces = splitPhrases(wave, kGameRate);
    const double totalSec = static_cast<double>(wave.size()) / kGameRate;
    if (pieces.empty()) {
        error = "No singing was found: the audio is silent.";
        return false;
    }
    const bool withPitch = options.pitchCurve && !models.rmvpeModel.empty();
    const double noteShare = withPitch ? 0.6 : 1.0;

    if (!report(0.0, "Loading the model...")) return false;
    if (options.engine == Engine::Game) {
        if (models.gameDir.empty()) {
            error = "The GAME model is not installed.";
            return false;
        }
        core::json::Value config;
        if (!readGameConfig(models.gameDir, config, error)) return false;
        const int modelRate = static_cast<int>(config["samplerate"].numberOr(kGameRate));
        if (modelRate != kGameRate) {
            error = "This GAME model expects " + std::to_string(modelRate) + " Hz audio, which this version does not support.";
            return false;
        }
        GameModels m;
        m.loop = config["loop"].kind != core::json::Value::Kind::Bool || config["loop"].boolean;
        if (!options.language.empty()) m.language = static_cast<long long>(config["languages"][options.language].numberOr(0.0));
        const std::string& dir = models.gameDir;
        if (!(m.encoder = loadModel(models.runtimeLib, dir + "/encoder.onnx", error))) return false;
        if (!(m.segmenter = loadModel(models.runtimeLib, dir + "/segmenter.onnx", error))) return false;
        if (!(m.bd2dur = loadModel(models.runtimeLib, dir + "/bd2dur.onnx", error))) return false;
        if (!(m.estimator = loadModel(models.runtimeLib, dir + "/estimator.onnx", error))) return false;
        for (size_t i = 0; i < pieces.size(); ++i) {
            if (!report(noteShare * static_cast<double>(i) / pieces.size(), "Finding the notes...")) return false;
            const std::vector<float> chunk(wave.begin() + static_cast<long>(pieces[i].first), wave.begin() + static_cast<long>(pieces[i].second));
            if (!runGameChunk(m, chunk, options, static_cast<double>(pieces[i].first) / kGameRate, out.notes, error)) return false;
        }
    } else {
        if (models.someDir.empty()) {
            error = "The SOME model is not installed.";
            return false;
        }
        const std::string yaml = readFile(models.someDir + "/some.yaml");
        const std::string file = yamlValue(yaml, "model").empty() ? "model.onnx" : yamlValue(yaml, "model");
        if (file.find("..") != std::string::npos || file.find('/') != std::string::npos || file.find('\\') != std::string::npos) {
            error = "The SOME model's some.yaml names a file outside its folder.";
            return false;
        }
        const std::string rateText = yamlValue(yaml, "sample_rate");
        const int someRate = rateText.empty() ? kGameRate : std::atoi(rateText.c_str());
        if (someRate < 8000 || someRate > 192000) {
            error = "The SOME model's some.yaml has an invalid sample_rate.";
            return false;
        }
        auto model = loadModel(models.runtimeLib, models.someDir + "/" + file, error);
        if (!model) return false;
        for (size_t i = 0; i < pieces.size(); ++i) {
            if (!report(noteShare * static_cast<double>(i) / pieces.size(), "Finding the notes...")) return false;
            std::vector<float> chunk(wave.begin() + static_cast<long>(pieces[i].first), wave.begin() + static_cast<long>(pieces[i].second));
            if (someRate != kGameRate) chunk = convertRate(chunk, kGameRate, someRate);
            if (!runSomeChunk(*model, chunk, static_cast<double>(pieces[i].first) / kGameRate, out.notes, error)) return false;
        }
    }

    if (withPitch) {
        if (!report(noteShare, "Loading the pitch model...")) return false;
        auto rmvpe = loadModel(models.runtimeLib, models.rmvpeModel, error);
        if (!rmvpe) return false;
        out.pitchStepSec = kRmvpeStepSec;
        out.pitchMidi.assign(static_cast<size_t>(std::ceil(totalSec / kRmvpeStepSec)) + 1, std::numeric_limits<float>::quiet_NaN());
        for (size_t i = 0; i < pieces.size(); ++i) {
            if (!report(noteShare + (1.0 - noteShare) * static_cast<double>(i) / pieces.size(), "Reading the pitch...")) return false;
            const std::vector<float> chunk(wave.begin() + static_cast<long>(pieces[i].first), wave.begin() + static_cast<long>(pieces[i].second));
            if (!runRmvpeChunk(*rmvpe, convertRate(chunk, kGameRate, kRmvpeRate), static_cast<double>(pieces[i].first) / kGameRate, out,
                               error)) {
                return false;
            }
        }
    }
    std::sort(out.notes.begin(), out.notes.end(), [](const NoteGuess& a, const NoteGuess& b) { return a.startSec < b.startSec; });
    return report(1.0, "Done");
}

std::vector<core::Note> toNotes(const Result& result, const core::TempoMap& tempo, double offsetSec, int snapTicks,
                                bool withPitchCurve) {
    constexpr int kMinTicks = 15; // a 128th note at most tempos: shorter ones are noise
    const auto tickOf = [&](double sec) {
        const double t = tempo.ticksAt(std::max(0.0, offsetSec + sec));
        if (snapTicks > 0) return static_cast<int>(std::lround(t / snapTicks) * snapTicks);
        return static_cast<int>(std::lround(t));
    };
    std::vector<core::Note> notes;
    for (const NoteGuess& g : result.notes) {
        if (offsetSec + g.startSec + g.durSec <= 0.0) continue; // before the project's start
        const int start = tickOf(g.startSec);
        int end = tickOf(g.startSec + g.durSec);
        if (!notes.empty()) {
            core::Note& prev = notes.back();
            if (prev.startTick + prev.lengthTicks > start) prev.lengthTicks = start - prev.startTick;
            if (prev.lengthTicks < kMinTicks) notes.pop_back();
        }
        if (end - start < kMinTicks) continue;
        core::Note n;
        n.id = static_cast<int>(notes.size()) + 1;
        n.startTick = start;
        n.lengthTicks = end - start;
        n.noteNum = std::clamp(static_cast<int>(std::lround(g.midi)), 0, 127);
        n.lyric = "a";
        if (withPitchCurve) n.portamentoMs = 0.0;
        notes.push_back(std::move(n));
    }
    for (size_t i = 0; i < notes.size(); ++i) notes[i].id = static_cast<int>(i) + 1;
    return notes;
}

core::autopitch::Curve pitchCurve(const Result& result, const std::vector<core::Note>& notes, const core::TempoMap& tempo,
                                  double offsetSec) {
    core::autopitch::Curve curve;
    if (result.pitchMidi.empty() || notes.empty()) return curve;
    // The values of each note, in cents from that note. Each note is smoothed on its own: its values
    // are measured from its own pitch, so they cannot be mixed with the next note's.
    struct Point { int tick; double cents; };
    std::vector<std::vector<Point>> perNote(notes.size());
    size_t k = 0;
    for (size_t i = 0; i < result.pitchMidi.size(); ++i) {
        const float midi = result.pitchMidi[i];
        if (!std::isfinite(midi)) continue;
        const double tick = tempo.ticksAt(std::max(0.0, offsetSec + static_cast<double>(i) * result.pitchStepSec));
        while (k < notes.size() && notes[k].startTick + notes[k].lengthTicks <= tick) ++k;
        if (k >= notes.size()) break;
        if (tick < notes[k].startTick) continue;
        perNote[k].push_back({static_cast<int>(std::lround(tick)),
                              std::clamp((static_cast<double>(midi) - notes[k].noteNum) * 100.0, -1200.0, 1200.0)});
    }
    for (size_t n = 0; n < notes.size(); ++n) {
        std::vector<Point>& pts = perNote[n];
        if (pts.empty()) continue;
        // Median over five neighbours, then pull back what still jumps out of its neighbourhood.
        std::vector<double> smooth(pts.size());
        for (size_t i = 0; i < pts.size(); ++i) {
            const size_t a = i >= 2 ? i - 2 : 0, b = std::min(pts.size(), i + 3);
            std::vector<double> window;
            for (size_t j = a; j < b; ++j) window.push_back(pts[j].cents);
            smooth[i] = medianOf(std::move(window));
        }
        for (size_t i = 1; i + 1 < smooth.size(); ++i) {
            const double delta = smooth[i] - (smooth[i - 1] + smooth[i + 1]) / 2.0;
            if (std::abs(delta) > 75.0) smooth[i] -= 0.7 * delta;
        }
        // The first and last values hold to the note's edges, so that between two notes the curve
        // changes reference within one tick instead of sliding from one note's cents to the other's.
        const int first = notes[n].startTick, last = notes[n].startTick + notes[n].lengthTicks - 1;
        const auto add = [&curve](int tick, double cents) {
            if (!curve.ticks.empty() && curve.ticks.back() >= tick) return; // ascending, one value per tick
            curve.ticks.push_back(tick);
            curve.cents.push_back(static_cast<int>(std::lround(cents)));
        };
        add(first, smooth.front());
        for (size_t i = 0; i < pts.size(); ++i) add(pts[i].tick, smooth[i]);
        add(last, smooth.back());
    }
    return curve;
}

} // namespace utau::audio::transcribe

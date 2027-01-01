// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/engine/RecordingPool.hpp"
#include "audio/engine/CrossfadeTools.hpp"
#include "audio/engine/SynthEngine.hpp"
#include "audio/playback/AudioPlayer.hpp"
#include "audio/engine/SynthInternal.hpp"
#include "core/lyrics/Phonemizer.hpp"
#include "core/system/TempFiles.hpp"
#include "core/model/UtauPitchCodec.hpp"
#include "core/formats/WavFile.hpp"
#include "tainah.h"

#include <atomic>
#include <chrono>
#include <clocale>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <iostream>
#include <limits>
#include <numbers>
#include <optional>
#include <set>
#include <thread>

using namespace utau;
using namespace utau::audio;
namespace fs = std::filesystem;

namespace {

void check(bool pass, const char* label) {
    if (pass) return;
    std::cerr << "Render test failed: " << label << '\n';
    std::exit(1);
}

/// Cheap, deterministic voice. Counts its calls to expose duplicated or missing renders.
class ToneResampler final : public IResampler {
public:
    explicit ToneResampler(bool parallel, float gain = 0.2f) : m_parallel(parallel), m_gain(gain) {}
    std::string name() const override { return "tone"; }
    bool supportsParallel() const override { return m_parallel; }
    std::vector<float> resample(const ResampleRequest& req) const override {
        ++calls;
        if (cancelOnCall) cancelOnCall->store(true);
        std::vector<float> out(static_cast<size_t>(std::ceil(req.durationMs * req.outSampleRate / 1000.0)));
        const double freq = 440.0 * std::exp2((req.targetNoteNum - 69) / 12.0);
        for (size_t i = 0; i < out.size(); ++i) {
            out[i] = m_gain * static_cast<float>(std::sin(2 * std::numbers::pi * freq * i / req.outSampleRate));
        }
        return out;
    }
    mutable std::atomic<int> calls{0};
    std::atomic<bool>* cancelOnCall = nullptr;

private:
    bool m_parallel;
    float m_gain;
};

struct Bank {
    fs::path dir;
    VoicebankCache cache;
    Bank() {
        const std::string name = core::uniqueTempPath("render-tests-", "").string();
        check(fs::create_directory(name), "temporary folder");
        dir = name;
        std::vector<float> wav(44100);
        for (size_t i = 0; i < wav.size(); ++i) wav[i] = 0.3f * static_cast<float>(std::sin(i * 0.03));
        check(core::saveWavFile16((dir / "a.wav").string(), 44100, wav), "sample");
        std::ofstream(dir / "oto.ini") << "a.wav=a,50,100,-800,80,40\na.wav=short,50,100,-800,80,10\na.wav=none,50,100,-800,80,0\n";
        core::Voicebank vb;
        check(cache.loadDirectory(dir.string(), vb) && !cache.isEmpty(), "voicebank");
    }
    ~Bank() { std::error_code ec; fs::remove_all(dir, ec); }
};

core::Track track(int count, int firstPitch) {
    core::Track t;
    for (int i = 0; i < count; ++i) {
        core::Note n;
        n.id = i + 1;
        n.startTick = 240 * i;
        n.lengthTicks = 240;
        n.noteNum = firstPitch + i % 7;
        t.notes.push_back(n);
    }
    return t;
}

core::Project project(std::vector<core::Track> tracks) {
    core::Project p;
    p.tracks = std::move(tracks);
    return p;
}

// Saving rewrites every oto.ini the aliases came from, so the bank remembers which files those were.
void otoFilesListed() {
    const fs::path dir = core::uniqueTempPath("oto-files-", "");
    fs::create_directories(dir / "A3");
    std::vector<float> wav(4410, 0.1f);
    check(core::saveWavFile16((dir / "a.wav").string(), 44100, wav) && core::saveWavFile16((dir / "A3" / "b.wav").string(), 44100, wav), "samples");
    std::ofstream(dir / "oto.ini") << "a.wav=a,0,0,0,0,0\n";
    std::ofstream(dir / "A3" / "OTO.INI") << "b.wav=b,0,0,0,0,0\n";
    VoicebankCache cache;
    core::Voicebank vb;
    check(cache.loadDirectory(dir.string(), vb) && vb.entries.size() == 2, "both oto files read");
    std::set<std::string> names;
    for (const auto& f : vb.otoFiles) names.insert(fs::path(f).lexically_relative(dir).generic_string());
    check(names == std::set<std::string>{"oto.ini", "A3/OTO.INI"}, "each oto.ini is listed, its name as on disk");
    std::error_code ec;
    fs::remove_all(dir, ec);
}

void cacheAndQueue() {
    const auto wav = std::make_shared<const core::WavData>();
    const auto reloaded = std::make_shared<const core::WavData>();
    ToneResampler voice(true);
    detail::NoteCache cache;
    ResampleRequest req;
    req.wav = wav;
    req.durationMs = 100;
    {
        detail::NoteRenderQueue queue(voice, cache, 8, nullptr);
        for (size_t i = 0; i < 4; ++i) queue.prepare(i, req, 0);
        for (size_t i = 0; i < 4; ++i) check(queue.take(i, 0).audio->size() == 4410, "queued audio");
        check(voice.calls == 1, "identical requests in the window share one render");
        queue.render(req);
        check(voice.calls == 1, "cache hit");
        auto changed = req;
        changed.velocity = 101;
        queue.render(changed);
        check(voice.calls == 2, "a changed parameter is a miss");
        changed = req;
        changed.wav = reloaded;
        queue.render(changed);
        check(voice.calls == 3, "a reloaded recording is a miss");
        // Work left in the queue must not block or outlive its destruction.
        for (int i = 0; i < 50; ++i) {
            changed.intensity = i;
            queue.prepare(10 + i, changed, 0);
        }
    }
    check(cache.bytes() > 0, "cache accounting");
    cache.setLimit(1);
    check(cache.bytes() == 0, "eviction");
}

/// Recordings over the limit leave the memory, without anything that was made from them being lost.
void recordingPool() {
    auto& pool = RecordingPool::shared();
    const size_t before = pool.bytes();
    {
        Bank bank;
        std::vector<float> other(22050, 0.2f);
        check(core::saveWavFile16((bank.dir / "b.wav").string(), 44100, other), "second sample");
        const size_t two = before + (44100 + 22050) * sizeof(float);
        auto a = bank.cache.getWav("a.wav");
        const auto id = a->id;
        check(id != 0 && bank.cache.getWav("a.wav") == a, "a recording is read once");
        bank.cache.getWav("b.wav");
        check(pool.bytes() >= two, "the pool counts its recordings");
        pool.setLimit(1);
        check(pool.bytes() >= before + 44100 * sizeof(float) && pool.bytes() < two, "one in use stays, the other goes");
        check(bank.cache.hasWav("b.wav") && pool.bytes() < two, "known without reading it again");
        a.reset();
        pool.setLimit(1);
        check(pool.bytes() == 0, "over the limit nothing stays");
        a = bank.cache.getWav("a.wav");
        check(a && a->id == id && a->samples.size() == 44100, "read again it is the same recording");

        // The notes of a song stay ready although its recordings do not.
        auto voice = std::make_shared<ToneResampler>(true);
        SynthEngine engine;
        engine.setResampler(voice);
        const auto song = project({track(12, 60)});
        const auto first = engine.renderProject(song, bank.cache);
        const int calls = voice->calls;
        a.reset();
        pool.setLimit(1);
        check(pool.bytes() == 0 && calls > 0, "the song lets go of its recordings");
        const auto second = engine.renderProject(song, bank.cache);
        check(voice->calls == calls && second.samples == first.samples, "no note is sung again");

        // Another file under the same name is another recording.
        pool.setLimit(1);
        check(core::saveWavFile16((bank.dir / "a.wav").string(), 44100, other), "replaced sample");
        a = bank.cache.getWav("a.wav");
        check(a && a->id != id && a->samples.size() == 22050, "a replaced file is noticed");
        a.reset();
        pool.setLimit(RecordingPool::kDefaultLimit);
        bank.cache.getWav("a.wav");
        check(pool.bytes() > 0, "kept again");
    }
    check(pool.bytes() == 0, "a closed voicebank leaves nothing");
}

void singerSearch() {
    const std::string name = core::uniqueTempPath("singer-tests-", "").string();
    check(fs::create_directory(name), "temporary folder");
    const fs::path root = name;
    const auto touch = [&](const char* file) {
        fs::create_directories((root / file).parent_path());
        std::ofstream(root / file) << "x";
    };
    touch("diffs/character.txt"); // DiffSinger: a singer without oto.ini
    touch("diffs/dsconfig.yaml");
    check(findUtauSingers(name).empty() && !isUtauVoicebank(name), "other engines are not listed");
    touch("cv/OTO.INI");
    touch("multipitch/C4/oto.ini"); // no character.txt: one bank, not two
    touch("multipitch/F4/oto.ini");
    touch("full/character.txt");
    touch("full/A3/oto.ini");
    touch("pack/one/character.txt"); // a folder that only groups singers
    touch("pack/one/oto.ini");
    touch("pack/two/character.txt");
    touch("pack/two/dsconfig.yaml");
    std::vector<std::string> expected;
    for (const char* d : {"cv", "full", "multipitch", "pack/one"}) expected.push_back((root / d).make_preferred().string());
    check(findUtauSingers(name) == expected, "UTAU singers found");
    check(findUtauSingers((root / "cv").string()) == std::vector{(root / "cv").string()}, "a singer chosen as the folder");
    check(findUtauSingers((root / "missing").string()).empty(), "missing folder");
    std::error_code ec;
    fs::remove_all(root, ec);
}

void voiceColorsAndCharacterYaml() {
    const std::string name = core::uniqueTempPath("voicecolor-tests-", "").string();
    check(fs::create_directory(name), "temporary folder");
    const fs::path root = name;
    struct Cleanup {
        fs::path dir;
        ~Cleanup() { std::error_code ec; fs::remove_all(dir, ec); }
    } cleanup{root};

    // UTF-8 BOM + OpenUtau character.yaml subbanks (modeled after EDDIE PRIZMA V3).
    {
        std::ofstream yaml(root / "character.yaml", std::ios::binary);
        yaml << "\xEF\xBB\xBF"
             << "singer_type: utau\n"
             << "name: Test Color Singer\n"
             << "subbanks:\n"
             << "- color: \"\"\n"
             << "  prefix: '5 '\n"
             << "  suffix: \"\"\n"
             << "  tone_ranges:\n"
             << "  - D3-F#3\n"
             << "- color: \"\"\n"
             << "  prefix: '9 '\n"
             << "  suffix: \"\"\n"
             << "  tone_ranges:\n"
             << "  - G3-B7\n"
             << "- color: \"\\U0001F534VRM\"\n"
             << "  prefix: '4 '\n"
             << "  suffix: \"\"\n"
             << "  tone_ranges:\n"
             << "  - C1-F#3\n"
             << "- color: \"\\U0001F534VRM\"\n"
             << "  prefix: '8 '\n"
             << "  suffix: \"\"\n"
             << "  tone_ranges:\n"
             << "  - G3-B7\n"
             << "- color: \"Soft\"\n"
             << "  prefix: \"\"\n"
             << "  suffix: \"_S\"\n"; // omitted tone_ranges => full C1..B7
    }
    {
        std::ofstream oto(root / "oto.ini", std::ios::binary);
        oto << "a5.wav=5 a,0,50,-100,10,5\n"
            << "a9.wav=9 a,0,50,-100,10,5\n"
            << "a4.wav=4 a,0,50,-100,10,5\n"
            << "a8.wav=8 a,0,50,-100,10,5\n"
            << "aS.wav=a_S,0,50,-100,10,5\n"
            << "breath.wav=1 AP,0,50,-100,10,5\n";
    }

    core::Voicebank vb;
    VoicebankCache cache;
    check(cache.loadDirectory(root.string(), vb), "loaded voicebank with character.yaml");
    check(vb.name == "Test Color Singer", "name from character.yaml");
    const std::string red = "\xF0\x9F\x94\xB4VRM";
    check(cache.voiceColors() == std::vector<std::string>({red, "Soft"}), "voice colors in order");
    check(vb.voiceColors == cache.voiceColors(), "Voicebank::voiceColors matches cache");

    // Default color: D3 (50) -> "5 a", G3 (55) -> "9 a"
    const auto* defD3 = cache.findAlias("a", 50);
    const auto* defG3 = cache.findAlias("a", 55);
    check(defD3 && defD3->alias == "5 a", "default D3 prefix from character.yaml");
    check(defG3 && defG3->alias == "9 a", "default G3 prefix from character.yaml");

    // Named voice colors: 🔴VRM at D3 -> "4 a", G3 -> "8 a"; Soft -> "a_S"
    const auto* redD3 = cache.findAlias("a", 50, red);
    const auto* redG3 = cache.findAlias("a", 55, red);
    const auto* softC4 = cache.findAlias("a", 60, "Soft");
    check(redD3 && redD3->alias == "4 a", "red D3 prefix");
    check(redG3 && redG3->alias == "8 a", "red G3 prefix");
    check(softC4 && softC4->alias == "a_S", "soft suffix across full range");

    // Uncolored special alias (breath) still resolves even when a voice color is active.
    const auto* breath = cache.findAlias("1 AP", 50, red);
    check(breath && breath->alias == "1 AP", "uncolored breath fallback");

    // Round-trip saving character.yaml subbanks preserves all voice colors and ranges.
    const fs::path savedYaml = root / "saved.yaml";
    check(core::saveCharacterYamlSubbanks(savedYaml.string(), cache.voiceColors(), cache.allPrefixMaps()),
          "save character.yaml subbanks");
    core::CharacterYamlData reloaded;
    check(core::loadCharacterYamlFile(savedYaml.string(), reloaded) && reloaded.hasSubbanks, "reload saved yaml");
    check(reloaded.voiceColors == cache.voiceColors(), "reloaded colors match");
    check(reloaded.colorMaps[""].apply("a", 50) == "5 a", "reloaded default D3");
    check(reloaded.colorMaps[red].apply("a", 55) == "8 a", "reloaded red G3");
    check(reloaded.colorMaps["Soft"].apply("a", 60) == "a_S", "reloaded soft C4");
}

void parallelAndStreaming(Bank& bank) {
    const auto p = project({track(60, 60)});
    SynthEngine serial, parallel;
    const auto a = std::make_shared<ToneResampler>(false), b = std::make_shared<ToneResampler>(true);
    serial.setResampler(a);
    parallel.setResampler(b);
    const auto expected = serial.renderProject(p, bank.cache, 0);
    check(expected.samples == parallel.renderProject(p, bank.cache, 0).samples, "parallel equals serial");
    check(a->calls == b->calls, "parallel lookahead predicts every request");
    const int calls = b->calls;
    check(expected.samples == parallel.renderProject(p, bank.cache, 0).samples && b->calls == calls, "cached render");

    std::atomic<bool> cancel{false};
    std::vector<float> streamed;
    const auto collect = [&](std::vector<float>&& chunk) { streamed.insert(streamed.end(), chunk.begin(), chunk.end()); };
    check(parallel.renderProjectStreaming(p, bank.cache, 0, cancel, collect), "streaming finished");
    check(streamed == expected.samples, "streaming equals offline");

    // Several tracks come out together, in order: the first sound does not wait for the last track.
    auto late = track(12, 67);
    for (auto& n : late.notes) n.startTick += 240 * 80;
    late.pan = 0.4;
    const auto layers = project({track(60, 60), late, track(25, 64)});
    const auto whole = serial.renderProject(layers, bank.cache, 0);
    for (const bool threads : {false, true}) {
        SynthEngine engine;
        const auto voice = std::make_shared<ToneResampler>(threads);
        engine.setResampler(voice);
        streamed.clear();
        int atFirst = -1;
        RenderProgress progress;
        check(engine.renderProjectStreaming(layers, bank.cache, 0, cancel, [&](std::vector<float>&& chunk) {
            if (atFirst < 0) atFirst = voice->calls;
            collect(std::move(chunk));
        }, &progress), "tracks streamed");
        check(streamed == whole.samples, "streamed tracks equal offline");
        check(threads || atFirst < 8, "first sound before the rest of the song");
        check(progress.done == progress.total && progress.total == 97, "progress of all tracks");
    }

    // Playback started in the middle, inside a note.
    check(!serial.renderProject(p, bank.cache, 240 * 30 + 100).samples.empty(), "seek");

    for (bool threads : {false, true}) {
        SynthEngine engine;
        const auto voice = std::make_shared<ToneResampler>(threads);
        voice->cancelOnCall = &cancel;
        engine.setResampler(voice);
        cancel = false;
        check(!engine.renderProjectStreaming(p, bank.cache, 0, cancel, collect), "cancelled render reports it");
        check(voice->calls < 20, "cancelling stops the pending notes");
        cancel = false;
        check(!engine.renderProjectStreaming(project({track(60, 72), track(60, 74), track(60, 76)}), bank.cache, 0, cancel, collect), "cancelled tracks");
        check(voice->calls < 60, "cancelling stops every track");
    }
}

/// Layers with effects: the streamed song equals the offline one, chunk boundaries and all, and a
/// reverb's tail is heard after the last note.
void layerEffects(Bank& bank) {
    auto a = track(30, 60), b = track(20, 64), c = track(12, 67);
    a.id = 1;
    b.id = 2;
    c.id = 3;
    for (auto& n : c.notes) n.startTick += 240 * 10;
    b.pan = -0.5;
    const auto slot = [](const char* kind, std::vector<std::pair<std::string, double>> params = {}) {
        core::EffectSlot s;
        s.kind = kind;
        s.params = std::move(params);
        return s;
    };
    const std::map<int, std::vector<core::EffectSlot>> effects{
        {1, {slot("reverb", {{"mix", 40}}), slot("delay", {{"mix", 30}})}},
        {2, {slot("eq31", {{"g10", 6}, {"g20", -4}}), slot("comp", {{"threshold", -30}})}},
        {3, {slot("saturate"), slot("vinyl"), slot("widen")}},
    };
    const auto p = project({a, b, c});
    const auto chainsFor = [&]() {
        auto chains = std::make_shared<std::map<int, std::shared_ptr<fx::EffectChain>>>();
        for (const auto& [id, list] : effects) (*chains)[id] = fx::EffectChain::build(list, {44100, 512, 120, false});
        return fx::EffectsForTrack([chains](const core::Track& t) {
            const auto it = chains->find(t.id);
            return it == chains->end() ? nullptr : it->second;
        });
    };
    SynthEngine engine;
    engine.setResampler(std::make_shared<ToneResampler>(true));
    const auto dry = engine.renderProject(p, bank.cache, 0);
    const auto wet = engine.renderProject(p, bank.cache, 0, nullptr, nullptr, {}, chainsFor());
    check(wet.samples.size() > dry.samples.size() + 44100 * 2, "effect tails lengthen the song");
    double tail = 0.0;
    for (size_t i = dry.samples.size(); i < wet.samples.size(); ++i) tail = std::max(tail, static_cast<double>(std::abs(wet.samples[i])));
    check(tail > 1e-3, "the tail sounds");
    for (float x : wet.samples) check(std::isfinite(x) && std::abs(x) <= 0.98f, "mix with effects stays in range");

    // The same chains, reset by the render, give the same song when streamed.
    const auto fxAgain = chainsFor();
    std::atomic<bool> cancel{false};
    std::vector<float> streamed;
    check(engine.renderProjectStreaming(p, bank.cache, 0, cancel, [&](std::vector<float>&& chunk) { streamed.insert(streamed.end(), chunk.begin(), chunk.end()); },
                                        nullptr, {}, fxAgain),
          "streaming with effects finished");
    check(streamed.size() == wet.samples.size(), "streamed length with tails");
    double diff = 0.0;
    for (size_t i = 0; i < std::min(streamed.size(), wet.samples.size()); ++i) diff = std::max(diff, static_cast<double>(std::abs(streamed[i] - wet.samples[i])));
    check(diff < 1e-6, "streamed effects equal offline");
    // Played twice with the same chains: the second render starts from silence, not from the first's tail.
    std::vector<float> again;
    check(engine.renderProjectStreaming(p, bank.cache, 0, cancel, [&](std::vector<float>&& chunk) { again.insert(again.end(), chunk.begin(), chunk.end()); },
                                        nullptr, {}, fxAgain),
          "second streaming");
    check(again == streamed, "chains reset between renders");

    // Mixed by the player as it is heard: the same song.
    const auto live = chainsFor();
    AudioPlayer player;
    player.setStreamPrimeSec(0.0);
    player.beginStream(SynthEngine::kDefaultSampleRate, 2, {});
    std::vector<AudioPlayer::LayerSource> layers;
    for (const auto* t : SynthEngine::audibleTracks(p)) layers.push_back({live(*t), fx::sideGains(*t)});
    player.setStreamLayers(std::move(layers));
    check(engine.renderLayersStreaming(p, bank.cache, 0, cancel, [&](size_t frames, const std::vector<std::span<const float>>& voices) {
        player.pushLayerSamples(frames, voices);
    }), "layers streamed");
    player.finishStream();
    std::vector<float> heard;
    while (player.isPlaying() && heard.size() < wet.samples.size() * 2) {
        std::vector<float> block(441 * 2);
        player.readStream(block.data(), 441);
        heard.insert(heard.end(), block.begin(), block.end());
    }
    check(heard.size() >= wet.samples.size() && heard.size() < wet.samples.size() + 441 * 4, "the live mix ends with the offline one");
    diff = 0.0;
    for (size_t i = 0; i < wet.samples.size(); ++i) diff = std::max(diff, static_cast<double>(std::abs(heard[i] - wet.samples[i])));
    check(diff < 5e-5, "the live mix equals the offline one"); // the player keeps 16 bits a sample
}

void crossfadeFromOto(Bank& bank) {
    const auto crossfadeMs = [&](const SynthEngine& engine, const char* lyric, std::optional<double> own = {}) {
        auto t = track(2, 60);
        t.notes[1].lyric = lyric;
        t.notes[1].voiceOverlapOverrideMs = own;
        const auto timings = engine.computeNoteTimings(project({t}), t.notes, bank.cache);
        check(timings.size() == 2, "two items");
        // The lines over the notes: one goes down while the other goes up, for as long as the crossfade.
        const auto& out = timings[0];
        const auto& in = timings[1];
        const double fade = in.crossfadeInSec * 1000.0;
        check(out.envelope.size() == 7 && in.envelope.size() == 7, "envelope points");
        check(in.envelope[2].value == 1.0 && std::abs(in.envelope[2].timeMs - fade) < 1e-6, "the envelope rises with the crossfade");
        const double end = out.envelope.back().timeMs;
        check(std::abs(end - (out.actualEndSec - out.actualStartSec) * 1000.0) < 1e-6 && out.envelope.back().value == 0.0, "the envelope ends with the sound");
        check(out.envelope[4].value == 1.0 && std::abs(end - out.envelope[4].timeMs - fade) < 1e-6, "the envelope falls with the crossfade");
        return fade;
    };
    const auto is = [](double a, double b) { return std::abs(a - b) < 1e-6; };
    SynthEngine engine;
    check(is(crossfadeMs(engine, "a"), 40) && is(crossfadeMs(engine, "short"), 10), "overlap of the oto.ini by default");
    check(is(crossfadeMs(engine, "none"), 5), "anti-click join without overlap");
    check(is(crossfadeMs(engine, "short", 25), 25), "the note's own overlap wins");
    engine.setMinCrossfadeMs(30);
    check(is(crossfadeMs(engine, "a"), 40) && is(crossfadeMs(engine, "short"), 30), "optional minimum");

    // The automatic optimization: the schedule changes with the notes, the notes themselves do not.
    engine.setMinCrossfadeMs(0);
    auto t = track(2, 60);
    for (auto& n : t.notes) n.lengthTicks = 60; // short notes: a quarter of one is less than the 40 ms overlap
    t.notes[1].startTick = 60;
    const auto fadeOf = [&](const std::vector<core::Note>& notes) {
        return engine.computeNoteTimings(project({t}), notes, bank.cache).back();
    };
    const auto plain = fadeOf(t.notes);
    engine.setOptimizeCrossfades(true);
    const auto tuned = fadeOf(t.notes);
    check(tuned.crossfadeInSec < plain.crossfadeInSec && !tuned.explicitOverlap, "optimized for the note lengths");
    check(!t.notes[1].voiceOverlapOverrideMs, "nothing written to the notes");
    for (auto& n : t.notes) n.lengthTicks = 45;
    t.notes[1].startTick = 45;
    check(fadeOf(t.notes).crossfadeInSec < tuned.crossfadeInSec, "it follows an edit");
    t.notes[1].voiceOverlapOverrideMs = 15;
    const auto own = fadeOf(t.notes);
    check(is(own.crossfadeInSec * 1000.0, 15) && own.explicitOverlap, "a length set on the note stays");
    check(engine.renderProject(project({t}), bank.cache, 0).samples.size() > 0, "renders with it on");
}

void layerMix(Bank& bank) {
    // Three loud layers exceed full scale: the sum may be limited only once, at the end.
    auto x = track(8, 60), y = track(8, 64), z = track(8, 67);
    y.pan = -0.5;
    SynthEngine engine;
    engine.setResampler(std::make_shared<ToneResampler>(true, 0.7f));
    const auto one = engine.renderProject(project({x, y, z}), bank.cache, 0);
    const auto two = engine.renderProject(project({z, x, y}), bank.cache, 0);
    check(one.samples.size() == two.samples.size() && !one.samples.empty(), "mix length");
    float peak = 0;
    for (size_t i = 0; i < one.samples.size(); ++i) {
        check(std::abs(one.samples[i] - two.samples[i]) < 1e-5f, "layer order does not change the sound");
        peak = std::max(peak, std::abs(one.samples[i]));
    }
    check(peak > 0.9f && peak <= 0.98f, "final limit");
}

bool near(double a, double b, double tolerance) { return std::abs(a - b) <= tolerance; }

void aliasSounds() {
    const auto spell = [](const char* alias) {
        std::string out;
        for (const auto& p : core::phonemesOfAlias(alias)) {
            out += p.kind == core::PhonemeKind::Vowel ? "V:" : p.kind == core::PhonemeKind::Consonant ? "C:" : "S:";
            out += p.label + " ";
        }
        return out;
    };
    const std::pair<const char*, const char*> cases[] = {
        {"a か", "V:a C:k V:a "}, {"か", "C:k V:a "}, {"カF4", "C:k V:a "}, {"F4_きゃ", "C:ky V:a "}, {"- ka", "C:k V:a "},
        {"n か", "V:n C:k V:a "}, {"s an", "C:s V:an "}, {"a s", "V:a C:s "}, {"n a", "C:n V:a "}, {"g eh", "C:g V:eh "},
        {"dja", "C:dj V:a "}, {"a -", "V:a S:- "}, {"s pl", "C:spl "}, {"u い", "V:u V:i "}, {"_l e", "C:l V:e "},
        {"kaC#4", "C:k V:a "}, {"ん", "V:n "}, {"ção", "C:ç V:ão "}, {"な", "C:n V:a "}, {"の", "C:n V:o "},
        {"つ", "C:ts V:u "}, {"a ts", "V:a C:ts "}, {"- あ", "V:a "}, {"o な", "V:o C:n V:a "}, {"", ""}};
    for (const auto& [alias, want] : cases) {
        if (spell(alias) != want) std::cerr << alias << " -> " << spell(alias) << '\n';
        check(spell(alias) == want, "sounds of an alias");
    }
    const std::vector<std::string> prefixes{"S_", "S", "F4_"}, suffixes{"_強", "↑"};
    const std::pair<const char*, const char*> marked[] = {
        {"S_a ts", "a ts"}, {"S_- あ", "- あ"}, {"S_な", "な"}, {"なS", "なS"}, {"か_強", "か"}, {"a か↑", "a か"},
        {"_強", "_強"}, {"Sa", "a"}, {"F4_S_か", "S_か"}, {"a k", "a k"}};
    for (const auto& [alias, want] : marked) {
        const std::string got = core::aliasWithoutAffixes(alias, prefixes, suffixes);
        if (got != want) std::cerr << alias << " -> " << got << '\n';
        check(got == want, "alias without the bank's prefixes and suffixes");
    }
}

/// "a sa": 200 ms of vowel, 120 ms of hiss, 480 ms of vowel.
core::WavData vowelHissVowel() {
    core::WavData wav;
    wav.samples.resize(44100 * 8 / 10);
    uint32_t seed = 1;
    float last = 0;
    for (size_t i = 0; i < wav.samples.size(); ++i) {
        const double t = i / 44100.0;
        if (t >= 0.2 && t < 0.32) {
            seed = seed * 1664525u + 1013904223u;
            const float white = static_cast<float>(seed >> 8) / 8388608.0f - 1.0f;
            wav.samples[i] = 0.08f * (white - last);
            last = white;
        } else {
            double v = 0;
            for (int h = 1; h <= 14; ++h) v += std::sin(2 * std::numbers::pi * 200 * h * t) / h;
            wav.samples[i] = static_cast<float>(0.2 * v);
        }
    }
    return wav;
}

void phonemeLengths() {
    const core::WavData wav = vowelHissVowel();
    core::OtoEntry oto;
    oto.alias = "a sa";
    oto.consonantMs = 400;
    oto.preutteranceMs = 320;
    oto.overlapMs = 60;
    for (const char* alias : {"a sa", "?"}) { // with the spelling, and from the audio alone
        oto.alias = alias;
        const auto s = core::detectPhonemes(wav, oto, false);
        check(s.size() == 3 && s[0].lead && !s[2].lead && s[1].kind == core::PhonemeKind::Consonant, "order of the sounds");
        check(near(s[1].startMs, 200, 15) && near(s[1].endMs, 320, 15), "consonant found in the audio");
    }

    const std::vector<core::PhonemeSegment> sounds{{core::PhonemeKind::Vowel, "a", 0, 200, true},
        {core::PhonemeKind::Consonant, "s", 200, 320, false}, {core::PhonemeKind::Vowel, "a", 320, 800, false}};
    const core::PhonemeTiming timing(sounds, 400, 1.0, 2.0, 0.5);
    check(near(timing.outAt(200), 200, 1e-9) && near(timing.outAt(320), 440, 1e-9) && near(timing.outAt(400), 480, 1e-9),
          "only the consonant doubles and only the vowel halves");
    for (double ms : {0.0, 90.0, 260.0, 350.0, 400.0, 470.0}) check(near(timing.sourceAt(timing.outAt(ms)), ms, 1e-9), "inverse");
    const core::PhonemeTiming plain(sounds, 400, 1.5, 1.0, 1.0);
    for (double ms : {50.0, 250.0, 500.0}) check(near(plain.outAt(ms), ms * 1.5, 1e-9), "100% is velocity alone");

    // Every built-in engine plays the hiss for as long as asked, at the place asked.
    ResampleRequest req;
    req.wav = std::make_shared<core::WavData>(wav);
    req.frq = std::make_shared<core::FrqData>(core::generateFrq(wav));
    req.oto = oto;
    req.targetNoteNum = 55;
    req.durationMs = 800;
    const auto hiss = [&](const IResampler& engine) {
        // First and last 5 ms block where the sound changes sign as fast as noise does.
        const auto out = engine.resample(req);
        double first = -1, last = -1;
        for (size_t i = 0; i + 221 < out.size(); i += 220) {
            int flips = 0;
            for (size_t k = i + 1; k < i + 220; ++k) flips += (out[k] > 0) != (out[k - 1] > 0);
            if (flips < 50) continue;
            if (first < 0) first = i / 44.1;
            last = (i + 220) / 44.1;
        }
        return std::pair(first, last);
    };
    const TainahResampler tainah;
    const BuiltinResampler psola;
    const W4uResampler w4u;
    const MacresResampler macres;
    for (const IResampler* engine : {static_cast<const IResampler*>(&tainah), static_cast<const IResampler*>(&psola),
                                     static_cast<const IResampler*>(&w4u), static_cast<const IResampler*>(&macres)}) {
        for (const double scale : {0.5, 1.0, 2.0}) {
            req.phonemeMap = core::PhonemeTiming(sounds, 400, 1.0, scale, 1.0).points();
            const auto [from, to] = hiss(*engine);
            if (!near(from, 200, 25) || !near(to, 200 + 120 * scale, 25)) {
                std::cerr << engine->name() << " x" << scale << ": " << from << " - " << to << '\n';
            }
            check(near(from, 200, 25) && near(to, 200 + 120 * scale, 25), "consonant length in the engine");
        }
        req.stpMs = 100; // the skipped head moves everything, the consonant keeps its length
        req.phonemeMap = core::PhonemeTiming(sounds, 400, 1.0, 2.0, 1.0).points();
        const auto [from, to] = hiss(*engine);
        check(near(from, 100, 25) && near(to, 340, 25), "consonant length after STP");
        req.stpMs = 0;
    }
}

void phonemeSchedule() {
    const std::string name = core::uniqueTempPath("render-tests-", "").string();
    check(fs::create_directory(name), "temporary folder");
    struct Cleanup { fs::path dir; ~Cleanup() { std::error_code ec; fs::remove_all(dir, ec); } } cleanup{name};
    check(core::saveWavFile16((cleanup.dir / "asa.wav").string(), 44100, vowelHissVowel().samples), "sample");
    std::ofstream(cleanup.dir / "oto.ini") << "asa.wav=a sa,0,400,-800,320,60\n";
    VoicebankCache cache;
    core::Voicebank vb;
    check(cache.loadDirectory(cleanup.dir.string(), vb), "voicebank");
    SynthEngine engine;
    core::Note a, b;
    a.id = 1; a.lyric = "a sa"; a.lengthTicks = 1920;
    b = a; b.id = 2; b.startTick = 1920;
    const auto second = [&](const core::Note& n) {
        return engine.computeNoteTimings({}, {a, n}, cache, true).back();
    };
    const auto consonant = [](const NoteTiming& t) {
        for (const auto& p : t.phonemes) if (p.kind == core::PhonemeKind::Consonant) return p;
        return PhonemeSpan{};
    };
    const double beat = 2.0;
    const auto plain = second(b);
    const double length = consonant(plain).endSec - consonant(plain).startSec;
    check(near(length, 0.12, 0.03) && near(consonant(plain).endSec, beat, 0.02) && plain.handles.size() == 2, "sounds on the timeline");

    b.consonantStretch = 200;
    const auto longer = second(b);
    check(near(consonant(longer).endSec - consonant(longer).startSec, 2 * length, 1e-6), "twice the consonant");
    check(near(longer.preutterSec - plain.preutterSec, longer.stretchedLeadMs / 1000, 1e-9) &&
          near(consonant(longer).endSec, consonant(plain).endSec, 0.012), "it grows backwards, the vowel stays on the beat");
    // What the lane does: dragging the handle to a length gives back the same percentage.
    const auto& h = longer.handles.front();
    check(h.kind == core::PhonemeKind::Consonant && near((h.edgeSec - h.timeSec) * 1000 / h.naturalMs, 2.0, 1e-6), "handle");
    check(h.part == 0, "the main sample's handle");

    // Each sample of a note keeps its own lengths: stretching a final sound ("e R", part 1) or a
    // transition (part -1) leaves the main sample where it was.
    core::Note other = b;
    other.consonantStretch = 100; // the main sample as in `plain`
    other.partStretch[1] = {50, 100};
    other.partStretch[-1] = {300, 300};
    const auto untouched = second(other);
    check(near(untouched.actualStartSec, plain.actualStartSec, 1e-9) && near(consonant(untouched).startSec, consonant(plain).startSec, 1e-9) &&
              near(consonant(untouched).endSec, consonant(plain).endSec, 1e-9),
          "another sample's stretch does not move the main one");
    const core::OtoEntry* asa = cache.findAlias("a sa");
    check(asa && !detail::phonemeTiming(other, *asa, cache, 0) && detail::phonemeTiming(other, *asa, cache, 1) &&
              detail::phonemeTiming(other, *asa, cache, -1),
          "each part reads its own stretch");
    check(other.consonantStretchOf(1) == 50 && other.vowelStretchOf(1) == 100 && other.consonantStretchOf(2) == 100 &&
              other.consonantStretchOf(0) == other.consonantStretch,
          "missing parts are at their own length");

    // ACPT writes the timing in use: it must not be stretched twice.
    std::vector<core::Note> notes{a, b};
    applyAutoParameters(notes, engine.computeNoteTimings({}, notes, cache));
    const auto accepted = engine.computeNoteTimings({}, notes, cache).back();
    check(near(accepted.preutterSec, longer.preutterSec, 1e-9) && near(accepted.actualStartSec, longer.actualStartSec, 1e-9), "ACPT keeps the sound");
}

/// A note sung by two samples ("a" then the release "a -") has one envelope, over the whole note: what
/// is drawn at its end reaches the release too, and nowhere does a sample get its own copy of it.
void envelopeOverSamples() {
    const std::string name = core::uniqueTempPath("render-tests-", "").string();
    check(fs::create_directory(name), "temporary folder");
    struct Cleanup { fs::path dir; ~Cleanup() { std::error_code ec; fs::remove_all(dir, ec); } } cleanup{name};
    check(core::saveWavFile16((cleanup.dir / "a.wav").string(), 44100, vowelHissVowel().samples), "sample");
    std::ofstream(cleanup.dir / "oto.ini") << "a.wav=a,50,100,-800,80,40\na.wav=a -,50,100,-300,80,40\n";
    VoicebankCache cache;
    core::Voicebank vb;
    check(cache.loadDirectory(cleanup.dir.string(), vb), "voicebank");
    std::vector<core::PhonemizerError> errors;
    cache.setPhonemizer(core::Phonemizer::parse("[vowels]\na\n[note]\n{v}\n[end]\n{v} -\n", errors));
    SynthEngine engine;
    core::Note n;
    n.id = 1; n.lyric = "a"; n.lengthTicks = 1920; // two seconds at 120 bpm
    const auto level = [](const NoteTiming& t, double sec) {
        const double ms = (sec - t.actualStartSec) * 1000.0;
        for (size_t i = 0; i + 1 < t.envelope.size(); ++i) {
            const auto& a = t.envelope[i];
            const auto& b = t.envelope[i + 1];
            if (ms >= a.timeMs && ms <= b.timeMs && b.timeMs > a.timeMs) {
                return a.value + (b.value - a.value) * (ms - a.timeMs) / (b.timeMs - a.timeMs);
            }
        }
        return 0.0;
    };
    const auto plain = engine.computeNoteTimings({}, {n}, cache);
    check(plain.size() == 2, "the note and its release");
    const NoteTiming& tail = plain.back();
    const double middle = 0.5 * (tail.actualStartSec + tail.actualEndSec);
    check(level(tail, middle) > 0.9, "a default envelope leaves the release as loud");

    // Faded to silence 700 ms before the end, long before the release starts.
    n.envelope.v3 = n.envelope.v4 = 0.0;
    n.envelope.p3 = 700.0;
    n.envelope.p4 = 0.0;
    const auto faded = engine.computeNoteTimings({}, {n}, cache);
    const double end = faded.back().actualEndSec;
    check(faded.back().actualStartSec > end - 0.69, "the release starts inside the silent stretch");
    for (const NoteTiming& t : faded) {
        for (double sec = end - 0.69; sec < t.actualEndSec; sec += 0.01) {
            if (sec > t.actualStartSec) check(level(t, sec) < 0.01, "no sample sounds after the envelope closed");
        }
    }

    // Turned down, not off: the release follows the same line.
    n.envelope = {};
    n.envelope.v2 = n.envelope.v3 = n.envelope.v5 = 30.0;
    const auto quiet = engine.computeNoteTimings({}, {n}, cache);
    check(std::abs(level(quiet.back(), 0.5 * (quiet.back().actualStartSec + quiet.back().actualEndSec)) - 0.3) < 0.02,
          "the release is as quiet as the note");
}

// This executable re-entered as a classic resampler: checks the 13 arguments of the CLI.
int mockResampler(char** argv) {
    const auto bend = core::decodeUtauPitchBend(argv[13]);
    // At 150 BPM five ticks last 4.1667 ms, so 100 ms need 24 points.
    if (std::string(argv[12]) != "!150" || bend.size() != 24 || bend.front() != 0) return 1;
    if (std::string(argv[6]) != "12.500000" || std::string(argv[8]) != "40.250000" || std::string(argv[9]) != "-300.750000") return 1;
    for (size_t i = 0; i < bend.size(); ++i) {
        if (std::abs(bend[i] - i * 25.0 / 6.0) > 1.0) return 1;
    }
    return core::saveWavFile16(argv[2], 44100, std::vector<float>(4410, 0.25f)) ? 0 : 1;
}

void externalProtocol(const char* self) {
    ResampleRequest req;
    req.wavPath = "unused.wav";
    req.durationMs = 100;
    req.tempo = 150;
    for (int i = 0; i <= 20; ++i) req.pitchCurveCents.push_back(5 * i); // 1 cent per ms, 5 ms steps
    req.oto.offsetMs = 12.5;
    req.oto.consonantMs = 40.25;
    req.oto.cutoffMs = -300.75;
    const auto works = [&] {
        const auto out = ExternalResampler(self).resample(req);
        return out.size() == 4410 && std::abs(out[0] - 0.25f) < 1e-3f;
    };
    check(works(), "external resampler clock");

    // The same numbers where the decimal separator is a comma.
    const std::string before = std::setlocale(LC_ALL, nullptr);
    if (std::setlocale(LC_ALL, "pt_BR.UTF-8") || std::setlocale(LC_ALL, "de_DE.UTF-8")) {
        check(works(), "external resampler in a language with a decimal comma");
        std::setlocale(LC_ALL, before.c_str());
    } else {
        std::cout << "no locale with a decimal comma here: not checked\n";
    }
    check(core::encodeUtauPitchBend({0, 0, 0, 1}) == "AA#2#AB", "repeat count excludes the first point");
}

/// A Wine the system kills is started once, not once per note, and again only when asked to.
void blockedWine() {
#ifndef _WIN32
    const fs::path dir = core::uniqueTempPath("wine-", "");
    fs::create_directory(dir);
    struct Cleanup { fs::path dir; ~Cleanup() { std::error_code ec; fs::remove_all(dir, ec); unsetenv("UTAU_WINE"); retryWine(); setWineHandler({}); } } cleanup{dir};
    const fs::path wine = dir / "wine", calls = dir / "calls";
    const auto script = [&](const char* end) {
        std::ofstream(wine) << "#!/bin/sh\necho x >> '" << calls.string() << "'\n" << end << "\n";
        fs::permissions(wine, fs::perms::owner_all);
    };
    const auto started = [&] { std::error_code ec; const auto n = fs::file_size(calls, ec); return ec ? 0 : static_cast<int>(n / 2); };
    setenv("UTAU_WINE", wine.c_str(), 1);
    std::vector<WineProblem> told;
    setWineHandler([&] { if (wineProblem() != WineProblem::None) told.push_back(wineProblem()); });
    std::atomic<bool> cancel{false};
    const auto run = [&] { return runExternalTool("tool.exe", {}, &cancel); };

    script("kill -9 $$");
    for (int i = 0; i < 3; ++i) check(!run(), "blocked Wine fails");
    check(started() == 1 && told == std::vector{WineProblem::Blocked}, "blocked Wine is tried and told once");

    retryWine();
    script("exit 53");
    for (int i = 0; i < 3; ++i) check(!run(), "broken Wine fails");
    check(started() == 2 && told.back() == WineProblem::Failed && told.size() == 2, "broken Wine is tried and told once");

    retryWine();
    script("exec sleep 30");
    const auto before = std::chrono::steady_clock::now();
    std::thread stop([&] { std::this_thread::sleep_for(std::chrono::milliseconds(200)); cancel = true; });
    check(!run() && !wineStarting() && wineProblem() == WineProblem::None, "a stop while Wine opens is not a problem of Wine");
    stop.join();
    check(std::chrono::steady_clock::now() - before < std::chrono::seconds(10), "a stop does not wait for Wine");
    cancel = false;

    // Works, without the error window; a tool that fails is the tool's problem.
    script("case \"$WINEDLLOVERRIDES\" in *winedbg.exe=d*) ;; *) exit 9;; esac\n[ \"$1\" = cmd ] || exit 1");
    check(!run() && wineProblem() == WineProblem::None && started() == 5, "a tool that fails is not a Wine problem");
    script("[ \"$1\" = tool.exe ]");
    check(run() && started() == 6 && told.size() == 2, "Wine is checked only once");
#endif
}

/// Programs of the user's run side by side, but never two on one recording: each writes files next to it.
void externalTurns() {
#ifndef _WIN32
    const fs::path dir = core::uniqueTempPath("turns-", "");
    fs::create_directory(dir);
    struct Cleanup { fs::path dir; ~Cleanup() { std::error_code ec; fs::remove_all(dir, ec); } } cleanup{dir};
    check(core::saveWavFile16((dir / "note.wav").string(), 44100, std::vector<float>(4410, 0.25f)), "sample");
    const fs::path tool = dir / "tool";
    std::ofstream(tool) << "#!/bin/sh\nmkdir \"$1.busy\" || exit 1\nsleep 0.2\ncp '" << (dir / "note.wav").string() << "' \"$2\"\nrmdir \"$1.busy\"\n";
    fs::permissions(tool, fs::perms::owner_all);
    const ExternalResampler resampler(tool.string());
    check(resampler.supportsParallel() && !ExternalResampler("/x/Moresampler.exe").supportsParallel(), "which programs run side by side");
    std::atomic<int> sung{0};
    std::vector<std::thread> threads;
    const auto before = std::chrono::steady_clock::now();
    for (int i = 0; i < 12; ++i) {
        threads.emplace_back([&, i] {
            ResampleRequest req;
            req.wavPath = (dir / ("rec" + std::to_string(i % 6) + ".wav")).string();
            req.durationMs = 100;
            sung += !resampler.resample(req).empty();
        });
    }
    for (auto& t : threads) t.join();
    check(sung == 12, "notes of one recording take turns");
    check(std::chrono::steady_clock::now() - before < std::chrono::milliseconds(1800), "notes of different recordings do not wait");

    // Given up, a note returns at once; the program ends by itself, and only then is its recording free.
    std::ofstream(tool) << "#!/bin/sh\nmkdir \"$1.busy\" || exit 1\nsleep 1\ncp '" << (dir / "note.wav").string() << "' \"$2\"\nrmdir \"$1.busy\"\n";
    std::atomic<bool> cancel{false};
    ResampleRequest req;
    req.wavPath = (dir / "rec0.wav").string();
    req.durationMs = 100;
    req.cancel = &cancel;
    std::thread stop([&] { std::this_thread::sleep_for(std::chrono::milliseconds(300)); cancel = true; });
    const auto start = std::chrono::steady_clock::now();
    check(resampler.resample(req).empty() && std::chrono::steady_clock::now() - start < std::chrono::milliseconds(800), "a stop does not wait for the program");
    stop.join();
    check(fs::exists(req.wavPath + ".busy"), "the program goes on");
    cancel = false;
    check(!resampler.resample(req).empty(), "the next note of the recording waits for it");
#endif
}

/// Tension tilts the spectrum: brighter when pressed, darker when lax, at about the same volume.
void tension() {
    const std::string name = core::uniqueTempPath("tension-", "").string();
    check(fs::create_directory(name), "temporary folder");
    struct Cleanup { fs::path dir; ~Cleanup() { std::error_code ec; fs::remove_all(dir, ec); } } cleanup{name};
    std::vector<float> vowel(44100);
    for (size_t i = 0; i < vowel.size(); ++i) {
        double v = 0.0;
        for (int k = 1; k <= 20; ++k) v += std::sin(2.0 * 3.14159265358979 * 220.0 * k * static_cast<double>(i) / 44100.0) / (k * k);
        vowel[i] = static_cast<float>(0.3 * v);
    }
    check(core::saveWavFile16((cleanup.dir / "a.wav").string(), 44100, vowel), "sample");
    std::ofstream(cleanup.dir / "oto.ini") << "a.wav=a,0,100,-900,50,20\n";
    VoicebankCache cache;
    core::Voicebank vb;
    check(cache.loadDirectory(cleanup.dir.string(), vb), "voicebank");
    SynthEngine engine;
    struct Sound { double level, brightness; };
    const auto sing = [&](const char* flags) {
        core::Project project;
        core::Note n;
        n.id = 1; n.lyric = "a"; n.noteNum = 57; n.lengthTicks = 1920; n.flags = flags;
        project.tracks.front().notes = {n};
        const auto out = engine.renderProject(project, cache);
        double power = 0.0, change = 0.0;
        for (size_t i = out.samples.size() / 4; i < out.samples.size() / 2; ++i) {
            const double v = out.samples[i], d = v - out.samples[i - 1];
            power += v * v;
            change += d * d;
        }
        return Sound{std::sqrt(power), change / std::max(1e-12, power)};
    };
    const Sound plain = sing(""), pressed = sing("T100"), lax = sing("T-100");
    check(pressed.brightness > 2.0 * plain.brightness, "positive tension is clearly brighter");
    check(lax.brightness < 0.8 * plain.brightness, "negative tension is clearly darker");
    for (const Sound& s : {pressed, lax}) check(std::abs(20.0 * std::log10(s.level / plain.level)) < 3.0, "tension is not a volume knob");
}

} // namespace

/// A recording whose upper band is digital silence (here: harmonics only below 5 kHz, as in a
/// band-limited or gated sample) made D4C return NaN, the synthesis return non-finite PCM, and the
/// note fall back to PSOLA without a word. Tainah itself must render it.
void tainahDigitalSilence() {
    constexpr int rate = 44100;
    std::vector<float> x(rate); // 1 s
    for (size_t i = 0; i < x.size(); ++i) {
        const double t = static_cast<double>(i) / rate;
        double s = 0.0;
        for (int h = 1; h * 220.0 < 5000.0; ++h) s += std::sin(2.0 * std::numbers::pi * 220.0 * h * t) / h;
        x[i] = static_cast<float>(0.2 * s);
    }
    lt_render_options o{};
    o.struct_size = sizeof(lt_render_options);
    o.sample_rate = rate;
    o.input = x.data();
    o.input_length = x.size();
    o.duration_ms = 600.0;
    o.offset_ms = 50.0;
    o.consonant_ms = 80.0;
    o.cutoff_ms = 100.0;
    o.pitch_hz = 261.63;
    o.frame_period_ms = 5.0;
    o.f0_floor = 70.0;
    o.f0_ceiling = 800.0;
    o.f0_method = 2;
    o.loop_start_ms = o.loop_end_ms = o.tail_start_ms = std::numeric_limits<double>::quiet_NaN();
    lt_pcm pcm{};
    pcm.struct_size = sizeof(lt_pcm);
    lt_error err{};
    err.struct_size = sizeof(lt_error);
    const int32_t status = lt_render(&o, &pcm, &err);
    if (status != 0) std::cerr << "Tainah: " << err.message << '\n';
    check(status == 0 && pcm.samples && pcm.length > 0, "Tainah renders a sample with a silent upper band");
    bool finite = true;
    for (uint64_t i = 0; i < pcm.length; ++i) finite &= std::isfinite(pcm.samples[i]);
    check(finite, "Tainah output is finite");
    lt_pcm_free(&pcm);
}

int main(int argc, char** argv) {
    if (argc == 14) return mockResampler(argv);
    tainahDigitalSilence();
    otoFilesListed();
    recordingPool();
        cacheAndQueue();
    singerSearch();
    voiceColorsAndCharacterYaml();
    Bank bank;
    parallelAndStreaming(bank);
    crossfadeFromOto(bank);
    layerMix(bank);
    layerEffects(bank);
    externalProtocol(argv[0]);
    blockedWine();
    externalTurns();
    aliasSounds();
    phonemeLengths();
    phonemeSchedule();
    envelopeOverSamples();
    tension();
}

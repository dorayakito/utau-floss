// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// "Convert to vocal arrangement": a sung recording becomes notes and a pitch curve.
//
// The notes come from GAME (Generative Adaptive MIDI Extractor, openvpi, https://github.com/openvpi/GAME),
// or from its predecessor SOME (https://github.com/openvpi/SOME); the pitch curve comes from RMVPE
// (https://github.com/yxlllc/RMVPE). All three are ONNX models downloaded from the Features window. The
// pipeline follows the ONNX interface GAME documents (ONNX.md) and the way OpenUtau runs these models.

#include "core/tools/AutoPitch.hpp"
#include "core/model/Models.hpp"
#include "core/model/TempoMap.hpp"

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace utau::audio::transcribe {

enum class Engine { Game, Some };

struct Options {
    Engine engine = Engine::Game;
    std::string language;           ///< GAME language code from its config.json ("ja", "en"...); empty = any
    int steps = 8;                  ///< GAME segmenter refinement steps
    float boundaryThreshold = 0.2f; ///< GAME: how sure a note boundary must be
    int boundaryRadius = 2;         ///< GAME: frames between two boundaries, at least
    float presenceThreshold = 0.2f; ///< GAME: how sure a note must be to be sung rather than a rest
    bool pitchCurve = true;         ///< Run RMVPE for the pitch curve
};

/// Where the installed models are. Empty paths are the models that are not installed.
struct Models {
    std::string runtimeLib; ///< ONNX Runtime library
    std::string gameDir;    ///< config.json, encoder.onnx, segmenter.onnx, bd2dur.onnx, estimator.onnx
    std::string someDir;    ///< some.yaml and the model it names
    std::string rmvpeModel; ///< rmvpe.onnx
};

/// A note heard in the recording, in seconds from the start of the audio given.
struct NoteGuess {
    double startSec = 0.0;
    double durSec = 0.0;
    double midi = 60.0; ///< May have a fraction
};

struct Result {
    std::vector<NoteGuess> notes;
    double pitchStepSec = 0.01;
    std::vector<float> pitchMidi; ///< One value per step from the start of the audio; NaN = not sung
};

/// Called now and then with the work done (0..1) and what is being done; returning false cancels.
using Progress = std::function<bool(double fraction, const std::string& stage)>;

/// Language codes the installed GAME model knows (from its config.json), in the order it lists them.
std::vector<std::string> gameLanguages(const std::string& gameDir);

/// Transcribes `mono` (one channel at `rate` Hz). False with the reason in `error` on failure or when
/// cancelled (then `error` is "cancelled").
bool transcribe(const std::vector<float>& mono, int rate, const Models& models, const Options& options, Result& out,
                std::string& error, const Progress& progress = {});

/// Cuts a recording into pieces of at most `maxSec` seconds, at its quietest moments, and leaves out the
/// pieces that are silent. Pairs of [first, end) samples.
std::vector<std::pair<size_t, size_t>> splitPhrases(const std::vector<float>& mono, int rate, double maxSec = 30.0);

/// The notes of `result`, placed so that second 0 of the audio falls at `offsetSec` of the project.
/// Lyrics are "a"; notes that would overlap are shortened and very short ones left out. With
/// `snapTicks` > 0 starts and ends go to that grid. With a pitch curve, the automatic portamento
/// is turned off: the curve carries the transitions itself.
std::vector<core::Note> toNotes(const Result& result, const core::TempoMap& tempo, double offsetSec, int snapTicks,
                                bool withPitchCurve);

/// The pitch curve of `result` as a deviation from `notes` (made by toNotes), ready for
/// core::autopitch::applyToNotes. The edges of each note are left to the transitions, gaps are
/// filled, and the curve is smoothed.
core::autopitch::Curve pitchCurve(const Result& result, const std::vector<core::Note>& notes, const core::TempoMap& tempo,
                                  double offsetSec);

} // namespace utau::audio::transcribe

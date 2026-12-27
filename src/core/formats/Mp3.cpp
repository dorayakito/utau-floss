// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/formats/Mp3.hpp"

#include <algorithm>
#include <fstream>

#ifdef UTAU_HAS_LAME
#include <lame/lame.h>
#endif

namespace utau::core {

#ifdef UTAU_HAS_LAME

bool mp3Available() { return true; }

bool saveMp3(const std::string& filePath, int sampleRate, const std::vector<float>& samples, int channels,
             int kbps, std::string* errorMsg) {
    const int ch = std::clamp(channels, 1, 2);
    lame_global_flags* lame = lame_init();
    if (!lame) {
        if (errorMsg) *errorMsg = "LAME não iniciou.";
        return false;
    }
    lame_set_in_samplerate(lame, sampleRate);
    lame_set_num_channels(lame, ch);
    lame_set_brate(lame, kbps);
    lame_set_quality(lame, 2);
    if (lame_init_params(lame) < 0) {
        lame_close(lame);
        if (errorMsg) *errorMsg = "LAME recusou os parâmetros.";
        return false;
    }

    std::ofstream file(filePath, std::ios::binary);
    if (!file) {
        lame_close(lame);
        if (errorMsg) *errorMsg = "Não foi possível criar o arquivo MP3.";
        return false;
    }

    // The encoder takes one channel at a time.
    const size_t frames = samples.size() / static_cast<size_t>(ch);
    std::vector<float> left(frames), right(frames);
    for (size_t i = 0; i < frames; ++i) {
        left[i] = samples[i * static_cast<size_t>(ch)];
        right[i] = ch == 2 ? samples[i * 2 + 1] : left[i];
    }
    const size_t chunk = 4096;
    std::vector<unsigned char> out(static_cast<size_t>(1.25 * chunk) + 7200);
    for (size_t pos = 0; pos < frames; pos += chunk) {
        const int n = static_cast<int>(std::min(chunk, frames - pos));
        const int written = lame_encode_buffer_ieee_float(lame, left.data() + pos, right.data() + pos, n,
                                                          out.data(), static_cast<int>(out.size()));
        if (written < 0) break;
        file.write(reinterpret_cast<const char*>(out.data()), written);
    }
    const int tail = lame_encode_flush(lame, out.data(), static_cast<int>(out.size()));
    if (tail > 0) file.write(reinterpret_cast<const char*>(out.data()), tail);
    lame_close(lame);
    file.close(); // the last bytes are only written here: a full disk shows now
    if (!file) {
        if (errorMsg) *errorMsg = "Falha ao gravar o MP3.";
        return false;
    }
    return true;
}

#else

bool mp3Available() { return false; }

bool saveMp3(const std::string&, int, const std::vector<float>&, int, int, std::string* errorMsg) {
    if (errorMsg) *errorMsg = "Esta versão não tem o codificador MP3 (LAME).";
    return false;
}

#endif

} // namespace utau::core

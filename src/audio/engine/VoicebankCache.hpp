// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/formats/FrqFile.hpp"
#include "core/model/Models.hpp"
#include "core/lyrics/Phonemes.hpp"
#include "core/lyrics/Phonemizer.hpp"
#include "core/formats/PrefixMap.hpp"
#include "core/formats/WavFile.hpp"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <vector>
#include <atomic>
#include <mutex>
#include <string>
#include <unordered_map>

namespace utau::audio {

/// True if the folder, or one inside it, has an oto.ini. DiffSinger and other banks do not.
bool isUtauVoicebank(const std::string& dirPath);

/// How a voicebank presents itself: its name and picture, read from character.txt and
/// character.yaml without loading the bank. Paths are absolute; empty when it has none.
struct BankFace {
    std::string name;
    std::string imagePath;    ///< The icon (character.txt image=)
    std::string portraitPath; ///< The standing picture (character.yaml portrait)
};
BankFace readBankFace(const std::string& dirPath);

/// UTAU voicebanks below `rootDir`, sorted by path. Folders that only group singers are searched
/// too; banks of other engines are left out.
std::vector<std::string> findUtauSingers(const std::string& rootDir);

/// Caches WAV files, .frq tables, prefix.map, and resolves oto.ini aliases (CV / VCV / Multipitch).
class VoicebankCache {
public:
    VoicebankCache() = default;
    ~VoicebankCache();
    VoicebankCache(const VoicebankCache&) = delete;
    VoicebankCache& operator=(const VoicebankCache&) = delete;

    void setVoicebank(const core::Voicebank& vb);
    bool loadDirectory(const std::string& dirPath, core::Voicebank& outVb);
    void clear();

    /// Exact alias lookup (with bank folder prefix fallback), no VCV candidate generation.
    const core::OtoEntry* findAlias(const std::string& alias, int midiNote = 60,
                                    const std::string& voiceColor = {}) const;

    const core::OtoEntry* findOto(const std::string& lyric, int midiNote = 60,
                                  const std::string& prevLyric = {},
                                  const std::string& voiceColor = {}) const;

    struct AliasSuggestion {
        std::string alias;   ///< What to write in the note
        std::string wavFile;
    };
    /// oto.ini entries that match `query` (part of an alias, kana or romaji), best first. With
    /// `related`, also the aliases with the same consonant, as a list to choose from. Aliases that
    /// follow on from `prevLyric` come before the other transitions.
    std::vector<AliasSuggestion> suggestAliases(const std::string& query, int midiNote,
                                                const std::string& prevLyric, bool related, size_t limit,
                                                const std::string& voiceColor = {}) const;

    std::shared_ptr<const core::WavData> getWav(const std::string& relativeWavPath);
    /// Whether the recording can be read. It need not be in memory (see RecordingPool).
    bool hasWav(const std::string& relativeWavPath);
    std::shared_ptr<const core::FrqData> getFrq(const std::string& relativeWavPath,
                                                const core::WavData& wav);
    /// Vowels and consonants of an entry, located in its recording the first time they are needed.
    std::shared_ptr<const std::vector<core::PhonemeSegment>> getPhonemes(const core::OtoEntry& oto);
    std::string resolveWavPath(const std::string& relativeWavPath) const;
    /// Replaces the .frq table of a recording (after it was edited), for the next renders.
    void setFrq(const std::string& relativeWavPath, std::shared_ptr<core::FrqData> frq) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_frqCache[relativeWavPath] = std::move(frq);
    }

    const std::string& rootDir() const { return m_rootDir; }
    bool isEmpty() const { return m_otoByAlias.empty(); }

    void setAutoVcv(bool enabled) { m_autoVcv = enabled; }
    bool autoVcv() const { return m_autoVcv; }

    /// What a phonemizer may add where a phrase ends: the release ("a R", "a -") and the breath ("a BR").
    void setAutoEndings(bool releases, bool breaths) {
        m_autoReleases = releases;
        m_autoBreaths = breaths;
    }
    bool autoReleases() const { return m_autoReleases; }
    bool autoBreaths() const { return m_autoBreaths; }
    /// Whether a phrase may start with a lead-in from silence into its consonant ("- k", "-k").
    void setAutoStarts(bool on) { m_autoStarts = on; }
    bool autoStarts() const { return m_autoStarts; }

    /// Formulas that choose the aliases of each note; null for the built-in choice. Can be replaced
    /// while a song renders: each render keeps the one it started with.
    void setPhonemizer(std::shared_ptr<const core::Phonemizer> phonemizer) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_phonemizer = std::move(phonemizer);
    }
    std::shared_ptr<const core::Phonemizer> phonemizer() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_phonemizer;
    }
    /// Phonemizers a layer or a note names (core::Note::phonemizer), by name. Null in the map: that one
    /// could not be read, and the built-in choice is used.
    using NamedPhonemizers = std::unordered_map<std::string, std::shared_ptr<const core::Phonemizer>>;
    void setNamedPhonemizers(NamedPhonemizers named) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_namedPhonemizers = std::move(named);
    }
    /// The phonemizer of a note whose phonemizer (after its layer's) is `name`: empty = this bank's
    /// (setPhonemizer), core::kAutomaticPhonemizer = none, else the named one if it is known.
    std::shared_ptr<const core::Phonemizer> phonemizerFor(const std::string& name) const {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (name.empty()) return m_phonemizer;
        if (name == core::kAutomaticPhonemizer) return nullptr;
        const auto it = m_namedPhonemizers.find(name);
        return it == m_namedPhonemizers.end() ? m_phonemizer : it->second;
    }

    const core::PrefixMap& prefixMap(const std::string& voiceColor = {}) const;
    void setPrefixMap(core::PrefixMap pm, const std::string& voiceColor = {});
    /// Forgets a voice color and its prefix map (it was removed from character.yaml).
    void removeVoiceColor(const std::string& voiceColor);
    const std::vector<std::string>& voiceColors() const { return m_voiceColors; }
    bool hasCharacterYamlSubbanks() const { return m_hasCharacterYamlSubbanks; }
    std::unordered_map<std::string, core::PrefixMap> allPrefixMaps() const;

private:
    /// Finds the pitches whose prefix and suffix no alias has, and the nearest pitch that works.
    core::PrefixMap computeNearestPitchLocked(const core::PrefixMap& pm) const;
    void updateNearestPitch();
    const core::OtoEntry* findExact(const std::string& alias) const;
    const core::OtoEntry* findAliasLocked(const std::string& alias, int midiNote,
                                          const std::string& voiceColor = {}) const;
    /// Alias prepared for suggestAliases.
    struct AliasKey {
        const core::OtoEntry* entry = nullptr;
        std::string alias, base; ///< As written, and without the bank's folder prefix
        std::string lower;       ///< base in lower case
        std::string lead, last;  ///< Words before the last one ("a" in "a か"), and the last
        std::string romaji;      ///< Last word in romaji ("ka")
    };
    std::vector<AliasKey> m_aliasKeys;

    mutable std::mutex m_mutex;
    std::string m_rootDir;
    core::PrefixMap m_prefixMap;
    core::PrefixMap m_nearestPitch; ///< Only for the pitches of m_prefixMap that lead nowhere
    std::vector<std::string> m_voiceColors;
    std::unordered_map<std::string, core::PrefixMap> m_colorPrefixMaps;
    std::unordered_map<std::string, core::PrefixMap> m_colorNearestPitch;
    bool m_hasCharacterYamlSubbanks = false;
    // Set from the interface, read by the render threads.
    std::atomic<bool> m_autoVcv{true};
    std::atomic<bool> m_autoReleases{true};
    std::atomic<bool> m_autoBreaths{true};
    std::atomic<bool> m_autoStarts{true};
    std::shared_ptr<const core::Phonemizer> m_phonemizer;
    NamedPhonemizers m_namedPhonemizers;
    std::unordered_map<std::string, core::OtoEntry> m_otoByAlias;
    /// Aliases written with a shared folder prefix (e.g. "F4_か"): lookups fall back to these.
    std::vector<std::string> m_bankPrefixes;
    /// A recording that was read: its samples are in RecordingPool, and may have been let go.
    struct Recording {
        std::uint64_t id = 0;
        std::filesystem::file_time_type written; ///< With `size`: whether the file is still the same
        std::uintmax_t size = 0;
    };
    std::unordered_map<std::string, Recording> m_recordings;
    std::unordered_map<std::string, std::shared_ptr<core::FrqData>> m_frqCache;
    std::unordered_map<std::string, std::shared_ptr<const std::vector<core::PhonemeSegment>>> m_phonemeCache;
};

} // namespace utau::audio

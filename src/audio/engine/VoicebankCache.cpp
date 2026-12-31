// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/engine/VoicebankCache.hpp"
#include "audio/engine/RecordingPool.hpp"
#include "core/formats/Encoding.hpp"
#include "core/lyrics/JapanesePhonemizer.hpp"
#include "core/formats/OtoParser.hpp"
#include "core/system/StringUtils.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace utau::audio {

namespace {

using core::toLowerAscii;

void loadCharacterTxt(const std::filesystem::path& path, core::Voicebank& vb) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return;
    std::ostringstream buf;
    buf << file.rdbuf();
    const std::string text = core::toUtf8(buf.str());
    std::istringstream stream(text);
    std::string line;
    while (std::getline(stream, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        const auto eq = line.find('=');
        if (eq != std::string::npos) {
            const std::string key = toLowerAscii(line.substr(0, eq));
            const std::string val = line.substr(eq + 1);
            if (key == "name") vb.name = val;
            else if (key == "author") vb.author = val;
            else if (key == "image") vb.imagePath = val;
            else if (key == "web" || key == "url") vb.web = val;
            else if (key == "sample") vb.sampleWav = val;
            else vb.characterLines.push_back(line);
            continue;
        }
        // Classic UTAU character.txt also supports "名前：...", "画像：...", or "Key:Value" lines
        if (line.rfind("名前：", 0) == 0) {
            vb.name = line.substr(std::string("名前：").size());
        } else if (line.rfind("画像：", 0) == 0) {
            vb.imagePath = line.substr(std::string("画像：").size());
        } else if (line.find(':') != std::string::npos || line.find("：") != std::string::npos) {
            vb.characterLines.push_back(line);
        }
    }
}

/// Finds a regular file in `dir` matching `lowerFilename` case-insensitively.
std::filesystem::path findFileCaseInsensitive(const std::filesystem::path& dir, const std::string& lowerFilename) {
    const auto direct = dir / lowerFilename;
    std::error_code ec;
    if (std::filesystem::is_regular_file(direct, ec)) return direct;
    std::filesystem::directory_iterator it(dir, ec);
    for (const std::filesystem::directory_iterator end; !ec && it != end; it.increment(ec)) {
        std::error_code typeEc;
        if (it->is_regular_file(typeEc) && toLowerAscii(it->path().filename().string()) == lowerFilename) {
            return it->path();
        }
    }
    return {};
}

void loadReadmeTxt(const std::filesystem::path& dir, core::Voicebank& vb) {
    std::error_code ec;
    std::filesystem::directory_iterator it(dir, ec);
    for (const std::filesystem::directory_iterator end; !ec && it != end; it.increment(ec)) {
        std::error_code typeEc;
        if (!it->is_regular_file(typeEc)) continue;
        if (toLowerAscii(it->path().filename().string()) == "readme.txt") {
            std::ifstream file(it->path(), std::ios::binary);
            if (!file) return;
            std::ostringstream buf;
            buf << file.rdbuf();
            vb.readmeText = core::toUtf8(buf.str());
            return;
        }
    }
}

/// A kana syllable in romaji, also with the pitch or type written after it ("かF4", "かR" -> "ka").
std::string toRomaji(std::string word) {
    while (word.size() > 1 && static_cast<unsigned char>(word.front()) >= 0x80 &&
           static_cast<unsigned char>(word.back()) < 0x80) {
        word.pop_back();
    }
    if (word.empty() || static_cast<unsigned char>(word.front()) < 0x80) return word;
    return core::syllableConsonant(word) + core::extractTrailingVowel(word);
}

} // namespace

void VoicebankCache::setVoicebank(const core::Voicebank& vb) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_rootDir = vb.rootDir;
    m_otoByAlias.clear();
    RecordingPool::shared().forget(this);
    m_recordings.clear();
    m_frqCache.clear();
    m_phonemeCache.clear();
    m_prefixMap.clear();
    m_nearestPitch.clear();
    m_voiceColors.clear();
    m_colorPrefixMaps.clear();
    m_colorNearestPitch.clear();
    m_hasCharacterYamlSubbanks = false;

    if (!m_rootDir.empty()) {
        const std::filesystem::path root(m_rootDir);
        const auto yamlPath = findFileCaseInsensitive(root, "character.yaml");
        core::CharacterYamlData yaml;
        if (!yamlPath.empty() && core::loadCharacterYamlFile(yamlPath.string(), yaml) && yaml.hasSubbanks) {
            m_hasCharacterYamlSubbanks = true;
            m_voiceColors = std::move(yaml.voiceColors);
            if (const auto defIt = yaml.colorMaps.find(""); defIt != yaml.colorMaps.end()) {
                m_prefixMap = std::move(defIt->second);
            }
            for (const auto& color : m_voiceColors) {
                if (const auto it = yaml.colorMaps.find(color); it != yaml.colorMaps.end()) {
                    m_colorPrefixMaps.emplace(color, std::move(it->second));
                }
            }
        }
        if (m_prefixMap.empty()) {
            const auto pmPath = findFileCaseInsensitive(root, "prefix.map");
            if (!pmPath.empty()) {
                m_prefixMap.loadFromFile(pmPath.string());
            }
        }
    }

    for (const auto& entry : vb.entries) {
        if (!entry.alias.empty()) {
            m_otoByAlias.try_emplace(entry.alias, entry);
        }
        const std::string stem = std::filesystem::path(entry.wavFile).stem().string();
        if (!stem.empty()) {
            m_otoByAlias.try_emplace(stem, entry);
        }
    }

    updateNearestPitch();

    // Detect folder prefixes such as "F4_" written into every alias. A prefix counts only when
    // it is shared by a meaningful share of the bank, so ordinary "x_y" aliases are not affected.
    m_bankPrefixes.clear();
    std::unordered_map<std::string, size_t> prefixCounts;
    for (const auto& [alias, entry] : m_otoByAlias) {
        const size_t us = alias.find('_');
        if (us == std::string::npos || us == 0 || us + 1 >= alias.size()) continue;
        if (alias.substr(0, us).find(' ') != std::string::npos) continue;
        ++prefixCounts[alias.substr(0, us + 1)];
    }
    const size_t minCount = std::max<size_t>(10, m_otoByAlias.size() / 10);
    for (const auto& [prefix, count] : prefixCounts) {
        if (count >= minCount) m_bankPrefixes.push_back(prefix);
    }
    std::sort(m_bankPrefixes.begin(), m_bankPrefixes.end());

    m_aliasKeys.clear();
    for (const auto& [alias, entry] : m_otoByAlias) {
        if (!entry.alias.empty() && entry.alias != alias) continue; // indexed by file name too
        AliasKey k;
        k.entry = &entry;
        k.alias = alias;
        k.base = alias;
        for (const auto& prefix : m_bankPrefixes) {
            if (alias.size() > prefix.size() && alias.rfind(prefix, 0) == 0) k.base = alias.substr(prefix.size());
        }
        k.lower = toLowerAscii(k.base);
        const size_t space = k.lower.rfind(' ');
        k.last = space == std::string::npos ? k.lower : k.lower.substr(space + 1);
        if (space != std::string::npos) k.lead = k.lower.substr(0, space);
        k.romaji = toRomaji(k.last);
        m_aliasKeys.push_back(std::move(k));
    }
}

bool isUtauVoicebank(const std::string& dirPath) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::recursive_directory_iterator it(dirPath, fs::directory_options::skip_permission_denied, ec);
    for (const fs::recursive_directory_iterator end; !ec && it != end; it.increment(ec)) {
        std::error_code typeEc;
        if (toLowerAscii(it->path().filename().string()) == "oto.ini" && it->is_regular_file(typeEc)) return true;
    }
    return false;
}

namespace {

/// Adds the voicebanks in `dir`. Returns true if it is a singer with a character.txt, or a folder
/// that groups them. A plain folder with an oto.ini may be just one pitch of its parent.
bool collectSingers(const std::filesystem::path& dir, int depth, std::vector<std::string>& out) {
    namespace fs = std::filesystem;
    std::vector<fs::path> subdirs;
    bool character = false, oto = false;
    std::error_code ec;
    fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec);
    for (const fs::directory_iterator end; !ec && it != end; it.increment(ec)) {
        const std::string name = toLowerAscii(it->path().filename().string());
        std::error_code typeEc;
        if (it->is_directory(typeEc)) subdirs.push_back(it->path());
        else if (name == "character.txt") character = true;
        else if (name == "oto.ini") oto = true;
    }
    // Below the chosen folder a character.txt settles it. The chosen folder may hold a stray one.
    if ((!character || depth == 0) && depth < 3) {
        bool group = depth == 0 && !character && !oto;
        std::vector<std::string> inside;
        for (const auto& sub : subdirs) group = collectSingers(sub, depth + 1, inside) || group;
        if (group) {
            out.insert(out.end(), inside.begin(), inside.end());
            return true;
        }
    }
    if (isUtauVoicebank(dir.string())) out.push_back(dir.string());
    return character;
}

} // namespace

BankFace readBankFace(const std::string& dirPath) {
    namespace fs = std::filesystem;
    core::Voicebank vb;
    vb.name = fs::path(dirPath).filename().string();
    const fs::path charTxt = findFileCaseInsensitive(dirPath, "character.txt");
    if (!charTxt.empty()) loadCharacterTxt(charTxt, vb);
    const fs::path charYaml = findFileCaseInsensitive(dirPath, "character.yaml");
    if (!charYaml.empty()) {
        core::CharacterYamlData yaml;
        if (core::loadCharacterYamlFile(charYaml.string(), yaml)) {
            if (charTxt.empty() && !yaml.name.empty()) vb.name = yaml.name;
            if (vb.imagePath.empty()) vb.imagePath = yaml.imagePath;
            vb.portraitPath = yaml.portraitPath;
        }
    }
    const auto absolute = [&](const std::string& relative) {
        if (relative.empty()) return std::string();
        std::string r = relative;
        std::replace(r.begin(), r.end(), '\\', '/'); // written on Windows
        const fs::path path = fs::path(dirPath) / r;
        std::error_code ec;
        return fs::is_regular_file(path, ec) ? path.string() : std::string();
    };
    return {vb.name, absolute(vb.imagePath), absolute(vb.portraitPath)};
}

std::vector<std::string> findUtauSingers(const std::string& rootDir) {
    std::vector<std::string> out;
    if (!rootDir.empty()) collectSingers(rootDir, 0, out);
    std::sort(out.begin(), out.end());
    return out;
}

bool VoicebankCache::loadDirectory(const std::string& dirPath, core::Voicebank& outVb) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!fs::is_directory(dirPath, ec)) {
        return false;
    }

    outVb = core::Voicebank{};
    outVb.rootDir = dirPath;
    outVb.name = fs::path(dirPath).filename().string();

    const fs::path charTxt = findFileCaseInsensitive(dirPath, "character.txt");
    if (!charTxt.empty()) {
        loadCharacterTxt(charTxt, outVb);
    }
    const fs::path charYaml = findFileCaseInsensitive(dirPath, "character.yaml");
    if (!charYaml.empty()) {
        core::CharacterYamlData yaml;
        if (core::loadCharacterYamlFile(charYaml.string(), yaml)) {
            if (charTxt.empty() && !yaml.name.empty()) outVb.name = yaml.name;
            if (outVb.author.empty() && !yaml.author.empty()) outVb.author = yaml.author;
            if (outVb.imagePath.empty() && !yaml.imagePath.empty()) outVb.imagePath = yaml.imagePath;
            if (outVb.web.empty() && !yaml.web.empty()) outVb.web = yaml.web;
            outVb.portraitPath = yaml.portraitPath;
            if (yaml.portraitOpacity >= 0.0) outVb.portraitOpacity = yaml.portraitOpacity;
            outVb.voiceColors = std::move(yaml.voiceColors);
        }
    }
    if (const fs::path portraits = findFileCaseInsensitive(dirPath, "portraits.yaml"); !portraits.empty()) {
        core::loadPortraitMapFile(portraits.string(), outVb.portraits);
    }
    loadReadmeTxt(dirPath, outVb);

    // A folder that cannot be opened is left out: the iterator's plain ++ would throw.
    fs::recursive_directory_iterator it(dirPath, fs::directory_options::skip_permission_denied, ec);
    for (const fs::recursive_directory_iterator end; !ec && it != end; it.increment(ec)) {
        std::error_code typeEc;
        if (!it->is_regular_file(typeEc)) continue;
        if (toLowerAscii(it->path().filename().string()) == "oto.ini") {
            const fs::path relDir = fs::relative(it->path().parent_path(), dirPath, typeEc);
            auto entries = core::loadOtoIniFile(it->path().string());
            outVb.otoFiles.push_back(it->path().string());
            for (auto& e : entries) {
                if (relDir != ".") {
                    e.wavFile = (relDir / e.wavFile).generic_string();
                }
                outVb.entries.push_back(std::move(e));
            }
        }
    }

    setVoicebank(outVb);
    return !outVb.entries.empty();
}

void VoicebankCache::clear() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_rootDir.clear();
    m_prefixMap.clear();
    m_nearestPitch.clear();
    m_voiceColors.clear();
    m_colorPrefixMaps.clear();
    m_colorNearestPitch.clear();
    m_hasCharacterYamlSubbanks = false;
    m_aliasKeys.clear();
    m_otoByAlias.clear();
    RecordingPool::shared().forget(this);
    m_recordings.clear();
    m_frqCache.clear();
    m_phonemeCache.clear();
}

const core::PrefixMap& VoicebankCache::prefixMap(const std::string& voiceColor) const {
    if (voiceColor.empty()) return m_prefixMap;
    const auto it = m_colorPrefixMaps.find(voiceColor);
    if (it != m_colorPrefixMaps.end()) return it->second;
    static const core::PrefixMap kEmpty;
    return kEmpty;
}

void VoicebankCache::setPrefixMap(core::PrefixMap pm, const std::string& voiceColor) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (voiceColor.empty()) {
        m_prefixMap = std::move(pm);
    } else {
        if (std::find(m_voiceColors.begin(), m_voiceColors.end(), voiceColor) == m_voiceColors.end()) {
            m_voiceColors.push_back(voiceColor);
        }
        m_colorPrefixMaps[voiceColor] = std::move(pm);
    }
    m_phonemeCache.clear(); // the sounds are read without the map's prefixes and suffixes
    updateNearestPitch();
}

void VoicebankCache::removeVoiceColor(const std::string& voiceColor) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_voiceColors.erase(std::remove(m_voiceColors.begin(), m_voiceColors.end(), voiceColor), m_voiceColors.end());
    m_colorPrefixMaps.erase(voiceColor);
    m_phonemeCache.clear();
    updateNearestPitch();
}

std::unordered_map<std::string, core::PrefixMap> VoicebankCache::allPrefixMaps() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    std::unordered_map<std::string, core::PrefixMap> out = m_colorPrefixMaps;
    out[""] = m_prefixMap;
    return out;
}

// A prefix.map may name a pitch that the bank does not have, e.g. "D3 " in a bank recorded
// only in B3 and F#3. Those notes would find nothing: they use the nearest recorded pitch.
core::PrefixMap VoicebankCache::computeNearestPitchLocked(const core::PrefixMap& pm) const {
    core::PrefixMap nearestMap;
    std::unordered_map<std::string, bool> known;
    const auto exists = [&](const core::PrefixSuffix& ps) {
        const auto [it, isNew] = known.try_emplace(ps.prefix + '\n' + ps.suffix, ps.prefix.empty() && ps.suffix.empty());
        if (isNew && !it->second) {
            it->second = std::any_of(m_otoByAlias.begin(), m_otoByAlias.end(), [&](const auto& item) {
                const std::string& alias = item.first;
                return alias.size() > ps.prefix.size() + ps.suffix.size() && alias.starts_with(ps.prefix) &&
                       alias.ends_with(ps.suffix);
            });
        }
        return it->second;
    };
    for (const auto& [midi, ps] : pm.entries()) {
        if (exists(ps)) continue;
        int nearest = -1;
        for (const auto& [other, candidate] : pm.entries()) {
            const int gap = std::abs(other - midi), best = std::abs(nearest - midi);
            if ((nearest < 0 || gap < best || (gap == best && other < nearest)) && exists(candidate)) nearest = other;
        }
        if (nearest >= 0) nearestMap.setEntry(midi, pm.entries().at(nearest));
    }
    return nearestMap;
}

void VoicebankCache::updateNearestPitch() {
    m_nearestPitch = computeNearestPitchLocked(m_prefixMap);
    m_colorNearestPitch.clear();
    for (const auto& [color, pm] : m_colorPrefixMaps) {
        auto nearest = computeNearestPitchLocked(pm);
        if (!nearest.empty()) m_colorNearestPitch.emplace(color, std::move(nearest));
    }
}

const core::OtoEntry* VoicebankCache::findExact(const std::string& alias) const {
    if (alias.empty()) return nullptr;
    const auto it = m_otoByAlias.find(alias);
    return (it != m_otoByAlias.end()) ? &it->second : nullptr;
}

const core::OtoEntry* VoicebankCache::findAlias(const std::string& alias, int midiNote,
                                                const std::string& voiceColor) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return findAliasLocked(alias, midiNote, voiceColor);
}

const core::OtoEntry* VoicebankCache::findAliasLocked(const std::string& alias, int midiNote,
                                                      const std::string& voiceColor) const {
    if (alias.empty()) return nullptr;
    if (!voiceColor.empty()) {
        if (const auto it = m_colorPrefixMaps.find(voiceColor); it != m_colorPrefixMaps.end() && !it->second.empty()) {
            if (const auto* hit = findExact(it->second.apply(alias, midiNote))) return hit;
        }
        if (const auto it = m_colorNearestPitch.find(voiceColor); it != m_colorNearestPitch.end() && !it->second.empty()) {
            if (const auto* hit = findExact(it->second.apply(alias, midiNote))) return hit;
        }
    }
    if (!m_prefixMap.empty()) {
        if (const auto* hit = findExact(m_prefixMap.apply(alias, midiNote))) return hit;
    }
    if (const auto* hit = findExact(alias)) return hit;
    if (!m_nearestPitch.empty()) {
        if (const auto* hit = findExact(m_nearestPitch.apply(alias, midiNote))) return hit;
    }
    for (const auto& prefix : m_bankPrefixes) {
        if (const auto* hit = findExact(prefix + alias)) return hit;
    }
    return nullptr;
}

std::vector<VoicebankCache::AliasSuggestion> VoicebankCache::suggestAliases(
    const std::string& query, int midiNote, const std::string& prevLyric, bool related, size_t limit,
    const std::string& voiceColor) const {
    const std::string q = toLowerAscii(core::trim(query));
    if (q.empty()) return {};
    const size_t space = q.rfind(' ');
    const std::string last = space == std::string::npos ? q : q.substr(space + 1);
    const std::string lead = space == std::string::npos ? std::string() : q.substr(0, space);
    const std::string kana = core::romajiToHiragana(last);
    const std::string romaji = toRomaji(last);
    const std::string consonant = core::syllableConsonant(kana);
    const std::string vowel = core::extractTrailingVowel(prevLyric);
    const bool consonantOnly = core::extractTrailingVowel(last).empty(); // "k": syllables before transitions
    const auto starts = [](const std::string& s, const std::string& with) { return s.rfind(with, 0) == 0; };
    const auto same = [&](const std::string& word) { return word == last || word == kana; };

    std::lock_guard<std::mutex> lock(m_mutex);
    struct Hit {
        int score;
        const AliasKey* key;
    };
    std::vector<Hit> hits;
    for (const AliasKey& k : m_aliasKeys) {
        int score = -1;
        const bool sameLead = k.lead == lead;
        if (sameLead && same(k.last)) score = 0;
        else if (space != std::string::npos && starts(k.lower, q)) score = 1;
        else if (lead.empty() || related) {
            if (same(k.last)) score = consonantOnly ? 5 : !vowel.empty() && k.lead == vowel ? 1 : 3;
            else if (starts(k.last, last) || starts(k.last, kana)) score = k.lead.empty() ? 2 : 5;
            else if (!last.empty() && starts(k.romaji, romaji.empty() ? last : romaji)) score = k.lead.empty() ? 4 : 6;
            else if (last.size() > 1 && (k.lower.find(q) != std::string::npos || k.lower.find(kana) != std::string::npos)) score = 7;
            else if (related && !consonant.empty() &&
                     (k.last == consonant || core::syllableConsonant(k.romaji) == consonant)) score = k.lead.empty() ? 8 : 9;
        } else if (sameLead && !last.empty() && starts(k.romaji, last)) score = 2;
        // A transition out of the previous vowel is the more likely pick.
        if (score > 1) score = score * 2 + (!vowel.empty() && k.lead == vowel ? 0 : 1);
        if (score >= 0) hits.push_back({score, &k});
    }
    std::sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) {
        if (a.score != b.score) return a.score < b.score;
        if (a.key->lower.size() != b.key->lower.size()) return a.key->lower.size() < b.key->lower.size();
        return a.key->alias < b.key->alias;
    });

    std::vector<AliasSuggestion> out;
    for (const Hit& h : hits) {
        if (out.size() >= limit) break;
        // The short name when it leads to this same entry at this pitch, the full one otherwise.
        const bool shortWorks = findAliasLocked(h.key->base, midiNote, voiceColor) == h.key->entry;
        out.push_back({shortWorks ? h.key->base : h.key->alias, h.key->entry->wavFile});
    }
    return out;
}

const core::OtoEntry* VoicebankCache::findOto(const std::string& lyric, int midiNote,
                                              const std::string& prevLyric,
                                              const std::string& voiceColor) const {
    if (lyric.empty()) return nullptr;
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_autoVcv) {
        return findAliasLocked(lyric, midiNote, voiceColor);
    }

    const auto candidates = core::buildJapaneseAliasCandidates(lyric, prevLyric);
    for (const auto& cand : candidates) {
        if (const auto* hit = findAliasLocked(cand, midiNote, voiceColor)) {
            return hit;
        }
    }
    return nullptr;
}

std::string VoicebankCache::resolveWavPath(const std::string& relativeWavPath) const {
    namespace fs = std::filesystem;
    if (m_rootDir.empty()) return relativeWavPath;

    std::string normalized = relativeWavPath;
    std::replace(normalized.begin(), normalized.end(), '\\', '/');

    // A voicebank may come from someone else: an oto.ini must not reach outside its own folder
    // with an absolute path or "..". Returning an empty path makes the load fail cleanly.
    const fs::path requested(normalized);
    if (requested.is_absolute()) return {};
    for (const auto& part : requested) {
        if (part == "..") return {};
    }

    const fs::path direct = fs::path(m_rootDir) / requested;
    std::error_code ec;
    if (fs::exists(direct, ec)) {
        return direct.string();
    }

    const fs::path parent = direct.parent_path();
    const std::string targetName = toLowerAscii(direct.filename().string());
    fs::directory_iterator it(parent, ec);
    for (const fs::directory_iterator end; !ec && it != end; it.increment(ec)) {
        if (toLowerAscii(it->path().filename().string()) == targetName) {
            return it->path().string();
        }
    }
    return direct.string();
}

VoicebankCache::~VoicebankCache() { RecordingPool::shared().forget(this); }

std::shared_ptr<const core::WavData> VoicebankCache::getWav(const std::string& relativeWavPath) {
    if (auto wav = RecordingPool::shared().find(this, relativeWavPath)) return wav;

    const std::string fullPath = resolveWavPath(relativeWavPath);
    Recording read;
    std::error_code ec; // unknown: 0, as for any other file that cannot be asked
    read.written = std::filesystem::last_write_time(fullPath, ec);
    read.size = std::filesystem::file_size(fullPath, ec);
    auto data = std::make_shared<core::WavData>();
    if (!core::loadWavFile(fullPath, *data)) return nullptr;
    {
        static std::atomic<std::uint64_t> lastId{0};
        std::lock_guard<std::mutex> lock(m_mutex);
        Recording& known = m_recordings[relativeWavPath];
        if (known.id == 0 || known.written != read.written || known.size != read.size) {
            // Another file under the same name: what was worked out from the old one is no use.
            if (known.id != 0) m_frqCache.erase(relativeWavPath);
            read.id = ++lastId;
            known = read;
        }
        data->id = known.id;
    }
    return RecordingPool::shared().store(this, relativeWavPath, std::move(data));
}

bool VoicebankCache::hasWav(const std::string& relativeWavPath) {
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_recordings.count(relativeWavPath) > 0) return true;
    }
    return getWav(relativeWavPath) != nullptr;
}

std::shared_ptr<const core::FrqData> VoicebankCache::getFrq(const std::string& relativeWavPath,
                                                            const core::WavData& wav) {
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (const auto it = m_frqCache.find(relativeWavPath); it != m_frqCache.end()) {
            return it->second;
        }
    }

    auto frq = std::make_shared<core::FrqData>();
    const std::string fullWavPath = resolveWavPath(relativeWavPath);
    const std::string frqPath = core::frqPathForWav(fullWavPath);
    if (!std::filesystem::exists(frqPath) || !core::loadFrqFile(frqPath, *frq)) {
        *frq = core::generateFrq(wav);
    }

    std::lock_guard<std::mutex> lock(m_mutex);
    const auto [it, _] = m_frqCache.try_emplace(relativeWavPath, std::move(frq));
    return it->second;
}

std::shared_ptr<const std::vector<core::PhonemeSegment>> VoicebankCache::getPhonemes(const core::OtoEntry& oto) {
    std::string key = oto.wavFile + '\n' + oto.alias;
    for (double v : {oto.offsetMs, oto.cutoffMs, oto.preutteranceMs}) key += '\n' + std::to_string(v);
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (const auto it = m_phonemeCache.find(key); it != m_phonemeCache.end()) return it->second;
    }
    // The sounds are read from the alias: the prefixes and suffixes of the prefix.map, of the
    // character.yaml subbanks and of the bank's folders are not sounds ("S_a ts" sings "a ts").
    core::OtoEntry spoken = oto;
    {
        std::vector<std::string> prefixes, suffixes;
        std::lock_guard<std::mutex> lock(m_mutex);
        prefixes = m_bankPrefixes;
        const auto collect = [&](const core::PrefixMap& pm) {
            for (const auto& [note, ps] : pm.entries()) {
                if (!ps.prefix.empty()) prefixes.push_back(ps.prefix);
                if (!ps.suffix.empty()) suffixes.push_back(ps.suffix);
            }
        };
        collect(m_prefixMap);
        for (const auto& [color, pm] : m_colorPrefixMaps) collect(pm);
        spoken.alias = core::aliasWithoutAffixes(oto.alias, prefixes, suffixes);
    }
    const auto wav = getWav(oto.wavFile);
    auto found = std::make_shared<const std::vector<core::PhonemeSegment>>(
        wav ? core::detectPhonemes(*wav, spoken) : std::vector<core::PhonemeSegment>{});
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_phonemeCache.try_emplace(std::move(key), std::move(found)).first->second;
}

} // namespace utau::audio

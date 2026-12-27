// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>
#include <unordered_map>
#include <vector>

namespace utau::core {

struct PrefixSuffix {
    std::string prefix;
    std::string suffix;

    bool operator==(const PrefixSuffix&) const = default;
};

/// Classic UTAU prefix.map for multipitch voicebanks (maps MIDI note -> prefix/suffix).
class PrefixMap {
public:
    void clear() { m_map.clear(); }
    void parse(const std::string& rawBytes);
    bool loadFromFile(const std::string& filePath);

    std::string apply(const std::string& lyric, int midiNote) const;
    bool empty() const { return m_map.empty(); }

    const std::unordered_map<int, PrefixSuffix>& entries() const { return m_map; }
    void setEntry(int midiNote, const PrefixSuffix& ps);
    bool saveToFile(const std::string& filePath) const;

    static int noteNameToMidi(const std::string& name);
    static std::string midiToNoteName(int midiNote);
    /// Parses a note or range like "C4" or "A#2-C#3" into inclusive MIDI bounds.
    static bool parseToneRange(const std::string& range, int& lowMidi, int& highMidi);

private:
    std::unordered_map<int, PrefixSuffix> m_map;
};

/// Subbanks (voice colors + pitch prefix/suffix maps) and optional metadata from OpenUtau's character.yaml.
struct CharacterYamlData {
    std::string name;
    std::string author;
    std::string imagePath;
    std::string web;
    std::string portraitPath;      ///< "portrait": the big picture OpenUtau shows behind the notes
    double portraitOpacity = -1.0; ///< "portrait_opacity", 0..1; negative when the file does not say
    std::vector<std::string> voiceColors;                 ///< Non-empty color names in order of appearance
    std::unordered_map<std::string, PrefixMap> colorMaps; ///< "" = default color, others = named voice colors
    bool hasSubbanks = false;
};

bool parseCharacterYaml(const std::string& rawBytes, CharacterYamlData& out);
bool loadCharacterYamlFile(const std::string& filePath, CharacterYamlData& out);
bool saveCharacterYamlSubbanks(const std::string& filePath,
                               const std::vector<std::string>& voiceColors,
                               const std::unordered_map<std::string, PrefixMap>& colorMaps);

} // namespace utau::core

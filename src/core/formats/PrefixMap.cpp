// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/formats/PrefixMap.hpp"
#include "core/system/AtomicFile.hpp"
#include "core/formats/Encoding.hpp"
#include "core/system/StringUtils.hpp"

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <sstream>
#include <unordered_set>

namespace utau::core {

int PrefixMap::noteNameToMidi(const std::string& name) {
    if (name.size() < 2) return -1;
    static constexpr std::array<int, 7> kBase = {
        9, // A
        11,// B
        0, // C
        2, // D
        4, // E
        5, // F
        7  // G
    };
    const char letter = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
    if (letter < 'A' || letter > 'G') return -1;

    int semitone = kBase[static_cast<size_t>(letter - 'A')];
    size_t idx = 1;
    if (idx < name.size() && (name[idx] == '#' || name[idx] == 'b')) {
        semitone += (name[idx] == '#') ? 1 : -1;
        ++idx;
    }
    if (idx >= name.size()) return -1;

    int octave = 0;
    bool neg = false;
    if (name[idx] == '-') {
        neg = true;
        ++idx;
    }
    if (idx >= name.size() || !std::isdigit(static_cast<unsigned char>(name[idx]))) return -1;
    while (idx < name.size() && std::isdigit(static_cast<unsigned char>(name[idx]))) {
        octave = octave * 10 + (name[idx] - '0');
        if (octave > 10) return -1; // past the keyboard (and before the sum could overflow)
        ++idx;
    }
    if (neg) octave = -octave;
    return (octave + 1) * 12 + semitone;
}

std::string PrefixMap::midiToNoteName(int midiNote) {
    static constexpr std::array<const char*, 12> kNames = {
        "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
    };
    const int pc = ((midiNote % 12) + 12) % 12;
    const int octave = (midiNote / 12) - 1;
    return std::string(kNames[static_cast<size_t>(pc)]) + std::to_string(octave);
}

bool PrefixMap::parseToneRange(const std::string& range, int& lowMidi, int& highMidi) {
    const std::string s = trim(range);
    if (s.empty()) return false;

    // A dash after a digit separates two note names ("C#5-B7", "C-1-B0").
    size_t dash = std::string::npos;
    for (size_t i = 1; i < s.size(); ++i) {
        if (s[i] == '-' && std::isdigit(static_cast<unsigned char>(s[i - 1]))) {
            dash = i;
            break;
        }
    }

    if (dash == std::string::npos) {
        const int midi = noteNameToMidi(s);
        if (midi < 0 || midi > 127) return false;
        lowMidi = highMidi = midi;
        return true;
    }

    const int lo = noteNameToMidi(trim(s.substr(0, dash)));
    const int hi = noteNameToMidi(trim(s.substr(dash + 1)));
    if (lo < 0 || hi < 0) return false;
    lowMidi = std::clamp(std::min(lo, hi), 0, 127);
    highMidi = std::clamp(std::max(lo, hi), 0, 127);
    return true;
}

void PrefixMap::setEntry(int midiNote, const PrefixSuffix& ps) {
    if (ps.prefix.empty() && ps.suffix.empty()) {
        m_map.erase(midiNote);
    } else {
        m_map[midiNote] = ps;
    }
}

bool PrefixMap::saveToFile(const std::string& filePath) const {
    std::ostringstream os;
    for (int midi = 108; midi >= 24; --midi) {
        const auto it = m_map.find(midi);
        if (it == m_map.end()) continue;
        if (it->second.prefix.empty() && it->second.suffix.empty()) continue;
        os << midiToNoteName(midi) << "\t" << it->second.prefix << "\t" << it->second.suffix << "\n";
    }
    const std::string payload = os.str();
    std::ofstream file(filePath, std::ios::binary);
    if (!file) return false;
    file.write(payload.data(), static_cast<std::streamsize>(payload.size()));
    return static_cast<bool>(file);
}

void PrefixMap::parse(const std::string& rawBytes) {
    m_map.clear();
    const std::string text = toUtf8(rawBytes);
    std::istringstream stream(text);
    std::string line;
    while (std::getline(stream, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;

        const size_t t1 = line.find('\t');
        if (t1 == std::string::npos) continue;
        const size_t t2 = line.find('\t', t1 + 1);

        const std::string noteStr = trim(line.substr(0, t1));
        const int midi = noteNameToMidi(noteStr);
        if (midi < 0) continue;

        PrefixSuffix ps;
        if (t2 == std::string::npos) {
            ps.prefix = line.substr(t1 + 1);
        } else {
            ps.prefix = line.substr(t1 + 1, t2 - (t1 + 1));
            ps.suffix = line.substr(t2 + 1);
        }
        m_map[midi] = std::move(ps);
    }
}

bool PrefixMap::loadFromFile(const std::string& filePath) {
    std::ifstream file(filePath, std::ios::binary);
    if (!file) return false;
    std::ostringstream buffer;
    buffer << file.rdbuf();
    parse(buffer.str());
    return true;
}

std::string PrefixMap::apply(const std::string& lyric, int midiNote) const {
    const auto it = m_map.find(midiNote);
    if (it == m_map.end()) return lyric;
    return it->second.prefix + lyric + it->second.suffix;
}

namespace {

std::string stripUtf8Bom(std::string text) {
    if (text.size() >= 3 &&
        static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB &&
        static_cast<unsigned char>(text[2]) == 0xBF) {
        text.erase(0, 3);
    }
    return text;
}

std::string readYamlString(const YAML::Node& node, const char* key) {
    if (!node || !node.IsMap()) return {};
    const YAML::Node v = node[key];
    if (!v || v.IsNull() || !v.IsScalar()) return {};
    try {
        return v.as<std::string>();
    } catch (const YAML::Exception&) {
        return {};
    }
}

} // namespace

bool parseCharacterYaml(const std::string& rawBytes, CharacterYamlData& out) {
    out = CharacterYamlData{};
    if (rawBytes.empty()) return false;

    const std::string utf8 = stripUtf8Bom(toUtf8(rawBytes));
    YAML::Node root;
    try {
        root = YAML::Load(utf8);
    } catch (const YAML::Exception&) {
        return false;
    }
    if (!root || !root.IsMap()) return false;

    out.name = readYamlString(root, "name");
    out.author = readYamlString(root, "author");
    out.imagePath = readYamlString(root, "image");
    out.web = readYamlString(root, "web");
    out.portraitPath = readYamlString(root, "portrait");
    try {
        if (const YAML::Node op = root["portrait_opacity"]; op && op.IsScalar()) out.portraitOpacity = std::clamp(op.as<double>(), 0.0, 1.0);
    } catch (const YAML::Exception&) {
    }

    const YAML::Node subbanks = root["subbanks"];
    if (!subbanks || !subbanks.IsSequence()) return true;

    std::unordered_set<std::string> seenColors;
    for (const auto& sb : subbanks) {
        if (!sb || !sb.IsMap()) continue;
        out.hasSubbanks = true;

        const std::string color = readYamlString(sb, "color");
        const PrefixSuffix ps{readYamlString(sb, "prefix"), readYamlString(sb, "suffix")};

        if (!color.empty() && seenColors.insert(color).second) {
            out.voiceColors.push_back(color);
        }

        PrefixMap& pm = out.colorMaps[color];
        const YAML::Node ranges = sb["tone_ranges"];
        if (ranges && ranges.IsSequence() && ranges.size() > 0) {
            for (const auto& r : ranges) {
                if (!r || !r.IsScalar()) continue;
                int lo = 0, hi = 0;
                try {
                    if (PrefixMap::parseToneRange(r.as<std::string>(), lo, hi)) {
                        for (int midi = lo; midi <= hi; ++midi) {
                            pm.setEntry(midi, ps);
                        }
                    }
                } catch (const YAML::Exception&) {
                }
            }
        } else {
            // No tone_ranges: applies to the full standard UTAU pitch range (C1..B7).
            for (int midi = 24; midi <= 107; ++midi) {
                pm.setEntry(midi, ps);
            }
        }
    }
    return true;
}

bool loadCharacterYamlFile(const std::string& filePath, CharacterYamlData& out) {
    std::ifstream file(filePath, std::ios::binary);
    if (!file) return false;
    std::ostringstream buffer;
    buffer << file.rdbuf();
    return parseCharacterYaml(buffer.str(), out);
}

bool saveCharacterYamlSubbanks(const std::string& filePath,
                               const std::vector<std::string>& voiceColors,
                               const std::unordered_map<std::string, PrefixMap>& colorMaps) {
    YAML::Node root;
    {
        std::ifstream existing(filePath, std::ios::binary);
        if (existing) {
            std::ostringstream buffer;
            buffer << existing.rdbuf();
            try {
                root = YAML::Load(stripUtf8Bom(toUtf8(buffer.str())));
            } catch (const YAML::Exception&) {
                root = YAML::Node(YAML::NodeType::Map);
            }
        }
    }
    if (!root || !root.IsMap()) {
        root = YAML::Node(YAML::NodeType::Map);
        root["singer_type"] = "utau";
    }

    std::vector<std::string> orderedColors;
    orderedColors.emplace_back(); // default "" first
    for (const auto& c : voiceColors) {
        if (!c.empty()) orderedColors.push_back(c);
    }

    YAML::Node subbanks(YAML::NodeType::Sequence);
    constexpr int kMinMidi = 24;  // C1
    constexpr int kMaxMidi = 107; // B7

    for (const auto& color : orderedColors) {
        const auto it = colorMaps.find(color);
        const bool anyEntry = it != colorMaps.end() && std::any_of(it->second.entries().begin(), it->second.entries().end(),
                                                                   [](const auto& e) { return !e.second.prefix.empty() || !e.second.suffix.empty(); });
        if (!anyEntry) {
            // A voice color with nothing to add still has to be listed, or it is gone the next time.
            if (!color.empty()) {
                YAML::Node sb(YAML::NodeType::Map);
                sb["color"] = color;
                sb["prefix"] = "";
                sb["suffix"] = "";
                subbanks.push_back(sb);
            }
            continue;
        }
        const auto& entries = it->second.entries();

        // Group contiguous pitch runs with identical (prefix, suffix) from high to low.
        int hi = kMaxMidi;
        while (hi >= kMinMidi) {
            const auto curIt = entries.find(hi);
            if (curIt == entries.end() || (curIt->second.prefix.empty() && curIt->second.suffix.empty())) {
                --hi;
                continue;
            }
            const PrefixSuffix ps = curIt->second;
            int lo = hi;
            while (lo - 1 >= kMinMidi) {
                const auto prevIt = entries.find(lo - 1);
                if (prevIt == entries.end() || prevIt->second != ps) break;
                --lo;
            }
            YAML::Node sb(YAML::NodeType::Map);
            sb["color"] = color;
            sb["prefix"] = ps.prefix;
            sb["suffix"] = ps.suffix;
            YAML::Node ranges(YAML::NodeType::Sequence);
            if (lo == hi) {
                ranges.push_back(PrefixMap::midiToNoteName(lo));
            } else {
                ranges.push_back(PrefixMap::midiToNoteName(lo) + "-" + PrefixMap::midiToNoteName(hi));
            }
            sb["tone_ranges"] = ranges;
            subbanks.push_back(sb);
            hi = lo - 1;
        }
    }

    root["subbanks"] = subbanks;

    YAML::Emitter emitter;
    emitter << root;
    if (!emitter.good()) return false;
    std::string text(emitter.c_str());
    text.push_back('\n');
    return writeFileAtomically(filePath, text);
}

} // namespace utau::core

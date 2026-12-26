// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>
#include <vector>

namespace utau::core {

/// The pictures of one look: paths relative to the voicebank, empty when this look names none.
struct PortraitLook {
    std::string icon;     ///< The square face (toolbar and layer list)
    std::string portrait; ///< The standing picture behind the notes
    bool operator==(const PortraitLook&) const = default;
};

/// Pictures for the notes of some voice colors, or whose alias has a prefix or suffix.
struct PortraitRule {
    std::string name;
    std::vector<std::string> colors;
    std::vector<std::string> prefixes;
    std::vector<std::string> suffixes;
    PortraitLook look;
    bool operator==(const PortraitRule&) const = default;
};

/// portraits.yaml, at the root of a voicebank: which pictures the singer shows for what it sings.
struct PortraitMap {
    bool transparentBackground = false; ///< Cut the flat background of pictures with no transparency
    PortraitLook fallback;              ///< "default"
    std::vector<PortraitRule> rules;    ///< The first that matches wins

    bool empty() const { return fallback == PortraitLook{} && rules.empty(); }
    /// The rule for a note of `color` sung with `aliases` (the alias, and its forms without the
    /// pitch's own prefix and suffix); -1 when none does. A rule with no condition matches nothing.
    int match(const std::string& color, const std::vector<std::string>& aliases) const;
    /// The rule's pictures, completed with the default ones.
    PortraitLook lookOf(int rule) const;
    bool usesAliases() const;
    bool operator==(const PortraitMap&) const = default;
};

/// A picture's path as portraits.yaml may name it: inside the voicebank. Empty when it is not.
std::string portraitPathInBank(std::string path);

bool parsePortraitMap(const std::string& rawBytes, PortraitMap& out);
bool loadPortraitMapFile(const std::string& filePath, PortraitMap& out);
bool savePortraitMapFile(const std::string& filePath, const PortraitMap& map);

} // namespace utau::core

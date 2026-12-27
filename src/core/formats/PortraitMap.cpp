// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/formats/PortraitMap.hpp"

#include "core/formats/Archive.hpp"
#include "core/formats/Encoding.hpp"
#include "core/system/AtomicFile.hpp"

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <fstream>
#include <sstream>

namespace utau::core {

namespace {

std::string text(const YAML::Node& map, const char* key) {
    const YAML::Node n = map[key];
    return n && n.IsScalar() ? n.Scalar() : std::string();
}

std::vector<std::string> list(const YAML::Node& map, const char* key) {
    std::vector<std::string> out;
    const YAML::Node n = map[key];
    if (!n) return out;
    if (n.IsScalar()) out.push_back(n.Scalar());
    else if (n.IsSequence()) {
        for (const auto& item : n) {
            if (item.IsScalar()) out.push_back(item.Scalar());
        }
    }
    return out;
}

PortraitLook look(const YAML::Node& map) {
    return {portraitPathInBank(text(map, "icon")), portraitPathInBank(text(map, "portrait"))};
}

void emitLook(YAML::Emitter& out, const PortraitLook& l) {
    if (!l.icon.empty()) out << YAML::Key << "icon" << YAML::Value << l.icon;
    if (!l.portrait.empty()) out << YAML::Key << "portrait" << YAML::Value << l.portrait;
}

void emitList(YAML::Emitter& out, const char* key, const std::vector<std::string>& values) {
    if (!values.empty()) out << YAML::Key << key << YAML::Value << YAML::Flow << values;
}

} // namespace

std::string portraitPathInBank(std::string path) {
    std::replace(path.begin(), path.end(), '\\', '/');
    return sanitizeArchivePath(path, 0);
}

int PortraitMap::match(const std::string& color, const std::vector<std::string>& aliases) const {
    const auto any = [&aliases](const std::vector<std::string>& parts, bool start) {
        return std::any_of(parts.begin(), parts.end(), [&](const std::string& part) {
            return !part.empty() && std::any_of(aliases.begin(), aliases.end(), [&](const std::string& a) {
                return start ? a.starts_with(part) : a.ends_with(part);
            });
        });
    };
    for (size_t i = 0; i < rules.size(); ++i) {
        const PortraitRule& r = rules[i];
        const bool affixes = !r.prefixes.empty() || !r.suffixes.empty();
        if (r.colors.empty() && !affixes) continue;
        if (!r.colors.empty() && std::find(r.colors.begin(), r.colors.end(), color) == r.colors.end()) continue;
        if (affixes && !any(r.prefixes, true) && !any(r.suffixes, false)) continue;
        return static_cast<int>(i);
    }
    return -1;
}

PortraitLook PortraitMap::lookOf(int rule) const {
    PortraitLook out = fallback;
    if (rule >= 0 && rule < static_cast<int>(rules.size())) {
        const PortraitLook& l = rules[static_cast<size_t>(rule)].look;
        if (!l.icon.empty()) out.icon = l.icon;
        if (!l.portrait.empty()) out.portrait = l.portrait;
    }
    return out;
}

bool PortraitMap::usesAliases() const {
    return std::any_of(rules.begin(), rules.end(),
                       [](const PortraitRule& r) { return !r.prefixes.empty() || !r.suffixes.empty(); });
}

bool parsePortraitMap(const std::string& rawBytes, PortraitMap& out) {
    out = PortraitMap{};
    std::string utf8 = toUtf8(rawBytes);
    if (utf8.starts_with("\xEF\xBB\xBF")) utf8.erase(0, 3);
    try {
        const YAML::Node root = YAML::Load(utf8);
        if (!root || !root.IsMap()) return false;
        if (const YAML::Node t = root["transparent_background"]; t && t.IsScalar()) out.transparentBackground = t.as<bool>(false);
        if (const YAML::Node d = root["default"]; d && d.IsMap()) out.fallback = look(d);
        if (const YAML::Node rules = root["rules"]; rules && rules.IsSequence()) {
            for (const auto& r : rules) {
                if (!r.IsMap() || out.rules.size() >= 256) continue;
                out.rules.push_back({text(r, "name"), list(r, "colors"), list(r, "prefixes"), list(r, "suffixes"), look(r)});
            }
        }
    } catch (const YAML::Exception&) {
        out = PortraitMap{};
        return false;
    }
    return true;
}

bool loadPortraitMapFile(const std::string& filePath, PortraitMap& out) {
    std::ifstream file(filePath, std::ios::binary);
    if (!file) return false;
    std::ostringstream buffer;
    buffer << file.rdbuf();
    return parsePortraitMap(buffer.str(), out);
}

bool savePortraitMapFile(const std::string& filePath, const PortraitMap& map) {
    YAML::Emitter out;
    out << YAML::BeginMap;
    out << YAML::Key << "version" << YAML::Value << 1;
    out << YAML::Key << "transparent_background" << YAML::Value << map.transparentBackground;
    out << YAML::Key << "default" << YAML::Value << YAML::BeginMap;
    emitLook(out, map.fallback);
    out << YAML::EndMap;
    out << YAML::Key << "rules" << YAML::Value << YAML::BeginSeq;
    for (const PortraitRule& r : map.rules) {
        out << YAML::BeginMap;
        out << YAML::Key << "name" << YAML::Value << r.name;
        emitList(out, "colors", r.colors);
        emitList(out, "prefixes", r.prefixes);
        emitList(out, "suffixes", r.suffixes);
        emitLook(out, r.look);
        out << YAML::EndMap;
    }
    out << YAML::EndSeq << YAML::EndMap;
    return out.good() && writeFileAtomically(filePath, std::string(out.c_str()) + '\n');
}

} // namespace utau::core

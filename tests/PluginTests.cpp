// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// UTAU plugins: found in their folder by plugin.txt, and recognized by name when installed by hand.
#include "core/system/TempFiles.hpp"
#include "core/system/UtauPlugin.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>

using namespace utau::core;
namespace fs = std::filesystem;

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    if (ok) return;
    std::cerr << "Plugin test failed: " << what << '\n';
    ++failures;
}
void plugin(const fs::path& dir, const std::string& text) {
    fs::create_directories(dir);
    std::ofstream(dir / "plugin.txt", std::ios::binary) << text;
}
} // namespace

int main() {
    const fs::path root = uniqueTempPath("plugin-test", "");
    plugin(root / "AutoVibrato_v121", "name=Auto Vibrato\nexecute=AutoVibrato.exe\n");
    plugin(root / "tools", "name=Lyric Parser 2.1\nexecute=parser.exe\n");
    plugin(root / "lab2ust", "name=NNSVS labels\nexecute=lab2ust.exe\n");
    plugin(root / "other", "name=Something else\nexecute=other.exe\n");

    const auto found = discoverUtauPlugins({root.string()});
    check(found.size() == 4, "four plugins found");
    const auto has = [&](const std::vector<std::string>& tokens) {
        for (const auto& p : found) {
            if (utauPluginMatches(p, tokens)) return true;
        }
        return false;
    };
    check(has({"autovibrato"}), "by folder, case and '_' ignored");
    check(has({"lyricparser"}), "by plugin.txt name, spaces ignored");
    check(has({"lab2ust"}), "by program");
    check(!has({"vibratostocker"}), "not one that is missing");
    check(!has({""}), "an empty word matches nothing");

    std::error_code ec;
    fs::remove_all(root, ec);
    if (failures == 0) std::cout << "Plugin tests passed\n";
    return failures == 0 ? 0 : 1;
}

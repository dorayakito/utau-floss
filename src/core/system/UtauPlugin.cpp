// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/system/UtauPlugin.hpp"
#include "core/formats/Encoding.hpp"
#include "core/model/PitchCurve.hpp"
#include "core/system/StringUtils.hpp"
#include "core/formats/UstParser.hpp"
#include "core/formats/UstWriter.hpp"
#include "core/system/Process.hpp"

#include <cstdlib>
#include <string>
#include <vector>
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#if !defined(_WIN32)
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace utau::core {

std::string findWine() {
#if defined(_WIN32)
    return {}; // not needed: Windows runs .exe files itself
#else
    namespace fs = std::filesystem;
    const auto runs = [](const fs::path& p) {
        std::error_code ec;
        return fs::is_regular_file(p, ec) && access(p.c_str(), X_OK) == 0;
    };
    if (const char* chosen = std::getenv("UTAU_WINE"); chosen && runs(chosen)) return chosen;
    std::vector<fs::path> folders;
    std::istringstream path(std::getenv("PATH") ? std::getenv("PATH") : "");
    for (std::string dir; std::getline(path, dir, ':');) if (!dir.empty()) folders.emplace_back(dir);
    for (const char* dir : {"/opt/homebrew/bin", "/usr/local/bin", "/opt/local/bin"}) folders.emplace_back(dir);
#ifdef __APPLE__
    const fs::path home = std::getenv("HOME") ? std::getenv("HOME") : "/";
    for (const fs::path& apps : {fs::path("/Applications"), home / "Applications"}) {
        for (const char* app : {"Wine Stable.app", "Wine Staging.app", "Wine Devel.app", "Wine.app"}) {
            folders.push_back(apps / app / "Contents/Resources/wine/bin");
        }
        folders.push_back(apps / "CrossOver.app/Contents/SharedSupport/CrossOver/bin");
    }
    folders.push_back(home / "Library/Application Support/com.isaacmarovitz.Whisky/Libraries/Wine/bin");
#endif
    for (const fs::path& dir : folders) {
        for (const char* name : {"wine", "wine64"}) if (runs(dir / name)) return (dir / name).string();
    }
    return {};
#endif
}

std::vector<std::string> wineCommand(const std::string& wine) {
    const char* own = std::getenv("WINEDLLOVERRIDES");
    return {"env", "WINEDLLOVERRIDES=" + (own && *own ? std::string(own) + ";" : std::string()) + "winedbg.exe=d", wine};
}

namespace {

bool parsePluginTxt(const fs::path& txtPath, UtauPluginInfo& out) {
    std::ifstream file(txtPath, std::ios::binary);
    if (!file) return false;
    std::ostringstream buf;
    buf << file.rdbuf();
    const std::string content = toUtf8(buf.str());
    std::istringstream stream(content);
    std::string line;
    out.pluginDir = txtPath.parent_path().string();
    while (std::getline(stream, line)) {
        line = trim(line);
        if (line.empty()) continue;
        const auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = toLowerAscii(trim(line.substr(0, eq)));
        const std::string val = trim(line.substr(eq + 1));
        if (key == "name") out.name = val;
        else if (key == "execute") out.execute = val;
        else if (key == "ustversion") out.ustVersion = val;
        else if (key == "notes" && toLowerAscii(val) == "all") out.allNotes = true;
    }
    return !out.name.empty() && !out.execute.empty();
}

} // namespace

bool utauPluginMatches(const UtauPluginInfo& plugin, const std::vector<std::string>& tokens) {
    const auto plain = [](const std::string& text) {
        std::string out;
        for (unsigned char c : text) {
            if (c == ' ' || c == '_' || c == '-' || c == '.' || c == '\t') continue;
            out += static_cast<char>(c < 0x80 ? std::tolower(c) : c); // UTF-8 bytes kept as they are
        }
        return out;
    };
    const std::string folder = plain(fs::path(plugin.pluginDir).filename().string());
    const std::string name = plain(plugin.name);
    const std::string program = plain(fs::path(plugin.execute).stem().string());
    for (const std::string& token : tokens) {
        const std::string t = plain(token);
        if (t.empty()) continue;
        if (folder.find(t) != std::string::npos || name.find(t) != std::string::npos || program.find(t) != std::string::npos) return true;
    }
    return false;
}

std::vector<UtauPluginInfo> discoverUtauPlugins(const std::vector<std::string>& searchDirs) {
    std::vector<UtauPluginInfo> plugins;
    std::error_code ec;
    for (const auto& dirStr : searchDirs) {
        if (dirStr.empty()) continue;
        const fs::path dir(dirStr);
        if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec)) continue;

        const fs::path direct = dir / "plugin.txt";
        if (fs::is_regular_file(direct, ec)) {
            UtauPluginInfo info;
            if (parsePluginTxt(direct, info)) plugins.push_back(std::move(info));
        }

        for (const auto& sub : fs::directory_iterator(dir, ec)) {
            if (!sub.is_directory(ec)) continue;
            const fs::path txt = sub.path() / "plugin.txt";
            if (fs::is_regular_file(txt, ec)) {
                UtauPluginInfo info;
                if (parsePluginTxt(txt, info)) plugins.push_back(std::move(info));
            }
        }
    }
    std::sort(plugins.begin(), plugins.end(), [](const UtauPluginInfo& a, const UtauPluginInfo& b) {
        return a.name < b.name;
    });
    return plugins;
}

bool writePluginTempUst(const std::string& filePath,
                        const Project& project,
                        const std::vector<Note>& allNotes,
                        const std::vector<size_t>& targetIndices,
                        const std::string& voiceDir,
                        const std::string& cacheDir,
                        const std::string& ustVersion,
                        std::string* errorMsg) {
    if (targetIndices.empty()) {
        if (errorMsg) *errorMsg = "No target notes for plugin.";
        return false;
    }

    std::ostringstream os;
    os << std::fixed << std::setprecision(2);
    os << "[#VERSION]\nUST Version" << (ustVersion.empty() ? "1.2" : ustVersion) << "\n";
    os << "[#SETTING]\n";
    os << "Tempo=" << project.tempo << "\n";
    os << "Tracks=1\n";
    os << "ProjectName=" << project.name << "\n";
    os << "VoiceDir=" << voiceDir << "\n";
    os << "CacheDir=" << cacheDir << "\n";
    os << "Mode2=" << (project.mode2 ? "True" : "False") << "\n";
    os << "Flags=" << project.globalFlags << "\n";

    const size_t firstIdx = targetIndices.front();
    const size_t lastIdx = targetIndices.back();
    if (firstIdx > 0 && firstIdx - 1 < allNotes.size()) {
        os << "[#PREV]\n";
        writeUstNoteBody(os, allNotes[firstIdx - 1], true);
    }
    for (size_t i = 0; i < targetIndices.size(); ++i) {
        const size_t idx = targetIndices[i];
        if (idx >= allNotes.size()) continue;
        os << "[#" << std::setw(4) << std::setfill('0') << i << "]\n" << std::setfill(' ');
        writeUstNoteBody(os, allNotes[idx], true);
    }
    if (lastIdx + 1 < allNotes.size()) {
        os << "[#NEXT]\n";
        writeUstNoteBody(os, allNotes[lastIdx + 1], true);
    }

    const std::string payload = os.str();
    std::ofstream out(filePath, std::ios::binary);
    if (!out) {
        if (errorMsg) *errorMsg = "Could not write plugin temporary UST file.";
        return false;
    }
    out.write(payload.data(), static_cast<std::streamsize>(payload.size()));
    return static_cast<bool>(out);
}

bool applyPluginTempUst(const std::string& filePath,
                        std::vector<Note>& allNotes,
                        const std::vector<size_t>& targetIndices,
                        std::string* errorMsg,
                        double tempo) {
    std::ifstream file(filePath, std::ios::binary);
    if (!file) {
        if (errorMsg) *errorMsg = "Could not read plugin output UST file.";
        return false;
    }
    std::ostringstream buf;
    buf << file.rdbuf();
    const std::string text = toUtf8(buf.str());

    enum class SecType { Ignore, Note, Insert };
    struct ParsedEntry {
        SecType type = SecType::Ignore;
        bool deleted = false;
        int origTargetSlot = -1;
        Note note;
    };

    std::vector<ParsedEntry> entries;
    ParsedEntry cur;
    UstPendingPitch pendingPitch;
    bool inEntry = false;

    auto flushEntry = [&]() {
        if (inEntry && cur.type != SecType::Ignore) {
            finalizeUstNotePitch(cur.note, pendingPitch);
            entries.push_back(cur);
        }
        cur = ParsedEntry{};
        pendingPitch = UstPendingPitch{};
        inEntry = false;
    };

    std::istringstream stream(text);
    std::string line;
    while (std::getline(stream, line)) {
        line = trim(line);
        if (line.empty()) continue;
        if (line.front() == '[' && line.back() == ']') {
            const std::string sec = line.substr(1, line.size() - 2);
            if (sec == "#DELETE") {
                if (inEntry && cur.type == SecType::Note) {
                    cur.deleted = true;
                }
                continue;
            }
            flushEntry();
            if (sec == "#VERSION" || sec == "#SETTING" || sec == "#PREV" || sec == "#NEXT" || sec == "#TRACKEND") {
                cur.type = SecType::Ignore;
            } else if (sec == "#INSERT") {
                cur.type = SecType::Insert;
                cur.note.lyric = "a";
                cur.note.lengthTicks = 480;
                cur.note.noteNum = 60;
                inEntry = true;
            } else if (sec.size() >= 2 && sec[0] == '#') {
                const int slot = parseIntOr(sec.substr(1), -1);
                if (slot >= 0 && static_cast<size_t>(slot) < targetIndices.size()) {
                    cur.type = SecType::Note;
                    cur.origTargetSlot = slot;
                    cur.note = allNotes[targetIndices[static_cast<size_t>(slot)]];
                    inEntry = true;
                }
            }
            continue;
        }
        if (!inEntry || cur.type == SecType::Ignore) continue;
        const auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::optional<double> ignoredTempo; // the plugin sees the project's tempo, not per-note tempo
        parseUstNoteProperty(trim(line.substr(0, eq)), trim(line.substr(eq + 1)), cur.note, pendingPitch, ignoredTempo);
    }
    flushEntry();

    if (entries.empty() || targetIndices.empty()) {
        return true;
    }

    int nextId = 1;
    for (const auto& n : allNotes) {
        nextId = std::max(nextId, n.id + 1);
    }

    const size_t firstIdx = targetIndices.front();
    const size_t lastIdx = targetIndices.back();
    const int blockStartTick = allNotes[firstIdx].startTick;

    std::vector<Note> replacement;
    int cursorTick = blockStartTick;
    for (auto& e : entries) {
        if (e.deleted) continue;
        if (e.type == SecType::Insert) {
            e.note.id = nextId++;
        }
        e.note.startTick = cursorTick;
        cursorTick += std::max(15, e.note.lengthTicks);
        replacement.push_back(std::move(e.note));
    }

    const int oldBlockEndTick = allNotes[lastIdx].startTick + allNotes[lastIdx].lengthTicks;
    const int deltaTicks = cursorTick - oldBlockEndTick;

    std::vector<Note> merged;
    merged.reserve(allNotes.size() + replacement.size());
    for (size_t i = 0; i < firstIdx; ++i) {
        merged.push_back(allNotes[i]);
    }
    const size_t replacedCount = replacement.size();
    for (auto& r : replacement) {
        merged.push_back(std::move(r));
    }
    for (size_t i = lastIdx + 1; i < allNotes.size(); ++i) {
        Note tail = allNotes[i];
        tail.startTick = std::max(0, tail.startTick + deltaTicks);
        merged.push_back(std::move(tail));
    }

    snapMode2Starts(merged, tempo, firstIdx, replacedCount);
    allNotes = std::move(merged);
    return true;
}

bool executeUtauPlugin(const UtauPluginInfo& plugin,
                       const std::string& tempUstPath,
                       std::string* errorMsg) {
    fs::path exePath(plugin.execute);
    if (exePath.is_relative()) {
        exePath = fs::path(plugin.pluginDir) / exePath;
    }
    if (!fs::exists(exePath)) {
        if (errorMsg) *errorMsg = "Plugin executable not found: " + exePath.string();
        return false;
    }

    const std::string ext = toLowerAscii(exePath.extension().string());
    std::vector<std::string> argv;
#if defined(_WIN32)
    // Windows runs .exe files itself; Wine is only needed on the other systems.
    if (ext == ".exe") {
        argv = {exePath.string(), tempUstPath};
    } else if (ext == ".py") {
        argv = {"python", exePath.string(), tempUstPath};
    } else {
        argv = {exePath.string(), tempUstPath};
    }
#else
    if (ext == ".exe") {
        argv = wineCommand(findWine());
        argv.insert(argv.end(), {exePath.string(), tempUstPath});
    } else if (ext == ".py") {
        argv = {"python3", exePath.string(), tempUstPath};
    } else {
        argv = {exePath.string(), tempUstPath};
    }
#endif

    const int status = runProcess(argv, plugin.pluginDir);
    if (status < 0) {
        if (errorMsg) *errorMsg = "Failed to start plugin process.";
        return false;
    }
    if (status != 0) {
        if (errorMsg) *errorMsg = "Plugin exited with status " + std::to_string(status);
        return false;
    }
    return true;
}

} // namespace utau::core

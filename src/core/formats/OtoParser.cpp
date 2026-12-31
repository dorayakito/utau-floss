// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/formats/OtoParser.hpp"
#include "core/formats/Encoding.hpp"
#include "core/system/AtomicFile.hpp"
#include "core/system/StringUtils.hpp"

#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace utau::core {

std::vector<OtoEntry> parseOtoIni(const std::string& rawBytes) {
    const std::string text = toUtf8(rawBytes);
    std::vector<OtoEntry> entries;

    std::istringstream stream(text);
    std::string line;
    while (std::getline(stream, line)) {
        line = trim(std::move(line));
        if (line.empty() || line[0] == ';' || line[0] == '#') {
            continue;
        }

        const auto eqPos = line.find('=');
        if (eqPos == std::string::npos || eqPos == 0) {
            continue;
        }

        OtoEntry entry;
        entry.wavFile = trim(line.substr(0, eqPos));
        const std::string rhs = line.substr(eqPos + 1);

        std::vector<std::string> fields;
        std::stringstream rhsStream(rhs);
        std::string item;
        while (std::getline(rhsStream, item, ',')) {
            fields.push_back(trim(std::move(item)));
        }

        if (!fields.empty()) {
            entry.alias = fields[0];
        }
        if (entry.alias.empty()) {
            entry.alias = std::filesystem::path(entry.wavFile).stem().string();
        }
        if (fields.size() > 1) entry.offsetMs = parseDoubleOr(fields[1], 0.0);
        if (fields.size() > 2) entry.consonantMs = parseDoubleOr(fields[2], 0.0);
        if (fields.size() > 3) entry.cutoffMs = parseDoubleOr(fields[3], 0.0);
        if (fields.size() > 4) entry.preutteranceMs = parseDoubleOr(fields[4], 0.0);
        if (fields.size() > 5) entry.overlapMs = parseDoubleOr(fields[5], 0.0);

        entries.push_back(std::move(entry));
    }

    return entries;
}

std::vector<OtoEntry> loadOtoIniFile(const std::string& filePath) {
    std::ifstream file(filePath, std::ios::binary);
    if (!file) {
        return {};
    }
    std::ostringstream buffer;
    buffer << file.rdbuf();
    return parseOtoIni(buffer.str());
}

std::string serializeOtoIni(const std::vector<OtoEntry>& entries) {
    std::ostringstream os;
    os << std::fixed << std::setprecision(2);
    for (const auto& e : entries) {
        os << e.wavFile << "=" << e.alias << ","
           << e.offsetMs << "," << e.consonantMs << ","
           << e.cutoffMs << "," << e.preutteranceMs << ","
           << e.overlapMs << "\n";
    }
    return os.str();
}

std::string otoBytesLike(const std::string& text, const std::string& previous) {
    // Written the way the file already was: other programs (classic UTAU among them) read
    // oto.ini as Shift-JIS, and some editors keep CRLF line ends.
    if (text.empty()) return {};
    std::string out = text;
    if (previous.find("\r\n") != std::string::npos) {
        std::string crlf;
        crlf.reserve(out.size() + out.size() / 16);
        for (char c : out) {
            if (c == '\n') crlf += '\r';
            crlf += c;
        }
        out = std::move(crlf);
    }
    if (isShiftJisText(previous)) {
        std::string sjis;
        // A character Shift-JIS has no place for: UTF-8 keeps it rather than lose it.
        if (utf8ToShiftJis(out, sjis)) return sjis;
    } else if (previous.rfind("\xEF\xBB\xBF", 0) == 0) {
        out.insert(0, "\xEF\xBB\xBF");
    }
    return out;
}

bool saveOtoIniFile(const std::string& filePath, const std::vector<OtoEntry>& entries) {
    std::string previous;
    if (std::ifstream old(filePath, std::ios::binary); old) {
        std::ostringstream buffer;
        buffer << old.rdbuf();
        previous = buffer.str();
    }
    const std::string bytes = otoBytesLike(serializeOtoIni(entries), previous);
    // What is about to be replaced is kept beside it; unchanged files leave the older copy alone.
    if (!previous.empty() && previous != bytes && !writeFileAtomically(filePath + ".bak", previous)) return false;
    // Atomically: a failed write (a full disk, a removed drive) leaves the old oto.ini whole.
    return writeFileAtomically(filePath, bytes);
}

} // namespace utau::core

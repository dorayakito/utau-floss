// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/formats/Cp932.hpp"

#include "core/formats/Encoding.hpp"

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <unordered_map>
#include <utility>

namespace utau::core {

namespace {

constexpr uint16_t kTable[] = {
#include "core/formats/Cp932Table.inc"
};
constexpr int kTrails = 188;
constexpr int kRows = 31 + 16 + 3;
static_assert(std::size(kTable) == static_cast<size_t>(kRows * kTrails));

/// Row of a lead byte in the table, -1 if it has none.
int rowOf(int lead) {
    if (lead >= 0x81 && lead <= 0x9F) return lead - 0x81;
    if (lead >= 0xE0 && lead <= 0xEF) return lead - 0xE0 + 31;
    if (lead >= 0xFA && lead <= 0xFC) return lead - 0xFA + 47;
    return -1;
}

int leadOf(int row) { return row < 31 ? row + 0x81 : row < 47 ? row - 31 + 0xE0 : row - 47 + 0xFA; }

int trailIndex(int trail) {
    if (trail < 0x40 || trail == 0x7F || trail > 0xFC) return -1;
    return trail - 0x40 - (trail > 0x7F ? 1 : 0);
}

char trailByte(int index) { return static_cast<char>(index + 0x40 + (index >= 0x3F ? 1 : 0)); }

void appendUtf8(std::string& s, uint32_t cp) {
    if (cp < 0x80) {
        s += static_cast<char>(cp);
    } else if (cp < 0x800) {
        s += static_cast<char>(0xC0 | (cp >> 6));
        s += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        s += static_cast<char>(0xE0 | (cp >> 12));
        s += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        s += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

/// Character -> place in the table. A character with two keeps the first outside 0xED and 0xEE, as in Windows.
const std::unordered_map<uint16_t, int>& places() {
    static const std::unordered_map<uint16_t, int> map = [] {
        std::unordered_map<uint16_t, int> m;
        for (int i = 0; i < kRows * kTrails; ++i) {
            const int lead = leadOf(i / kTrails);
            if (kTable[i] != 0 && lead != 0xED && lead != 0xEE) m.emplace(kTable[i], i);
        }
        return m;
    }();
    return map;
}

} // namespace

bool cp932ToUtf8(const std::string& raw, std::string& out) {
    std::string result;
    result.reserve(raw.size() * 2);
    for (size_t i = 0; i < raw.size(); ++i) {
        const int c = static_cast<unsigned char>(raw[i]);
        if (c < 0x80) {
            result += raw[i];
        } else if (c >= 0xA1 && c <= 0xDF) { // half-width katakana
            appendUtf8(result, static_cast<uint32_t>(0xFF61 + c - 0xA1));
        } else {
            if (++i >= raw.size()) return false;
            const int trail = trailIndex(static_cast<unsigned char>(raw[i]));
            if (trail < 0) return false;
            if (c >= 0xF0 && c <= 0xF9) { // the user's own characters
                appendUtf8(result, static_cast<uint32_t>(0xE000 + (c - 0xF0) * kTrails + trail));
                continue;
            }
            const int row = rowOf(c);
            const uint16_t cp = row < 0 ? uint16_t{0} : kTable[row * kTrails + trail];
            if (cp == 0) return false;
            appendUtf8(result, cp);
        }
    }
    out = std::move(result);
    return true;
}

bool utf8ToCp932(const std::string& utf8, std::string& out) {
    if (!isValidUtf8(utf8)) return false;
    std::string result;
    result.reserve(utf8.size());
    for (size_t i = 0; i < utf8.size();) {
        const auto c = static_cast<unsigned char>(utf8[i]);
        if (c < 0x80) {
            result += utf8[i++];
            continue;
        }
        if (c >= 0xF0) return false; // beyond the 16 bits CP932 reaches
        const int length = c >= 0xE0 ? 3 : 2;
        uint32_t cp = length == 3 ? c & 0x0Fu : c & 0x1Fu;
        for (int k = 1; k < length; ++k) cp = (cp << 6) | (static_cast<unsigned char>(utf8[i + static_cast<size_t>(k)]) & 0x3Fu);
        i += static_cast<size_t>(length);
        if (cp >= 0xFF61 && cp <= 0xFF9F) {
            result += static_cast<char>(cp - 0xFF61 + 0xA1);
        } else if (cp >= 0xE000 && cp < 0xE000 + 10 * kTrails) {
            const int at = static_cast<int>(cp - 0xE000);
            result += static_cast<char>(0xF0 + at / kTrails);
            result += trailByte(at % kTrails);
        } else {
            const auto place = places().find(static_cast<uint16_t>(cp));
            if (place == places().end()) return false;
            result += static_cast<char>(leadOf(place->second / kTrails));
            result += trailByte(place->second % kTrails);
        }
    }
    out = std::move(result);
    return true;
}

} // namespace utau::core

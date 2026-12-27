// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/formats/JsonLite.hpp"

#include "core/system/StringUtils.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <locale>
#include <sstream>
#include <string_view>

namespace utau::core::json {

namespace {

const Value kNull{};

/// The number in `s`, the same in every language of the system (strtod follows it: with a comma as the
/// decimal separator it read 120.5 as 120).
double toNumber(std::string_view s) {
    // Up to 15 digits and a power of ten a double holds exactly: one division gives the nearest double.
    static constexpr double kPowers[] = {1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10, 1e11, 1e12, 1e13, 1e14, 1e15};
    const bool negative = !s.empty() && s.front() == '-';
    std::int64_t digits = 0;
    int count = 0, decimals = -1;
    bool plain = true;
    for (size_t i = negative ? 1 : 0; i < s.size() && plain; ++i) {
        if (s[i] == '.' && decimals < 0) {
            decimals = 0;
        } else if (s[i] >= '0' && s[i] <= '9' && count < 15) {
            digits = digits * 10 + (s[i] - '0');
            ++count;
            if (decimals >= 0) ++decimals;
        } else {
            plain = false;
        }
    }
    if (plain && count > 0) {
        const double v = static_cast<double>(digits) / kPowers[decimals > 0 ? decimals : 0];
        return negative ? -v : v;
    }
    double v = 0.0;
    if (parseDoublePrefix(s, v)) return v;
    // Too large or too small for a double.
    const auto e = s.find_first_of("eE");
    if (e == std::string_view::npos || (e + 1 < s.size() && s[e + 1] == '-')) return 0.0;
    return negative ? -std::numeric_limits<double>::infinity() : std::numeric_limits<double>::infinity();
}

class Parser {
public:
    Parser(const std::string& text, std::string& error) : m_text(text), m_error(error) {}

    bool document(Value& out) {
        skipSpace();
        if (!value(out, 0)) return false;
        skipSpace();
        if (m_pos != m_text.size()) return fail("text after the value");
        return true;
    }

private:
    static constexpr int kMaxDepth = 512;

    bool fail(const char* what) {
        m_error = std::string("JSON: ") + what + " at byte " + std::to_string(m_pos);
        return false;
    }
    void skipSpace() {
        while (m_pos < m_text.size()) {
            const char c = m_text[m_pos];
            // Some project files end with NUL padding: it counts as space.
            if (c != ' ' && c != '\t' && c != '\n' && c != '\r' && c != '\0') break;
            ++m_pos;
        }
    }
    bool literal(const char* word) {
        const std::string w(word);
        if (m_text.compare(m_pos, w.size(), w) != 0) return false;
        m_pos += w.size();
        return true;
    }

    bool value(Value& out, int depth) {
        if (depth > kMaxDepth) return fail("nested too deeply");
        if (m_pos >= m_text.size()) return fail("unexpected end");
        const char c = m_text[m_pos];
        if (c == '{') return object(out, depth);
        if (c == '[') return array(out, depth);
        if (c == '"') {
            out.kind = Value::Kind::String;
            return str(out.string);
        }
        if (literal("true")) { out.kind = Value::Kind::Bool; out.boolean = true; return true; }
        if (literal("false")) { out.kind = Value::Kind::Bool; out.boolean = false; return true; }
        if (literal("null")) { out.kind = Value::Kind::Null; return true; }
        return number(out);
    }

    bool number(Value& out) {
        const size_t start = m_pos;
        if (m_pos < m_text.size() && m_text[m_pos] == '-') ++m_pos;
        while (m_pos < m_text.size() && (std::isdigit(static_cast<unsigned char>(m_text[m_pos])) || m_text[m_pos] == '.' ||
                                         m_text[m_pos] == 'e' || m_text[m_pos] == 'E' || m_text[m_pos] == '+' || m_text[m_pos] == '-')) {
            ++m_pos;
        }
        if (m_pos == start) return fail("unexpected character");
        out.kind = Value::Kind::Number;
        out.number = toNumber(std::string_view(m_text).substr(start, m_pos - start));
        return true;
    }

    static void appendUtf8(std::string& s, unsigned cp) {
        if (cp < 0x80) {
            s += static_cast<char>(cp);
        } else if (cp < 0x800) {
            s += static_cast<char>(0xC0 | (cp >> 6));
            s += static_cast<char>(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            s += static_cast<char>(0xE0 | (cp >> 12));
            s += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            s += static_cast<char>(0x80 | (cp & 0x3F));
        } else {
            s += static_cast<char>(0xF0 | (cp >> 18));
            s += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
            s += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            s += static_cast<char>(0x80 | (cp & 0x3F));
        }
    }

    bool hex4(unsigned& out) {
        if (m_pos + 4 > m_text.size()) return false;
        out = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = m_text[m_pos++];
            unsigned d;
            if (c >= '0' && c <= '9') d = static_cast<unsigned>(c - '0');
            else if (c >= 'a' && c <= 'f') d = static_cast<unsigned>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') d = static_cast<unsigned>(c - 'A' + 10);
            else return false;
            out = (out << 4) | d;
        }
        return true;
    }

    bool str(std::string& out) {
        ++m_pos; // opening quote
        while (true) {
            if (m_pos >= m_text.size()) return fail("unterminated string");
            const char c = m_text[m_pos++];
            if (c == '"') return true;
            if (c != '\\') {
                out += c;
                continue;
            }
            if (m_pos >= m_text.size()) return fail("unterminated escape");
            const char e = m_text[m_pos++];
            switch (e) {
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case '/': out += '/'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u': {
                unsigned cp = 0;
                if (!hex4(cp)) return fail("bad \\u escape");
                // A surrogate pair: the second half follows as another \u escape.
                if (cp >= 0xD800 && cp <= 0xDBFF && m_text.compare(m_pos, 2, "\\u") == 0) {
                    m_pos += 2;
                    unsigned low = 0;
                    if (!hex4(low)) return fail("bad \\u escape");
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                }
                appendUtf8(out, cp);
                break;
            }
            default: return fail("unknown escape");
            }
        }
    }

    bool array(Value& out, int depth) {
        out.kind = Value::Kind::Array;
        ++m_pos;
        skipSpace();
        if (m_pos < m_text.size() && m_text[m_pos] == ']') { ++m_pos; return true; }
        while (true) {
            skipSpace();
            Value item;
            if (!value(item, depth + 1)) return false;
            out.array.push_back(std::move(item));
            skipSpace();
            if (m_pos >= m_text.size()) return fail("unterminated array");
            if (m_text[m_pos] == ',') { ++m_pos; continue; }
            if (m_text[m_pos] == ']') { ++m_pos; return true; }
            return fail("expected , or ]");
        }
    }

    bool object(Value& out, int depth) {
        out.kind = Value::Kind::Object;
        ++m_pos;
        skipSpace();
        if (m_pos < m_text.size() && m_text[m_pos] == '}') { ++m_pos; return true; }
        while (true) {
            skipSpace();
            if (m_pos >= m_text.size() || m_text[m_pos] != '"') return fail("expected a key");
            std::string key;
            if (!str(key)) return false;
            skipSpace();
            if (m_pos >= m_text.size() || m_text[m_pos] != ':') return fail("expected :");
            ++m_pos;
            skipSpace();
            Value item;
            if (!value(item, depth + 1)) return false;
            out.object[key] = std::move(item);
            skipSpace();
            if (m_pos >= m_text.size()) return fail("unterminated object");
            if (m_text[m_pos] == ',') { ++m_pos; continue; }
            if (m_text[m_pos] == '}') { ++m_pos; return true; }
            return fail("expected , or }");
        }
    }

    const std::string& m_text;
    std::string& m_error;
    size_t m_pos = 0;
};

} // namespace

const Value& Value::operator[](const std::string& key) const {
    if (kind != Kind::Object) return kNull;
    auto it = object.find(key);
    return it == object.end() ? kNull : it->second;
}

const Value& Value::at(size_t i) const {
    return kind == Kind::Array && i < array.size() ? array[i] : kNull;
}

bool parse(const std::string& text, Value& out, std::string& error) {
    out = Value{};
    Parser p(text, error);
    return p.document(out);
}

std::string quoted(const std::string& s) {
    std::string out = "\"";
    for (const char ch : s) {
        const auto c = static_cast<unsigned char>(ch);
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                char buf[8];
                std::snprintf(buf, sizeof buf, "\\u%04x", c);
                out += buf;
            } else {
                out += ch;
            }
        }
    }
    return out + "\"";
}

std::string numberText(double v) {
    if (!std::isfinite(v)) return "0";
    if (v == std::trunc(v) && std::abs(v) < 1e15) return std::to_string(static_cast<long long>(v));
    // The shortest of the two that gives the same number back: 0.1, not 0.10000000000000001.
    std::string text;
    for (const int digits : {15, 17}) {
        std::ostringstream os;
        os.imbue(std::locale::classic());
        os.precision(digits);
        os << v;
        text = std::move(os).str();
        if (toNumber(text) == v) break;
    }
    return text;
}

std::string dump(const Value& v, int indent) {
    switch (v.kind) {
    case Value::Kind::Null: return "null";
    case Value::Kind::Bool: return v.boolean ? "true" : "false";
    case Value::Kind::Number: return numberText(v.number);
    case Value::Kind::String: return quoted(v.string);
    case Value::Kind::Array:
    case Value::Kind::Object: break;
    }
    const bool list = v.isArray();
    // An object in a list, with no lists or objects of its own, takes one line.
    const auto flat = [](const Value& item) {
        return item.isObject() && !item.object.empty() &&
               std::none_of(item.object.begin(), item.object.end(), [](const auto& m) { return m.second.isArray() || m.second.isObject(); });
    };
    if (list ? v.array.empty() : v.object.empty()) return list ? "[]" : "{}";
    const std::string inner(static_cast<size_t>(indent) + 2, ' ');
    std::string out = list ? "[" : "{";
    const char* separator = "\n";
    for (const Value& item : v.array) {
        out += separator + inner;
        if (flat(item)) {
            out += "{ ";
            for (const auto& [key, member] : item.object) {
                if (key != item.object.begin()->first) out += ", ";
                out += quoted(key) + ": " + dump(member);
            }
            out += " }";
        } else {
            out += dump(item, indent + 2);
        }
        separator = ",\n";
    }
    for (const auto& [key, item] : v.object) {
        out += separator + inner + quoted(key) + ": " + dump(item, indent + 2);
        separator = ",\n";
    }
    return out + "\n" + std::string(static_cast<size_t>(indent), ' ') + (list ? "]" : "}");
}

} // namespace utau::core::json

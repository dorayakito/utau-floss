// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/formats/JsonLite.hpp"

#include <cctype>
#include <cstdlib>

namespace utau::core::json {

namespace {

const Value kNull{};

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
        out.number = std::strtod(m_text.substr(start, m_pos - start).c_str(), nullptr);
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

} // namespace utau::core::json

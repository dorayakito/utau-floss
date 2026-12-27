// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/formats/XmlLite.hpp"

#include <cctype>
#include <cstdlib>

namespace utau::core::xml {

const Element* Element::child(const std::string& childName) const {
    for (const auto& c : children) {
        if (c->name == childName) return c.get();
    }
    return nullptr;
}

std::vector<const Element*> Element::childrenNamed(const std::string& childName) const {
    std::vector<const Element*> out;
    for (const auto& c : children) {
        if (c->name == childName) out.push_back(c.get());
    }
    return out;
}

std::string Element::childText(const std::string& childName, const std::string& fallback) const {
    const Element* c = child(childName);
    return c ? c->text : fallback;
}

std::string Element::attribute(const std::string& attrName, const std::string& fallback) const {
    for (const auto& [k, v] : attributes) {
        if (k == attrName) return v;
    }
    return fallback;
}

namespace {

class Parser {
public:
    Parser(const std::string& text, std::string& error) : m_text(text), m_error(error) {}

    std::unique_ptr<Element> document() {
        skipMisc();
        if (m_pos >= m_text.size() || m_text[m_pos] != '<') {
            m_error = "XML: no root element";
            return nullptr;
        }
        auto root = element(0);
        if (!root) return nullptr;
        return root;
    }

private:
    static constexpr int kMaxDepth = 256;

    bool fail(const char* what) {
        m_error = std::string("XML: ") + what + " at byte " + std::to_string(m_pos);
        return false;
    }

    bool startsWith(const char* s) const { return m_text.compare(m_pos, std::char_traits<char>::length(s), s) == 0; }

    // Skips what is not content: declarations, comments, DOCTYPE and whitespace.
    void skipMisc() {
        while (m_pos < m_text.size()) {
            if (std::isspace(static_cast<unsigned char>(m_text[m_pos])) || m_text[m_pos] == '\0') { ++m_pos; continue; }
            if (startsWith("<?")) { skipPast("?>"); continue; }
            if (startsWith("<!--")) { skipPast("-->"); continue; }
            if (startsWith("<!DOCTYPE")) { skipDoctype(); continue; }
            break;
        }
    }
    void skipPast(const char* end) {
        const size_t p = m_text.find(end, m_pos);
        m_pos = p == std::string::npos ? m_text.size() : p + std::char_traits<char>::length(end);
    }
    void skipDoctype() {
        // A DOCTYPE may hold an internal subset in brackets.
        int depth = 0;
        while (m_pos < m_text.size()) {
            const char c = m_text[m_pos++];
            if (c == '[') ++depth;
            else if (c == ']') --depth;
            else if (c == '>' && depth <= 0) return;
        }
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

    // Decodes an entity starting at '&' (m_pos at '&'). Unknown ones stay as written.
    void entity(std::string& out) {
        const size_t semi = m_text.find(';', m_pos);
        if (semi == std::string::npos || semi - m_pos > 12) {
            out += m_text[m_pos++];
            return;
        }
        const std::string name = m_text.substr(m_pos + 1, semi - m_pos - 1);
        m_pos = semi + 1;
        if (name == "amp") out += '&';
        else if (name == "lt") out += '<';
        else if (name == "gt") out += '>';
        else if (name == "quot") out += '"';
        else if (name == "apos") out += '\'';
        else if (!name.empty() && name[0] == '#') {
            const bool hex = name.size() > 1 && (name[1] == 'x' || name[1] == 'X');
            const unsigned long cp = std::strtoul(name.c_str() + (hex ? 2 : 1), nullptr, hex ? 16 : 10);
            appendUtf8(out, static_cast<unsigned>(cp));
        } else {
            out += '&' + name + ';';
        }
    }

    std::string name() {
        const size_t start = m_pos;
        while (m_pos < m_text.size()) {
            const char c = m_text[m_pos];
            if (std::isspace(static_cast<unsigned char>(c)) || c == '>' || c == '/' || c == '=' || c == '<') break;
            ++m_pos;
        }
        return m_text.substr(start, m_pos - start);
    }

    void skipSpace() {
        while (m_pos < m_text.size() && std::isspace(static_cast<unsigned char>(m_text[m_pos]))) ++m_pos;
    }

    std::unique_ptr<Element> element(int depth) {
        if (depth > kMaxDepth) {
            fail("nested too deeply");
            return nullptr;
        }
        if (m_text[m_pos] != '<') { fail("expected <"); return nullptr; }
        ++m_pos;
        auto el = std::make_unique<Element>();
        el->name = name();
        if (el->name.empty()) { fail("empty element name"); return nullptr; }
        while (true) {
            skipSpace();
            if (m_pos >= m_text.size()) { fail("unterminated tag"); return nullptr; }
            if (m_text[m_pos] == '/') {
                ++m_pos;
                if (m_pos >= m_text.size() || m_text[m_pos] != '>') { fail("expected >"); return nullptr; }
                ++m_pos;
                return el; // <name/>
            }
            if (m_text[m_pos] == '>') { ++m_pos; break; }
            const std::string attr = name();
            skipSpace();
            if (m_pos >= m_text.size() || m_text[m_pos] != '=') { fail("expected ="); return nullptr; }
            ++m_pos;
            skipSpace();
            if (m_pos >= m_text.size() || (m_text[m_pos] != '"' && m_text[m_pos] != '\'')) { fail("expected a quote"); return nullptr; }
            const char quote = m_text[m_pos++];
            std::string value;
            while (m_pos < m_text.size() && m_text[m_pos] != quote) {
                if (m_text[m_pos] == '&') entity(value);
                else value += m_text[m_pos++];
            }
            if (m_pos >= m_text.size()) { fail("unterminated attribute"); return nullptr; }
            ++m_pos;
            el->attributes.emplace_back(attr, value);
        }
        // Content: text, child elements, comments, CDATA, until the end tag.
        while (true) {
            if (m_pos >= m_text.size()) { fail("missing end tag"); return nullptr; }
            if (m_text[m_pos] == '<') {
                if (startsWith("</")) {
                    m_pos += 2;
                    const std::string end = name();
                    skipSpace();
                    if (m_pos >= m_text.size() || m_text[m_pos] != '>') { fail("bad end tag"); return nullptr; }
                    ++m_pos;
                    if (end != el->name) { fail("mismatched end tag"); return nullptr; }
                    return el;
                }
                if (startsWith("<!--")) { skipPast("-->"); continue; }
                if (startsWith("<![CDATA[")) {
                    m_pos += 9;
                    const size_t stop = m_text.find("]]>", m_pos);
                    if (stop == std::string::npos) { fail("unterminated CDATA"); return nullptr; }
                    el->text += m_text.substr(m_pos, stop - m_pos);
                    m_pos = stop + 3;
                    continue;
                }
                if (startsWith("<?")) { skipPast("?>"); continue; }
                auto child = element(depth + 1);
                if (!child) return nullptr;
                el->children.push_back(std::move(child));
            } else if (m_text[m_pos] == '&') {
                entity(el->text);
            } else {
                el->text += m_text[m_pos++];
            }
        }
    }

    const std::string& m_text;
    std::string& m_error;
    size_t m_pos = 0;
};

} // namespace

std::unique_ptr<Element> parse(const std::string& text, std::string& error) {
    Parser p(text, error);
    return p.document();
}

} // namespace utau::core::xml

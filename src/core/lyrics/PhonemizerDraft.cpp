// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/lyrics/PhonemizerDraft.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <sstream>

namespace utau::core {

namespace {

std::string trim(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r");
    if (a == std::string::npos) return {};
    return s.substr(a, s.find_last_not_of(" \t\r") - a + 1);
}

std::string lower(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

/// The line without its comment: a # at the start or after a space, as the phonemizer reads it.
std::string withoutComment(const std::string& line) {
    for (size_t i = 0; i < line.size(); ++i) {
        if (line[i] == '#' && (i == 0 || line[i - 1] == ' ' || line[i - 1] == '\t') && (i == 0 || line[i - 1] != '\\')) {
            return trim(line.substr(0, i));
        }
    }
    return trim(line);
}

std::vector<std::string> words(const std::string& s) {
    std::vector<std::string> out;
    std::istringstream in(s);
    for (std::string w; in >> w;) out.push_back(w);
    return out;
}

void addLine(std::string& to, const std::string& line) {
    if (!to.empty()) to += '\n';
    to += line;
}

void addComment(std::string& to, const std::string& comment) {
    if (!comment.empty()) addLine(to, comment);
}

void writeComment(std::ostringstream& out, const std::string& comment) {
    if (comment.empty()) return;
    std::istringstream in(comment);
    for (std::string line; std::getline(in, line);) out << (line.empty() ? "#" : "# " + line) << '\n';
}

std::string join(const std::vector<std::string>& items) {
    std::string out;
    for (const auto& s : items) out += (out.empty() ? "" : " ") + s;
    return out;
}

bool isVowelLetter(const std::string& s, size_t at, size_t& length) {
    static const char* const accented[] = {"á", "à", "â", "ã", "é", "ê", "í", "ó", "ô", "õ", "ú", "ü"};
    const unsigned char c = static_cast<unsigned char>(s[at]);
    length = 1;
    if (std::string("aeiou@").find(static_cast<char>(c)) != std::string::npos) return true;
    for (const char* a : accented) {
        const std::string_view v(a);
        if (s.compare(at, v.size(), v) == 0) {
            length = v.size();
            return true;
        }
    }
    if (c >= 0x80) { // another character: take all of its bytes
        length = 1;
        while (at + length < s.size() && (static_cast<unsigned char>(s[at + length]) & 0xC0) == 0x80) ++length;
    }
    return false;
}

/// Small letters, digits and the marks sound names use, with the accented vowels above.
bool latinSound(const std::string& s) {
    for (size_t i = 0; i < s.size();) {
        size_t length = 1;
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (isVowelLetter(s, i, length) || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '\'' || c == '~') {
            i += length;
            continue;
        }
        return false;
    }
    return !s.empty();
}

} // namespace

PhonemizerDraft readPhonemizerDraft(const std::string& text) {
    PhonemizerDraft d;
    enum class In { Heading, Vowels, Consonants, Letters, Note, End, Other } in = In::Heading;
    std::istringstream stream(text.rfind("\xEF\xBB\xBF", 0) == 0 ? text.substr(3) : text);
    // Comment lines go with what comes under them: a letter, a formula, or the next section.
    std::string pending;
    bool anySection = false;
    for (std::string raw; std::getline(stream, raw);) {
        if (!raw.empty() && raw.back() == '\r') raw.pop_back();
        const std::string line = trim(raw);
        if (line.size() >= 2 && line.front() == '[' && line.back() == ']') {
            const std::string title = lower(trim(line.substr(1, line.size() - 2)));
            static const std::map<std::string, std::pair<In, bool>> known{
                {"vowels", {In::Vowels, false}}, {"vogais", {In::Vowels, true}},
                {"consonants", {In::Consonants, false}}, {"consoantes", {In::Consonants, true}},
                {"letters", {In::Letters, false}}, {"letras", {In::Letters, true}},
                {"note", {In::Note, false}}, {"nota", {In::Note, true}},
                {"end", {In::End, false}}, {"fim", {In::End, true}}};
            const auto it = known.find(title);
            in = it != known.end() ? it->second.first : In::Other;
            if (it != known.end() && !anySection) d.portuguese = it->second.second;
            anySection = true;
            if (in == In::Other) {
                while (!d.other.empty() && (d.other.back() == '\n' || d.other.back() == ' ')) d.other.pop_back();
                if (!d.other.empty()) d.other += '\n'; // one blank line between sections
                std::istringstream lines(pending);
                for (std::string c; std::getline(lines, c);) addLine(d.other, c.empty() ? "#" : "# " + c);
                addLine(d.other, raw);
                pending.clear();
            } else if (in == In::Vowels || in == In::Consonants) {
                addComment(in == In::Vowels ? d.vowelsComment : d.consonantsComment, pending);
                pending.clear();
            }
            continue;
        }
        const bool comment = !line.empty() && line.front() == '#';
        if (comment && in != In::Heading && in != In::Other) {
            std::string c = line.substr(1); // its indentation is kept
            if (!c.empty() && c.front() == ' ') c.erase(0, 1);
            addLine(pending, c);
            continue;
        }
        switch (in) {
        case In::Heading: {
            const std::string bare = withoutComment(line);
            const size_t eq = bare.find('=');
            const std::string key = eq == std::string::npos ? std::string() : lower(trim(bare.substr(0, eq)));
            const std::string value = eq == std::string::npos ? std::string() : trim(bare.substr(eq + 1));
            if (key == "name" || key == "nome") d.name = value;
            else if (key == "language" || key == "idioma") d.language = value;
            else if (key == "author" || key == "autor") d.author = value;
            else if (!line.empty() || !d.heading.empty()) addLine(d.heading, raw);
            break;
        }
        case In::Vowels:
        case In::Consonants: {
            if (line.empty()) break;
            std::string& to = in == In::Vowels ? d.vowelsComment : d.consonantsComment;
            addComment(to, pending); // a comment between the lines of a list
            pending.clear();
            auto& list = in == In::Vowels ? d.vowels : d.consonants;
            for (auto& w : words(withoutComment(line))) {
                if (std::find(list.begin(), list.end(), w) == list.end()) list.push_back(w);
            }
            break;
        }
        case In::Letters: {
            const std::string bare = withoutComment(line);
            if (bare.empty()) break;
            const size_t eq = bare.find('=');
            if (eq != std::string::npos) d.letters.push_back({trim(bare.substr(0, eq)), trim(bare.substr(eq + 1)), pending});
            else d.letters.push_back({bare, std::string(), pending}); // kept: the check shows the mistake
            pending.clear();
            break;
        }
        case In::Note:
        case In::End:
            if (!line.empty()) {
                (in == In::Note ? d.note : d.end).push_back({line, pending});
                pending.clear();
            }
            break;
        case In::Other:
            addLine(d.other, raw);
            break;
        }
    }
    if (!pending.empty()) { // comments at the very end
        if (in == In::Note || in == In::End) (in == In::Note ? d.note : d.end).push_back({{}, pending});
        else if (in == In::Letters) d.letters.push_back({{}, {}, pending});
        else if (in == In::Vowels) addComment(d.vowelsComment, pending);
        else if (in == In::Consonants) addComment(d.consonantsComment, pending);
    }
    while (!d.heading.empty() && (d.heading.back() == '\n' || d.heading.back() == ' ')) d.heading.pop_back();
    while (!d.other.empty() && (d.other.back() == '\n' || d.other.back() == ' ')) d.other.pop_back();
    return d;
}

std::string writePhonemizerDraft(const PhonemizerDraft& d) {
    const bool pt = d.portuguese;
    std::ostringstream out;
    out << (pt ? "nome = " : "name = ") << d.name << '\n';
    if (!d.language.empty()) out << (pt ? "idioma = " : "language = ") << d.language << '\n';
    if (!d.author.empty()) out << (pt ? "autor = " : "author = ") << d.author << '\n';
    if (!d.heading.empty()) out << '\n' << d.heading << '\n';

    out << '\n';
    out << (pt ? "[vogais]\n" : "[vowels]\n");
    writeComment(out, d.vowelsComment);
    out << join(d.vowels) << '\n';
    out << '\n' << (pt ? "[consoantes]\n" : "[consonants]\n");
    writeComment(out, d.consonantsComment);
    out << join(d.consonants) << '\n';
    if (!d.letters.empty()) {
        out << '\n' << (pt ? "[letras]\n" : "[letters]\n");
        for (const auto& l : d.letters) {
            writeComment(out, l.comment);
            if (!l.from.empty() || !l.to.empty()) out << l.from << (l.to.empty() ? "" : " = " + l.to) << '\n';
        }
    }
    if (!d.other.empty()) out << '\n' << d.other << '\n';
    const auto rules = [&](const std::vector<PhonemizerDraft::Rule>& list, const char* en, const char* ptName) {
        if (list.empty()) return;
        out << '\n' << (pt ? ptName : en) << '\n';
        for (const auto& r : list) {
            writeComment(out, r.comment);
            if (!r.line.empty()) out << r.line << '\n';
        }
    };
    rules(d.note, "[note]", "[nota]");
    rules(d.end, "[end]", "[fim]");
    return out.str();
}

SoundGuess guessSounds(const std::vector<std::string>& aliases) {
    // Pieces of the aliases: "a ka" gives "a" and "ka"; "-ka" and "_ka" give "ka".
    std::map<std::string, int> count;
    for (const auto& alias : aliases) {
        for (std::string w : words(alias)) {
            while (!w.empty() && (w.front() == '-' || w.front() == '_')) w.erase(0, 1);
            while (!w.empty() && (w.back() == '-' || w.back() == '_')) w.pop_back();
            // Numbered copies ("ka2", "ah10") are the same sound; a 0 is part of a name ("i0", "l0").
            const auto digit = [](char c) { return c >= '0' && c <= '9'; };
            while (w.size() > 1 && digit(w.back()) && (w.back() != '0' || digit(w[w.size() - 2]))) w.pop_back();
            if (w.empty() || w.size() > 4 || !latinSound(w) || (w[0] >= '0' && w[0] <= '9')) continue;
            ++count[w];
        }
    }
    std::set<std::string> vowels, consonants;
    std::set<std::string> alone; // pieces that are sounds by themselves
    for (const auto& [piece, n] : count) {
        size_t length = 1;
        if (isVowelLetter(piece, 0, length)) {
            vowels.insert(piece);
            continue;
        }
        bool hasVowel = false;
        for (size_t i = 0; i < piece.size(); i += length) {
            if (isVowelLetter(piece, i, length)) hasVowel = true;
        }
        if (!hasVowel && n >= 1) consonants.insert(piece);
    }
    // Syllables such as "ka": the consonant before a known vowel, when it is one letter or is found alone.
    for (const auto& [piece, n] : count) {
        size_t length = 1;
        size_t at = 0;
        while (at < piece.size() && !isVowelLetter(piece, at, length)) at += length;
        if (at == 0 || at == piece.size()) continue;
        if (!vowels.count(piece.substr(at))) continue;
        const std::string head = piece.substr(0, at);
        if (head.size() == 1 || consonants.count(head)) consonants.insert(head);
    }
    // A vowel that is only ever a part of a longer one ("ai" in a bank of "a" and "i") is kept: it may be a diphthong.
    SoundGuess g;
    g.vowels.assign(vowels.begin(), vowels.end());
    g.consonants.assign(consonants.begin(), consonants.end());
    return g;
}

PhonemizerMethod phonemizerMethod(const std::string& id) {
    if (id == "VCV") return {{"first => - {cv}", "{pv} {cv}", "{cv}"}, {"last => {v} - | {v} R"}};
    if (id == "CVVC") return {{"first => (- {c}) > - {cv} | {cv}", "({pv} {c}) > {cv}"}, {"{v} {f1}", "last => {v} - | {v} R"}};
    if (id == "CVC") return {{"first => - {cv} | {cv}", "{cv}"}, {"{v}{f1} > ({f1} {f2})", "{v} {f1} > ({f1} {f2})"}};
    if (id == "VCCV") {
        return {{"({p} {c1}) > ({c1} {c2}) > _{c2}{v} | {c2}{v}", "({p} {c1}) > {c1}{v}", "first => - {v}", "{p} {v}", "{v}"},
                {"{v} {f1} > ({f1} {f2})", "last => {v} -"}};
    }
    if (id == "VCV+CVVC") return {{"first => - {cv}", "{pv} {cv}", "({pv} {c}) > {cv}"}, {"{v} {f1}", "last => {v} - | {v} R"}};
    return {{"first => - {cv} | {cv}", "{cv}"}, {"last => {v} R | {v} -"}}; // CV
}

} // namespace utau::core

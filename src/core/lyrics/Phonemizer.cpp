// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/lyrics/Phonemizer.hpp"
#include "core/lyrics/JapanesePhonemizer.hpp"
#include "core/system/StringUtils.hpp"

#include <algorithm>
#include <cctype>
#include <optional>
#include <sstream>
#include <utility>

namespace utau::core {

namespace {

using Kind = PhonemizerError::Kind;
constexpr size_t kMaxBytes = 4 * 1024 * 1024;

const std::set<std::string>& variables() {
    static const std::set<std::string> k = [] {
        std::set<std::string> out{"lyric", "hira", "c", "ci", "cl", "v", "cv", "f", "fl", "p", "pv", "pc", "n", "nc", "nv"};
        for (const char* list : {"c", "ci", "f"}) for (char i = '1'; i <= '9'; ++i) out.insert(std::string(list) + i);
        return out;
    }();
    return k;
}

bool numbered(const std::string& variable) { return variable.back() >= '1' && variable.back() <= '9'; }

/// Characters with a meaning in formulas, written after "\" to be part of an alias. They travel as
/// control bytes through the parser.
constexpr std::string_view kSpecial = "#>|(){}=\\@,~_";

std::string hideEscapes(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            const size_t at = kSpecial.find(s[i + 1]);
            if (at != std::string_view::npos) {
                out += static_cast<char>(0x0E + at);
                ++i;
                continue;
            }
        }
        out += s[i];
    }
    return out;
}

std::string showEscapes(std::string s) {
    for (char& c : s) {
        if (c >= 0x0E && c < static_cast<char>(0x0E + kSpecial.size())) c = kSpecial[static_cast<size_t>(c - 0x0E)];
    }
    return s;
}

std::vector<std::string> words(const std::string& s) {
    std::istringstream in(s);
    std::vector<std::string> out;
    for (std::string w; in >> w;) out.push_back(showEscapes(w));
    return out;
}

/// Lower case for ASCII, the accented Latin letters (À to Þ), Polish, Œ and Cyrillic. The length stays the same.
std::string lower(std::string s) {
    s = toLowerAscii(std::move(s));
    for (size_t i = 0; i + 1 < s.size(); ++i) {
        const auto next = static_cast<unsigned char>(s[i + 1]);
        if (static_cast<unsigned char>(s[i]) == 0xC3 && next >= 0x80 && next <= 0x9E && next != 0x97) {
            s[i + 1] = static_cast<char>(next + 0x20);
        } else if (static_cast<unsigned char>(s[i]) == 0xC5 && next == 0x92) {
            s[i + 1] = static_cast<char>(0x93);
        } else if ((static_cast<unsigned char>(s[i]) == 0xC4 && (next == 0x84 || next == 0x86 || next == 0x98)) || // Ą Ć Ę
                   (static_cast<unsigned char>(s[i]) == 0xC5 && (next == 0x81 || next == 0x83 || next == 0x9A || // Ł Ń Ś
                                                                  next == 0xB9 || next == 0xBB))) {            // Ź Ż
            s[i + 1] = static_cast<char>(next + 1);
        } else if (static_cast<unsigned char>(s[i]) == 0xD0 && next >= 0x90 && next <= 0x9F) { // А to П
            s[i + 1] = static_cast<char>(next + 0x20);
        } else if (static_cast<unsigned char>(s[i]) == 0xD0 && next >= 0xA0 && next <= 0xAF) { // Р to Я
            s[i] = static_cast<char>(0xD1);
            s[i + 1] = static_cast<char>(next - 0x20);
        } else if (static_cast<unsigned char>(s[i]) == 0xD0 && next == 0x81) { // Ё
            s[i] = static_cast<char>(0xD1);
            s[i + 1] = static_cast<char>(0x91);
        }
    }
    return s;
}

std::vector<std::string> split(const std::string& s, char by) {
    std::vector<std::string> out{""};
    int depth = 0;
    for (char c : s) {
        if (c == '(') ++depth;
        if (c == ')') --depth;
        if (c == by && depth == 0) out.emplace_back();
        else out.back() += c;
    }
    for (auto& part : out) part = trim(part);
    return out;
}

/// Takes " @120" or " @25%" off the end of an item.
void takeLength(std::string& s, double& length, bool& percent) {
    const size_t at = s.rfind('@');
    if (at == std::string::npos || at == 0 || (s[at - 1] != ' ' && s[at - 1] != '\t' && s[at - 1] != ')')) return;
    std::string number = s.substr(at + 1);
    const bool pct = !number.empty() && number.back() == '%';
    if (pct) number.pop_back();
    if (number.empty() || number.size() > 5 || number.find_first_not_of("0123456789.") != std::string::npos) return;
    const double value = parseDoubleOr(number, 0.0);
    if (value <= 0.0) return;
    length = pct ? std::min(value, 100.0) : value;
    percent = pct;
    s = trim(s.substr(0, at));
}

/// Marks around the letters of a spelling: "_r", "am~", "~s~".
char takeMark(std::string& key, bool front) {
    if (key.size() < 2) return 0;
    const char mark = front ? key.front() : key.back();
    if (mark != '_' && mark != '~') return 0;
    key.erase(front ? 0 : key.size() - 1, 1);
    return mark;
}

enum class Section { None, Vowels, Consonants, Letters, Words, Groups, Map, Note, End };

std::optional<Section> sectionOf(const std::string& name) {
    static const std::unordered_map<std::string, Section> k{
        {"vowels", Section::Vowels}, {"vogais", Section::Vowels},
        {"consonants", Section::Consonants}, {"consoantes", Section::Consonants},
        {"letters", Section::Letters}, {"letras", Section::Letters},
        {"words", Section::Words}, {"palavras", Section::Words},
        {"groups", Section::Groups}, {"grupos", Section::Groups},
        {"note", Section::Note}, {"nota", Section::Note},
        {"end", Section::End}, {"fim", Section::End}};
    const auto it = k.find(name);
    return it == k.end() ? std::nullopt : std::optional(it->second);
}

} // namespace

const std::string& Phonemizer::Syllable::last() const {
    if (!finals.empty()) return finals.back();
    return vowel.empty() && !start.empty() ? start.back() : vowel;
}

PhonemizerDictionary::PhonemizerDictionary(std::string text) : m_text(std::move(text)) {
    for (size_t i = 0; i < m_text.size();) {
        const size_t end = std::min(m_text.find('\n', i), m_text.size());
        std::string_view line(m_text.data() + i, end - i);
        const size_t start = i;
        i = end + 1;
        const size_t from = line.find_first_not_of(" \t\r");
        if (from == std::string_view::npos || line[from] == ';' || line[from] == '#') continue;
        const size_t equals = line.find('=', from);
        const size_t to = equals != std::string_view::npos ? equals : line.find_first_of(" \t", from);
        if (to == std::string_view::npos) continue;
        const size_t last = line.find_last_not_of(" \t", to - 1);
        if (to == from || last == std::string_view::npos) continue;
        const std::string word = lower(std::string(line.substr(from, last + 1 - from))); // same length
        std::copy(word.begin(), word.end(), m_text.begin() + static_cast<std::ptrdiff_t>(start + from));
        m_words.emplace_back(line.substr(from, word.size()), line.substr(to + 1));
    }
    std::stable_sort(m_words.begin(), m_words.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
}

std::string_view PhonemizerDictionary::find(const std::string& word) const {
    const auto it = std::lower_bound(m_words.begin(), m_words.end(), word, [](const auto& a, const std::string& b) { return a.first < b; });
    return it != m_words.end() && it->first == word ? it->second : std::string_view();
}

std::string Phonemizer::languageOf(const std::string& text) {
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) {
        if (line.rfind("\xEF\xBB\xBF", 0) == 0) line.erase(0, 3);
        for (size_t i = 1; i < line.size(); ++i) { // a comment after the value, as parse() reads it
            if (line[i] == '#' && (line[i - 1] == ' ' || line[i - 1] == '\t')) line.resize(i);
        }
        line = trim(line);
        if (!line.empty() && line[0] == '[') break; // the heading ends with the first section
        const size_t eq = line.find('=');
        if (line.empty() || line[0] == '#' || eq == std::string::npos) continue;
        const std::string key = lower(trim(line.substr(0, eq)));
        if (key == "language" || key == "idioma") return trim(line.substr(eq + 1));
    }
    return {};
}

std::shared_ptr<const Phonemizer> Phonemizer::parse(const std::string& text, std::vector<PhonemizerError>& errors,
                                                    const Dictionaries& dictionaries) {
    errors.clear();
    if (text.size() > kMaxBytes) {
        errors.push_back({0, Kind::TooLarge, {}});
        return nullptr;
    }
    auto out = std::make_shared<Phonemizer>();
    Phonemizer& p = *out;
    struct Line { int number; Section section; std::string text, map; };
    std::vector<Line> later; // formulas and spellings may come before the lists they use

    std::istringstream in(text.rfind("\xEF\xBB\xBF", 0) == 0 ? text.substr(3) : text);
    Section section = Section::None;
    std::string mapName;
    int number = 0;
    for (std::string raw; std::getline(in, raw);) {
        ++number;
        std::string line = hideEscapes(raw);
        for (size_t i = 0; i < line.size(); ++i) {
            if (line[i] == '#' && (i == 0 || line[i - 1] == ' ' || line[i - 1] == '\t')) line.resize(i);
        }
        line = trim(line);
        if (line.empty()) continue;

        if (line.front() == '[' && line.back() == ']') {
            const auto title = words(lower(line.substr(1, line.size() - 2)));
            mapName.clear();
            if (title.size() == 2 && (title[0] == "map" || title[0] == "troca")) {
                section = Section::Map;
                mapName = title[1];
                p.m_maps[mapName];
                continue;
            }
            const auto found = title.size() == 1 ? sectionOf(title[0]) : std::nullopt;
            section = found.value_or(Section::None);
            if (!found) {
                errors.push_back({number, Kind::UnknownSection, line});
                // What follows belongs to the section that was not understood.
                while (in.peek() != '[' && std::getline(in, raw)) ++number;
            }
            continue;
        }
        if (section == Section::None) {
            const size_t eq = line.find('=');
            if (eq == std::string::npos) {
                errors.push_back({number, Kind::OutsideSection, showEscapes(line)});
                continue;
            }
            const std::string key = lower(trim(line.substr(0, eq)));
            if (key == "name" || key == "nome") p.m_name = showEscapes(trim(line.substr(eq + 1)));
            if (key == "dictionary" || key == "dicionário" || key == "dicionario") {
                const std::string name = showEscapes(trim(line.substr(eq + 1)));
                p.m_dictionary = dictionaries ? dictionaries(name) : nullptr;
                if (!p.m_dictionary) errors.push_back({number, Kind::UnknownDictionary, name});
            }
            if (key == "spaces" || key == "espaços" || key == "espacos") p.m_spacedAliases = lower(trim(line.substr(eq + 1))) == "alias";
            continue; // author, language... are for people
        }
        if (section == Section::Vowels) for (auto& w : words(line)) p.m_vowels.insert(std::move(w));
        else if (section == Section::Consonants) {
            for (auto& w : words(line)) {
                if (w == "*") p.m_anyConsonant = true;
                else p.m_consonants.insert(std::move(w));
            }
        }
        else if (section == Section::Note || section == Section::End) later.push_back({number, section, line, {}});
        else {
            const size_t eq = line.find('=');
            if (eq == std::string::npos) {
                errors.push_back({number, Kind::MissingEquals, showEscapes(line)});
                continue;
            }
            const auto left = words(line.substr(0, eq)), right = words(line.substr(eq + 1));
            if (left.empty() || right.empty()) {
                errors.push_back({number, Kind::EmptySide, showEscapes(line)});
                continue;
            }
            if (section == Section::Groups) {
                auto& group = p.m_groups[left.front()];
                group.insert(group.end(), right.begin(), right.end());
            } else if (section == Section::Map) {
                for (const auto& w : left) p.m_maps[mapName][w] = trim(showEscapes(line.substr(eq + 1)));
            } else {
                later.push_back({number, section, line, {}});
            }
        }
    }

    for (const Line& line : later) {
        const auto fail = [&](Kind kind, std::string piece) { errors.push_back({line.number, kind, showEscapes(std::move(piece))}); };
        if (line.section == Section::Note || line.section == Section::End) {
            Formula f;
            if (!p.parseFormula(line.text, f, fail)) continue;
            if (line.section == Section::Note && !f.hold && f.items.back().optional) {
                fail(Kind::LastOptional, line.text);
                continue;
            }
            (line.section == Section::Note ? p.m_note : p.m_end).push_back(std::move(f));
            continue;
        }
        const size_t eq = line.text.find('=');
        const auto sounds = words(line.text.substr(eq + 1));
        const auto unknown = std::find_if(sounds.begin(), sounds.end(), [&](const auto& s) { return !p.isSound(s); });
        if (unknown != sounds.end()) {
            fail(Kind::UnknownPhoneme, *unknown);
            continue;
        }
        std::istringstream spellings(line.text.substr(0, eq));
        for (std::string w; spellings >> w;) {
            if (line.section == Section::Words) {
                p.m_words[lower(showEscapes(w))] = sounds;
                continue;
            }
            Spelling spelling;
            spelling.before = takeMark(w, true);
            spelling.after = takeMark(w, false);
            w = showEscapes(w);
            spelling.sounds = sounds;
            p.m_longest = std::max(p.m_longest, w.size());
            if (!spelling.before && !spelling.after) p.m_soundNames[w] = sounds;
            auto& list = p.m_letters[w];
            std::erase_if(list, [&](const Spelling& s) { return s.before == spelling.before && s.after == spelling.after; });
            list.push_back(std::move(spelling));
        }
    }
    // The more a spelling asks for, the sooner it is tried.
    const auto marks = [](const Spelling& s) { return (s.before ? 1 : 0) + (s.after ? 1 : 0); };
    for (auto& [w, list] : p.m_letters) {
        std::stable_sort(list.begin(), list.end(), [&](const Spelling& a, const Spelling& b) { return marks(a) > marks(b); });
    }
    for (const auto* list : {&p.m_vowels, &p.m_consonants}) {
        for (const auto& s : *list) {
            p.m_longest = std::max(p.m_longest, s.size());
            p.m_soundNames.try_emplace(s, Strings{s});
        }
    }
    if (p.m_vowels.empty()) errors.push_back({0, Kind::NoVowels, {}});
    if (p.m_note.empty() && std::none_of(later.begin(), later.end(), [](const Line& l) { return l.section == Section::Note; })) {
        errors.push_back({0, Kind::NoNoteFormulas, {}});
    }
    std::stable_sort(errors.begin(), errors.end(), [](const auto& a, const auto& b) { return a.line < b.line; });
    if (!errors.empty()) return nullptr;
    return out;
}

bool Phonemizer::parseFormula(const std::string& line, Formula& out,
                              const std::function<void(Kind, std::string)>& fail) const {
    std::string body = line;
    if (const size_t arrow = line.find("=>"); arrow != std::string::npos) {
        body = line.substr(arrow + 2);
        for (std::string text : split(line.substr(0, arrow), ',')) {
            Condition c;
            if (const size_t eq = text.find('='); eq != std::string::npos) {
                c.hasValues = true;
                for (const auto& w : words(text.substr(eq + 1))) {
                    if (w.size() > 2 && w.front() == '{' && w.back() == '}') {
                        const std::string other = lower(trim(w.substr(1, w.size() - 2)));
                        if (!variables().count(other)) {
                            fail(Kind::UnknownVariable, w);
                            return false;
                        }
                        c.sameAs.push_back(other);
                        continue;
                    }
                    const auto group = m_groups.find(w);
                    if (group == m_groups.end()) c.values.insert(w);
                    else c.values.insert(group->second.begin(), group->second.end());
                }
                text = trim(text.substr(0, eq));
                if (!text.empty() && text.back() == '!') {
                    c.negated = true;
                    text = trim(text.substr(0, text.size() - 1));
                }
            } else if (!text.empty() && text.front() == '!') {
                c.negated = true;
                text = trim(text.substr(1));
            }
            c.variable = lower(text);
            if (c.variable == "início" || c.variable == "inicio") c.variable = "first";
            if (c.variable == "final") c.variable = "last";
            const bool place = c.variable == "first" || c.variable == "last";
            if ((!place && !variables().count(c.variable)) || (place && c.hasValues)) {
                fail(Kind::UnknownCondition, text);
                return false;
            }
            out.when.push_back(std::move(c));
        }
    }

    if (trim(body) == "+") {
        out.hold = true;
        return true;
    }

    int depth = 0;
    for (char c : body) {
        depth += c == '(' ? 1 : c == ')' ? -1 : 0;
        if (depth < 0 || depth > 1) break;
    }
    if (depth != 0) {
        fail(Kind::Brackets, trim(body));
        return false;
    }

    for (std::string text : split(body, '>')) {
        Item item;
        takeLength(text, item.length, item.percent);
        if (text.size() >= 3 && text.compare(text.size() - 2, 2, ")*") == 0) {
            item.repeat = true;
            text.pop_back();
        }
        if (text.size() >= 2 && text.front() == '(' && text.find(')') == text.size() - 1) {
            item.optional = true;
            text = trim(text.substr(1, text.size() - 2));
            takeLength(text, item.length, item.percent);
        }
        for (const std::string& option : split(text, '|')) {
            if (option.empty()) {
                fail(Kind::EmptyFormula, trim(body));
                return false;
            }
            if (option.find_first_of("()") != std::string::npos) {
                fail(Kind::Brackets, option);
                return false;
            }
            Alias alias;
            for (size_t i = 0; i < option.size();) {
                const size_t open = option.find_first_of("{}", i);
                if (open != i) alias.push_back({showEscapes(option.substr(i, open == std::string::npos ? open : open - i)), false, {}});
                if (open == std::string::npos) break;
                const size_t close = option.find('}', open);
                if (option[open] == '}' || close == std::string::npos) {
                    fail(Kind::Brackets, option);
                    return false;
                }
                std::string name = lower(trim(option.substr(open + 1, close - open - 1)));
                std::string map;
                if (const size_t dot = name.find('.'); dot != std::string::npos) {
                    map = name.substr(dot + 1);
                    name.resize(dot);
                    if (!m_maps.count(map)) {
                        fail(Kind::UnknownMap, map);
                        return false;
                    }
                }
                if (!variables().count(name)) {
                    fail(Kind::UnknownVariable, "{" + name + "}");
                    return false;
                }
                alias.push_back({name, true, map});
                i = close + 1;
            }
            if (item.repeat && std::none_of(alias.begin(), alias.end(), [](const Piece& p) { return p.variable && numbered(p.text); })) {
                fail(Kind::Repeat, option);
                return false;
            }
            item.options.push_back(std::move(alias));
        }
        out.items.push_back(std::move(item));
    }
    return true;
}

const Phonemizer::Strings* Phonemizer::spellingAt(const std::string& word, size_t at, char before,
                                                  const std::vector<char>& beforeVowel, size_t& length) const {
    for (length = std::min(m_longest, word.size() - at); length > 0; --length) {
        const std::string piece = word.substr(at, length);
        const size_t end = at + length;
        if (const auto it = m_letters.find(piece); it != m_letters.end()) {
            for (const Spelling& s : it->second) {
                if (s.before && s.before != before) continue;
                if (s.after == '_' && end < word.size()) continue;
                if (s.after == '~' && (end >= word.size() || !beforeVowel[end])) continue;
                return &s.sounds;
            }
        }
        if (const auto it = m_soundNames.find(piece); it != m_soundNames.end()) return &it->second;
    }
    return nullptr;
}

bool Phonemizer::spell(const std::string& word, Strings& out) const {
    size_t length = 0;
    // What each letter starts depends on the ones after it.
    std::vector<char> vowel(word.size(), 0);
    for (size_t i = word.size(); i-- > 0;) {
        const Strings* sounds = spellingAt(word, i, i == 0 ? '_' : 0, vowel, length);
        vowel[i] = sounds && !sounds->empty() && m_vowels.count(sounds->front()) && !m_consonants.count(sounds->front());
    }
    Strings found;
    for (size_t i = 0; i < word.size(); i += length) {
        const char before = i == 0 ? '_' : !found.empty() && m_vowels.count(found.back()) ? '~' : 0;
        const Strings* sounds = spellingAt(word, i, before, vowel, length);
        if (!sounds) return false;
        found.insert(found.end(), sounds->begin(), sounds->end());
    }
    out.insert(out.end(), found.begin(), found.end());
    return true;
}

bool Phonemizer::look(const std::string& word, Strings& out) const {
    if (!m_dictionary) return false;
    std::string clean = lower(word);
    for (size_t at; (at = clean.find("\xE2\x80\x99")) != std::string::npos;) clean.replace(at, 3, "'");
    std::string_view entry = m_dictionary->find(clean);
    if (entry.empty()) {
        constexpr const char* kMarks = ".,;:!?\"()";
        const size_t from = clean.find_first_not_of(kMarks);
        if (from == std::string::npos) return false;
        entry = m_dictionary->find(clean.substr(from, clean.find_last_not_of(kMarks) + 1 - from));
    }
    if (entry.empty()) return false;
    Strings found;
    std::istringstream in{std::string(entry)};
    for (std::string s; in >> s;) {
        if (!isSound(s)) { // "AH0": the stress is not part of the sound
            if (const auto it = m_soundNames.find(s); it != m_soundNames.end()) {
                found.insert(found.end(), it->second.begin(), it->second.end());
                continue;
            }
            s = lower(s);
            while (s.size() > 1 && s.back() >= '0' && s.back() <= '9') s.pop_back();
            if (!isSound(s)) return false;
        }
        found.push_back(s);
    }
    out.insert(out.end(), found.begin(), found.end());
    return !found.empty();
}

void Phonemizer::readPiece(const std::string& piece, bool alone, Strings& out, bool& understood) const {
    if (isSound(piece)) {
        out.push_back(piece);
        return;
    }
    if (look(piece, out)) return;
    Strings spelled;
    // Letters are tried as they were written first: "E" and "e" can be different sounds.
    const bool known = spell(piece, spelled) || spell(lower(piece), spelled);
    if (m_anyConsonant && !alone && std::none_of(spelled.begin(), spelled.end(), [&](const auto& s) { return m_vowels.count(s); })) {
        out.push_back(piece);
        return;
    }
    if (known) {
        out.insert(out.end(), spelled.begin(), spelled.end());
        return;
    }
    // Kana: one syllable, or several in a row.
    Strings found;
    for (size_t i = 0; i < piece.size();) {
        size_t length = 6;
        std::string romaji;
        for (; length > 0 && romaji.empty(); length -= 3) {
            if (i + length <= piece.size()) romaji = kanaToRomaji(piece.substr(i, length));
            if (!romaji.empty()) break;
        }
        if (romaji.empty() || !spell(romaji, found)) {
            understood = false;
            return;
        }
        i += length;
    }
    out.insert(out.end(), found.begin(), found.end());
}

std::vector<Phonemizer::Syllable> Phonemizer::read(const std::string& rawLyric) const {
    Syllable whole;
    whole.lyric = trim(rawLyric);
    std::string text = whole.lyric;
    if (text.size() > 1 && text.front() == '?') whole.literal = text = trim(text.substr(1));
    else if (m_spacedAliases && text.find(' ') != std::string::npos) whole.literal = text;
    if (text.find(',') != std::string::npos) {
        // "k an, an t, t a, a rw": each comma-separated piece is one alias of the oto.ini, sung in turn
        // over this note and the "+" notes after it. The spaces inside a piece belong to the alias name.
        // A single piece ("Don't,") is ordinary lyric with punctuation, so it is phonemized as usual.
        std::vector<Syllable> pieces;
        std::istringstream in(text);
        for (std::string piece; std::getline(in, piece, ',');) {
            piece = trim(piece);
            if (piece.empty()) continue;
            Syllable s = whole;
            s.literal = std::move(piece);
            pieces.push_back(std::move(s));
        }
        if (pieces.size() > 1) {
            for (Syllable& s : pieces) s.part = true;
            return pieces;
        }
    }
    const bool literal = !whole.literal.empty();

    Strings sounds;
    if (const auto word = m_words.find(lower(text)); word != m_words.end() && !literal) {
        sounds = word->second;
    } else {
        // "read[r iy d]": the sounds of this note, written out.
        if (const size_t open = text.find('['); !literal && open != std::string::npos && text.back() == ']') {
            text = text.substr(open + 1, text.size() - open - 2);
        }
        std::istringstream in(text);
        Strings pieces;
        for (std::string w; in >> w;) pieces.push_back(std::move(w));
        bool understood = true;
        for (const auto& w : pieces) readPiece(w, pieces.size() == 1, sounds, understood);
        if (!understood && !literal) return {whole};
    }

    std::vector<Syllable> out{whole};
    Strings waiting; // consonants that belong to the next vowel, if there is one
    for (size_t i = 0; i < sounds.size(); ++i) {
        // A sound in both lists ("n" in Japanese) is a consonant before a vowel.
        const bool vowel = m_vowels.count(sounds[i]) && !(m_consonants.count(sounds[i]) && i + 1 < sounds.size() &&
                                                         m_vowels.count(sounds[i + 1]) && !m_consonants.count(sounds[i + 1]));
        if (!vowel) {
            waiting.push_back(sounds[i]);
            continue;
        }
        if (literal && !out.back().vowel.empty()) waiting = out.back().start; // one alias: its first and last sounds count
        else if (!out.back().vowel.empty()) out.push_back(whole);
        out.back().start = std::move(waiting);
        out.back().vowel = sounds[i];
        waiting.clear();
    }
    (out.back().vowel.empty() ? out.back().start : out.back().finals) = std::move(waiting);
    for (Syllable& s : out) s.endsInVowel = !s.vowel.empty() && s.finals.empty();
    if (out.size() > 1) for (Syllable& s : out) s.part = true;
    return out;
}

std::optional<std::vector<Phonemizer::Sound>> Phonemizer::apply(const std::vector<Formula>& formulas, const Values& values, bool first,
                                                                bool last, const std::function<bool(const std::string&)>& exists) const {
    const auto value = [&](const std::string& name, size_t shift = 0) -> std::string {
        std::string key = name;
        if (shift > 0 && numbered(key)) { // {c1} in the third round of a ( )* is {c3}
            const size_t index = static_cast<size_t>(key.back() - '0') + shift;
            key.pop_back();
            key += std::to_string(index);
        }
        const auto it = values.find(key);
        return it == values.end() ? std::string() : it->second;
    };
    enum class Found { Yes, Missing, Empty };
    for (const Formula& f : formulas) {
        const bool fits = std::all_of(f.when.begin(), f.when.end(), [&](const Condition& c) {
            bool yes = false;
            if (c.variable == "first") yes = first;
            else if (c.variable == "last") yes = last;
            else {
                const std::string v = value(c.variable);
                yes = c.hasValues ? c.values.count(v) > 0 || (!v.empty() && std::any_of(c.sameAs.begin(), c.sameAs.end(), [&](const auto& o) { return value(o) == v; }))
                                  : !v.empty();
            }
            return yes != c.negated;
        });
        if (!fits) continue;
        if (f.hold) {
            if (value("p").empty()) continue; // nothing to hold
            return std::vector<Sound>{};
        }

        std::vector<Sound> sounds;
        const auto sample = [&](const Item& item, size_t shift) {
            Found result = Found::Empty;
            for (const Alias& option : item.options) {
                Sound sound{{}, item.length, item.percent, false};
                bool filled = true;
                for (const Piece& piece : option) {
                    if (!piece.variable) {
                        sound.alias += piece.text;
                        continue;
                    }
                    std::string v = value(piece.text, shift);
                    if (v.empty()) {
                        filled = false;
                        break;
                    }
                    if (!piece.map.empty()) {
                        const auto& map = m_maps.at(piece.map);
                        if (const auto it = map.find(v); it != map.end()) v = it->second;
                    }
                    sound.alias += v;
                    sound.intoNext = sound.intoNext || piece.text.front() == 'n';
                }
                if (!filled) continue;
                result = Found::Missing;
                if (!exists(sound.alias)) continue;
                sounds.push_back(std::move(sound));
                return Found::Yes;
            }
            return result;
        };
        const bool complete = std::all_of(f.items.begin(), f.items.end(), [&](const Item& item) {
            if (!item.repeat) return sample(item, 0) == Found::Yes || item.optional;
            for (size_t shift = 0; sample(item, shift) != Found::Empty;) ++shift;
            return true;
        });
        if (complete && !sounds.empty()) return sounds;
    }
    return std::nullopt;
}

Phonemizer::Result Phonemizer::sing(const Syllable* prev, const Syllable& cur, const Syllable* next,
                                    const std::function<bool(const std::string&)>& exists) const {
    Result r;
    if (!cur.literal.empty()) {
        if (exists(cur.literal)) r.note.push_back({cur.literal, 0.0, false, false});
        return r;
    }
    // A neighbour that was not understood is still singing: not a rest.
    const bool first = !prev, last = !next;
    if (prev && prev->empty()) prev = nullptr;
    if (next && next->empty()) next = nullptr;

    Values v;
    const auto join = [](const Strings& list) {
        std::string out;
        for (const auto& s : list) out += s;
        return out;
    };
    const auto fill = [&](const std::string& name, const Strings& list) {
        v[name] = join(list);
        for (size_t i = 0; i < list.size(); ++i) v[name + std::to_string(i + 1)] = list[i];
        if (!list.empty()) v[name + "l"] = list.back();
    };
    fill("c", cur.start);
    fill("ci", cur.start.empty() ? Strings{} : Strings(cur.start.begin(), cur.start.end() - 1));
    fill("f", cur.finals);
    v["v"] = cur.vowel;
    v["cv"] = v["c"] + cur.vowel;
    v["lyric"] = cur.lyric;
    const bool kana = !cur.part && !cur.lyric.empty() && static_cast<unsigned char>(cur.lyric.front()) >= 0xE3;
    v["hira"] = kana ? cur.lyric : romajiToHiragana(v["cv"]);
    if (prev) {
        v["p"] = prev->last();
        v[prev->endsInVowel ? "pv" : "pc"] = prev->last();
    }
    if (next) {
        v["n"] = next->start.empty() ? next->vowel : next->start.front();
        v[next->start.empty() ? "nv" : "nc"] = v["n"];
    }
    const auto note = apply(m_note, v, first, last, exists);
    r.hold = note && note->empty();
    r.note = note.value_or(std::vector<Sound>{});
    for (auto& s : r.note) s.intoNext = false;
    if (!cur.empty()) r.end = apply(m_end, v, first, last, exists).value_or(std::vector<Sound>{});
    return r;
}

bool isBreathAlias(const std::string& alias) {
    std::string a = alias;
    while (!a.empty() && a.back() == ' ') a.pop_back();
    for (const char* kana : {"\xE6\x81\xAF", "\xE5\x90\xB8"}) { // 息, 吸
        const std::string k(kana);
        if (a.size() >= k.size() && a.compare(a.size() - k.size(), k.size(), k) == 0) return true;
    }
    const size_t cut = a.find_last_of(" _");
    std::string last = cut == std::string::npos ? a : a.substr(cut + 1);
    std::transform(last.begin(), last.end(), last.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return last == "br" || last == "brs" || last == "breath" || last == "hh";
}

bool isReleaseAlias(const std::string& alias) {
    std::string a = alias;
    while (!a.empty() && a.back() == ' ') a.pop_back();
    return !a.empty() && (a.back() == 'R' || a.back() == '-');
}

bool isPhraseStartAlias(const std::string& alias) {
    if (alias.empty() || alias.front() != '-') return false;
    return alias.find_first_not_of(' ', 1) != std::string::npos;
}

} // namespace utau::core

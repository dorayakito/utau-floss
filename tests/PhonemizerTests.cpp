// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/engine/CrossfadeTools.hpp"
#include "audio/engine/SynthEngine.hpp"
#include "core/lyrics/JapanesePhonemizer.hpp"
#include "core/lyrics/Phonemizer.hpp"
#include "core/lyrics/PhonemizerDraft.hpp"
#include "core/formats/WavFile.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <random>
#include <set>
#include <sstream>

using namespace utau;
namespace fs = std::filesystem;
using Lyrics = std::vector<std::string>;

namespace {

/// Keeps every request the engine makes, by the alias asked for.
struct SpyResampler final : audio::IResampler {
    mutable std::map<std::string, audio::ResampleRequest> asked;
    std::string name() const override { return "spy"; }
    bool supportsParallel() const override { return false; }
    std::vector<float> resample(const audio::ResampleRequest& req) const override {
        asked.try_emplace(req.oto.alias, req); // the first: a "+" with other flags asks again
        return std::vector<float>(static_cast<size_t>(req.durationMs * req.outSampleRate / 1000.0) + 1, 0.1f);
    }
};

void check(bool pass, const std::string& label) {
    if (pass) return;
    std::cerr << "Phonemizer test failed: " << label << '\n';
    std::exit(1);
}

std::string readFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    check(in.good(), "cannot open " + path.string());
    return {std::istreambuf_iterator<char>(in), {}};
}

std::shared_ptr<const core::Phonemizer> load(const std::string& text, const std::string& label) {
    std::vector<core::PhonemizerError> errors;
    auto p = core::Phonemizer::parse(text, errors, [](const std::string& name) -> std::shared_ptr<const core::PhonemizerDictionary> {
        const fs::path path = fs::path(UTAU_SOURCE_DIR) / "resources/phonemizers/dictionaries" / (name + ".txt");
        static std::map<std::string, std::shared_ptr<const core::PhonemizerDictionary>> read;
        auto& found = read[name];
        if (!found && fs::exists(path)) found = std::make_shared<const core::PhonemizerDictionary>(readFile(path));
        return found;
    });
    for (const auto& e : errors) std::cerr << label << ", line " << e.line << ": kind " << static_cast<int>(e.kind) << " " << e.text << '\n';
    check(p != nullptr, label + " has errors");
    return p;
}

/// Aliases of a phrase: samples joined by " > ", notes by " / ", syllables of a note by " + ".
/// "R" is a rest, "=" holds the note before.
std::string sing(const core::Phonemizer& p, const Lyrics& lyrics, const std::set<std::string>& bank) {
    struct Part { core::Phonemizer::Syllable syllable; size_t note; };
    std::vector<std::optional<Part>> parts;
    for (size_t i = 0; i < lyrics.size(); ++i) {
        if (lyrics[i] == "R") parts.emplace_back();
        else for (auto& s : p.read(lyrics[i])) parts.push_back(Part{std::move(s), i});
    }
    std::string out;
    const auto exists = [&](const std::string& a) { return bank.empty() || bank.count(a) > 0; };
    const auto at = [&](size_t i) { return i < parts.size() && parts[i] ? &parts[i]->syllable : nullptr; };
    for (size_t i = 0; i < parts.size(); ++i) {
        if (!parts[i]) continue;
        const auto r = p.sing(i > 0 ? at(i - 1) : nullptr, parts[i]->syllable, at(i + 1), exists);
        if (!out.empty()) out += i > 0 && parts[i - 1] && parts[i - 1]->note == parts[i]->note ? " + " : " / ";
        std::string note;
        if (r.hold) note = "=";
        else if (r.note.empty()) note = "?";
        for (const auto* list : {&r.note, &r.end}) for (const auto& x : *list) note += (note.empty() ? "" : " > ") + x.alias;
        out += note;
    }
    return out;
}

void expect(const std::string& got, const std::string& wanted) {
    check(got == wanted, "\n  got    " + got + "\n  wanted " + wanted);
}

void formulas() {
    const std::string lists = "[vowels]\na an e i n\n[consonants]\nk r s t n\n[groups]\nstops = k t\n[map short]\nan = a\n[letters]\nc q = k\nX = s\n[words]\nOlá = k a s\n";
    const auto mixed = load(lists + "[note]\nfirst => - {cv}\n{pv} {cv}\n({pv} {c}) > {cv}\n[end]\n{v} {f1}\nlast => {v} -\n", "mixed");
    // VCV where the bank has it, CVVC where it does not, then CV.
    expect(sing(*mixed, {"ka", "ka", "sa", "ti", "R", "ka"}, {"- ka", "a ka", "a s", "sa", "ti", "i -", "ka"}), "- ka / a ka / a s > sa / ti > i - / - ka");
    expect(sing(*mixed, {"ka", "n", "na"}, {"- ka", "a n", "n na"}), "- ka / a n / n na");
    expect(sing(*mixed, {"olá", "CA", "ca", "k a", "Xa"}, {"- ka", "ka", "sa", "a s"}), "- ka > a s / ka / ka / ka / a s > sa");
    expect(sing(*mixed, {"ka", "?weird alias", "ka"}, {"- ka", "weird alias", "ka"}), "- ka / weird alias / ka");
    expect(sing(*mixed, {"123"}, {"123"}), "?");

    // Several syllables in one lyric.
    expect(sing(*mixed, {"kasati", "n a n"}, {"- ka", "a s", "sa", "ti", "i na", "a n"}), "- ka + a s > sa + ti / i na + a n");

    // Letters that change with what is around them.
    const auto spelling = load("[vowels]\na an\n[consonants]\nk n s z r h\n[letters]\nan~ = a n\n~s~ = z\nss = s\n_r = h\nrr = h\na_ = a k\n[note]\n{cv}{f}\n{cv}\n", "spelling");
    expect(sing(*spelling, {"rana", "ranka", "sasas", "rassar", "arr", "RA"}, {}), "ha + nak / han + kak / sa + zas / ha + sar / ah / hak");

    const auto repeat = load("[vowels]\na\n[consonants]\nk s t r *\n[note]\n!c, v = {pv} => +\n({c1} {c2})* > {cl}{v}\n[end]\n{v} {f1} > (_{f2} | {f2}{f3})*\n", "repeat");
    expect(sing(*repeat, {"s k t r a", "a", "k a s t r"}, {"s k", "k t", "ra", "ka", "a s", "_t", "_r"}), "s k > k t > ra / = / ka > a s > _t > _r");
    expect(sing(*repeat, {"zz a", "s k a s t k"}, {"zza", "ka", "a s", "tk"}), "zza / ka > a s > tk");
    check(sing(*repeat, {std::string(3000, 'k') + "a"}, {"k k", "ka"}).size() > 10000, "a very long cluster");
    check(sing(*spelling, {std::string(20000, 'a')}, {}).size() > 20000, "a very long word");

    const auto tests = load(lists + "[note]\nc1 = stops, pv != e => {pv.short}{c}{v}\n!pv => {v}\\#\n{c}{v}\n[end]\n({v} {nc}) @80\n{v} {f1} @25% > ({f1} {f2})\n", "conditions");
    expect(sing(*tests, {"a", "ka", "e", "ka", "an", "sa"}, {"a#", "aka", "ka", "e", "sa", "a k", "an s"}), "a# > a k / aka / ? / ka / ? > an s / sa");
    const auto a = tests->read("ka").front(), b = tests->read("ta").front();
    const auto all = [](const std::string&) { return true; };
    const auto r = tests->sing(&a, b, &a, all);
    check(r.end.size() == 1 && r.end[0].length == 80 && !r.end[0].percent && r.end[0].intoNext, "length in ms, into the next note");
    const auto f = tests->read("kast").front();
    check(f.start == Lyrics{"k"} && f.vowel == "a" && f.finals == Lyrics{"s", "t"} && !f.endsInVowel, "parts of a syllable");
    const auto s = tests->sing(nullptr, f, nullptr, all);
    check(s.end.size() == 2 && s.end[0].percent && s.end[0].length == 25 && s.end[1].alias == "s t", "length in percent");

    const auto pieces = tests->read("k an, an t,t a , a rw");
    check(pieces.size() == 4 && pieces[0].literal == "k an" && pieces[1].literal == "an t" && pieces[2].literal == "t a" &&
              pieces[3].literal == "a rw" && pieces[1].part, "commas give one exact alias per note");
    check(tests->read("k an,").size() == 1 && tests->read("k an,")[0].literal.empty(), "one piece with a comma is ordinary lyric");
}

void mistakes() {
    using Kind = core::PhonemizerError::Kind;
    const std::pair<const char*, std::pair<int, Kind>> cases[] = {
        {"", {0, Kind::NoVowels}},
        {"[vowels]\na\n", {0, Kind::NoNoteFormulas}},
        {"[vowel]\na\n[vowels]\na\n[note]\n{v}", {1, Kind::UnknownSection}},
        {"hello\n[vowels]\na\n[note]\n{v}", {1, Kind::OutsideSection}},
        {"[vowels]\na\n[letters]\nb\n[note]\n{v}", {4, Kind::MissingEquals}},
        {"[vowels]\na\n[letters]\nb =\n[note]\n{v}", {4, Kind::EmptySide}},
        {"[vowels]\na\n[letters]\nb = x\n[note]\n{v}", {4, Kind::UnknownPhoneme}},
        {"[vowels]\na\n[note]\n{x}", {4, Kind::UnknownVariable}},
        {"[vowels]\na\n[note]\nmaybe => {v}", {4, Kind::UnknownCondition}},
        {"[vowels]\na\n[note]\n{v.x}", {4, Kind::UnknownMap}},
        {"[vowels]\na\n[note]\n({v} > {v}", {4, Kind::Brackets}},
        {"[vowels]\na\n[note]\n{v", {4, Kind::Brackets}},
        {"[vowels]\na\n[note]\n{v} > > {v}", {4, Kind::EmptyFormula}},
        {"[vowels]\na\n[note]\n{v} > ({v} -)", {4, Kind::LastOptional}},
        {"dictionary = nowhere\n[vowels]\na\n[note]\n{v}", {1, Kind::UnknownDictionary}},
        {"[vowels]\na\n[note]\n({v} -)* > {v}", {4, Kind::Repeat}},
        {"[vowels]\na\n[note]\nv = {x} => {v}", {4, Kind::UnknownVariable}},
    };
    for (const auto& [text, wanted] : cases) {
        std::vector<core::PhonemizerError> errors;
        check(!core::Phonemizer::parse(text, errors) && !errors.empty() && errors[0].line == wanted.first && errors[0].kind == wanted.second,
              std::string("mistake not reported: ") + text);
    }
    load("\xEF\xBB\xBF[vowels]\r\na\r\n[note]\r\n{v}\r\n", "byte order mark and CRLF");
}

void polish(const fs::path& dir) {
    const auto pl = load(readFile(dir / "pl" / "PL VCCV.txt"), "PL VCCV");
    const std::set<std::string> bank{"-ta", "a k", "ko", "o-", "a-", "-zu", "u-"};
    expect(sing(*pl, {"ta", "ko"}, bank), "-ta / a k > ko > o-");
    // A cluster with no blend in the bank: "ot", not the transition "o t".
    expect(sing(*pl, {"o", "tpo"}, {"o", "o t", "ot", "po", "o-"}), "o / ot > po > o-");
    // Spelling, a capital with a dot included.
    expect(sing(*pl, {"Żu"}, {"-Zu", "u-"}), "-Zu > u-");
}

void shipped() {
    const fs::path dir = fs::path(UTAU_SOURCE_DIR) / "resources/phonemizers";
    // Each one sits in the folder of the language its heading names, which groups it in the menus.
    int shippedCount = 0;
    for (const auto& folder : fs::directory_iterator(dir)) {
        if (!folder.is_directory() || folder.path().filename() == "dictionaries") continue;
        for (const auto& file : fs::directory_iterator(folder.path())) {
            check(core::Phonemizer::languageOf(readFile(file.path())) == folder.path().filename().string(),
                  "a shipped phonemizer names the language of its folder");
            ++shippedCount;
        }
    }
    check(shippedCount >= 10, "the shipped phonemizers are found");
    polish(dir);
    check(core::Phonemizer::languageOf("nome = X\nidioma = pt-BR\n[vogais]\na\n") == "pt-BR", "idioma, in Portuguese");
    check(core::Phonemizer::languageOf("# language = en\nname = X\n").empty(), "a comment is not the language");
    check(core::Phonemizer::languageOf("[vowels]\na\nlanguage = en\n").empty(), "only the heading is read");
    check(core::Phonemizer::languageOf("idioma = pt-BR    # troque se for de outro idioma\n") == "pt-BR", "a comment after the language");
    check(core::Phonemizer::languageOf(readFile(dir / "template.pt_BR.txt")) == "pt-BR", "the Portuguese template says its language");
    const auto vccv = load(readFile(dir / "pt-BR" / "PT-BR VCCV.txt"), "PT-BR VCCV");
    const std::set<std::string> bank{"- a", "a -", "i -", "a e", "e s", "s a", "a s", "a s-", "a p", "a f", "p an", "an w", "an", "a", "e", "s t", "s tr",
                                     "t r", "_r a", "_r i", "r a", "r i", "f r", "ch a", "sh a", "a sh", "a ch", "k a", "u k",
                                     "en nh", "in d", "d u", "h en", "a rh-", "a `", "u z", "s p", "p in", "- u"};
    expect(sing(*vccv, {"a", "e", "s a"}, bank), "- a / a e / e s > s a > a -");
    expect(sing(*vccv, {"k a", "f r i"}, bank), "k a / a f > f r > _r i > i -");
    expect(sing(*vccv, {"k a", "s t r a"}, bank), "k a / a s > s tr > t r > _r a > a -");
    expect(sing(*vccv, {"k a", "p@w", "ca"}, bank), "k a / a p > p an > an w / u k > k a > a -");
    expect(sing(*vccv, {"sha", "cha", "k a s"}, bank), "sh a / a ch > ch a / k a > a s-");
    // From the notes of the BRAPA VCCV voicebank.
    expect(sing(*vccv, {"h en nh", "d u"}, bank), "h en > en nh / in d > d u");
    expect(sing(*vccv, {"u z p in"}, bank), "- u + u z > s p > p in");
    expect(sing(*vccv, {"k a r", "R", "k a `"}, bank), "k a > a rh- / k a > a `");
    expect(sing(*vccv, {"k a", "s", "k a", "rh"}, bank), "k a / a s- / k a / a rh-");
    expect(sing(*vccv, {"s e", "y", "b", "b a"}, {"s e", "e y", "i b", "b a"}), "s e / e y / i b / b a");
    // The bank has "e rh-" only with the dash, whatever comes next.
    const std::set<std::string> coda{"v e", "e r", "e rh-", "ch i", "- a", "a", "r a", "i -", "a -", "e vf"};
    expect(sing(*vccv, {"v e rh", "chi"}, coda), "v e > e rh- / ch i > i -");
    expect(sing(*vccv, {"v e r", "chi"}, coda), "v e > e rh- / ch i > i -");
    expect(sing(*vccv, {"v e rh", "a"}, coda), "v e > e rh- / a > a -");
    expect(sing(*vccv, {"v e r", "a"}, coda), "v e > e r / r a > a -");
    expect(sing(*vccv, {"v e vf"}, coda), "v e > e vf");
    expect(sing(*vccv, {"n@U"}, {"n an", "an un", "un -"}), "n an + an un > un -");
    const auto sounds = [](const core::Phonemizer& p, const std::string& word) {
        std::string out;
        for (const auto& s : p.read(word)) {
            out += out.empty() ? "" : ".";
            for (const auto& c : s.start) out += c + " ";
            out += s.vowel;
            for (const auto& c : s.finals) out += " " + c;
        }
        return out;
    };
    for (const char* name : {"PT-BR VCCV.txt", "PT-BR CVC.txt"}) {
        const auto pt = load(readFile(dir / "pt-BR" / name), name);
        const std::pair<const char*, const char*> portuguese[] = {
            {"re", "r e"}, {"n@U", "n an.un"}, {"s@w", "s an w"}, {"p71", "p en.in"}, {"quX", "k eh"}, {"vu", "v u"}, {"soh", "s oh"}, {"tu", "t u"},
            {"ti", "t i"}, {"dji", "dj i"}, {"sey", "s e y"}, {"mai", "m a.i"}, {"zirh", "z i rh"}, {"nhQ", "nh un"}, {"Choh", "sh oh"}, {"ma", "m a"},
            {"uma", "u.m a"}, {"pão", "p an w"}, {"ve rh", "v e rh"}, {"a~", "an"}, {"cha", "ch a"}, {"tcha", "ch a"}, {"kon", "k on"}, {"u -", "u -"}};
        for (const auto& [word, wanted] : portuguese) expect(std::string(word) + ": " + sounds(*pt, word), std::string(word) + ": " + wanted);
    }

    const auto prizma = load(readFile(dir / "pt-BR" / "PRIZMA PT-BR.txt"), "PRIZMA PT-BR");
    // The aliases of the PRIZMA method: every CV and VC, the tails and the releases.
    std::set<std::string> prizmaBank{"AP", "s", "sh", "ax -"};
    const Lyrics oral{"a", "e", "i", "o", "u", "e'", "o'"}, nasal{"An", "En", "In", "On", "Un"};
    for (const auto* vowels : {&oral, &nasal}) {
        for (const auto& v : *vowels) {
            // A nasal is "k A" where the vowel starts and "An k" where it ends.
            const std::string cv = vowels == &nasal ? v.substr(0, 1) : v;
            prizmaBank.insert({"- " + cv, cv, v + " -", "vf " + cv, v + " vf", v + "y s", v + "w s", v + "y s-", v + "w s-"});
            for (const char* c : {"b", "ch", "d", "dj", "dz", "f", "g", "h", "j", "k", "l", "lh", "m", "n", "nh", "p", "r", "s", "sh", "t", "ts", "v", "w", "y", "z"}) {
                prizmaBank.insert({c + (" " + cv), v + " " + c});
            }
            for (const char* c : {"s", "sh", "w", "y"}) prizmaBank.insert(v + " " + c + "-");
            if (vowels == &oral) prizmaBank.insert({v + " r-", v + " h-"});
        }
    }
    for (const char* c : {"b", "ch", "d", "dj", "dz", "f", "g", "k", "p", "t", "ts", "v"}) prizmaBank.insert(std::string(c) + " -");
    const std::pair<Lyrics, const char*> prizmaCases[] = {
        // The examples of the author of the method.
        {{"lhi", "kay", "bE"}, "lh i / i k > k a > a y / b E > En -"},
        {{"m a y sh", "k l a", "r u"}, "m a > a y > i sh / k a > l a / a r > r u > u -"},
        {{"m a y z", "e w"}, "m a > a y > i z / z e > e w-"},
        {{"m a y", "z e w"}, "m a > a y > i z / z e > e w-"},
        {{"b e' k"}, "b e' > e' k > k -"},
        {{"b e'", "k"}, "b e' / e' k > k -"},
        {{"k", "R", "b", "R", "d"}, "k - / b - / d -"},
        {{"tra"}, "t a > r a > a -"},
        {{"a", "bla"}, "- a / a b > b a > l a > a -"},
        {{"kwa", "lya", "twa"}, "k u > w a / a l > l i > y a / a t > t u > w a > a -"},
        {{"a", "e", "o'"}, "- a / e / o' > o' -"},
        {{"arr", "R", "ah"}, "- a > a h- / - a > a h-"},
        {{"arr", "ka"}, "- a > a h / k a > a -"},
        {{"k e y s"}, "k e > ey s-"},
        {{"k An w s", "ta"}, "k A > Anw s / t a > a -"},
        {{"k a y", "s a"}, "k a > ay s / s a > a -"},
        {{"m a y sh"}, "m a > a y > i sh-"},
        {{"p An s", "R", "p An w"}, "p A > An s- / p A > An w-"},
        // Accents.
        {{"pé", "só", "lã", "pão", "voc\u00ea"}, "p e' / e' s > s o' / o' l > l A / An p > p A > An w / v o + o k > k e > e -"},
        // Extras.
        {{"ka", "AP", "a"}, "k a > a - / AP / - a > a -"},
        {{"vf a", "R", "k a vf"}, "vf a > a - / k a > a vf"},
        {{"k An ax"}, "k A > ax -"},
        // Clusters inside words and a sound at the end that the next note continues.
        {{"k a", "s t r a"}, "k a / a s > t a > r a > a -"},
        {{"s t a"}, "s > t a > a -"},
        {{"m a r", "a"}, "m a > a r / r a > a -"},
        {{"b e' k", "t a"}, "b e' > e' k > k - / t a > a -"},
        {{"b e' k", "k a"}, "b e' > e' k / k a > a -"},
        {{"k a y s", "R", "k a", "s"}, "k a > ay s- / k a / a s-"},
        {{"maysa"}, "m a + ay s > s a > a -"},
        {{"k a", "a"}, "k a / a > a -"},
    };
    for (const auto& [lyrics, wanted] : prizmaCases) expect(sing(*prizma, lyrics, prizmaBank), wanted);
    // The same method with the vowel names of the oto.ini of EDDIE V3.
    const std::set<std::string> eddie{"- a", "s oh", "oh s", "oh -", "k an", "an k", "an s-", "an w-", "b eh", "eh k", "k -", "t an", "r an", "an t"};
    expect(sing(*prizma, {"s ó", "só"}, eddie), "s oh / oh s > s oh > oh -");
    expect(sing(*prizma, {"kAns", "R", "kã", "tr\303\243w"}, eddie), "k an > an s- / k an / an t > t an > r an > an w-");
    expect(sing(*prizma, {"b\303\251k"}, eddie), "b eh > eh k > k -");
    // Nasal vowels in lower case, as the BRAPA projects write them.
    for (const auto& [word, wanted] : std::initializer_list<std::pair<const char*, const char*>>{
             {"tun", "t Un"}, {"tum", "t Un"}, {"dun", "d Un"}, {"t un", "t Un"}, {"tUn", "t Un"}, {"t u n", "t u n"}, {"kans", "k An s"}, {"bem", "b En"},
             {"una", "u.n a"}, {"uma", "u.m a"}, {"manha", "m a.nh a"}, {"kanta", "k An.t a"}, {"kanw", "k An w"}, {"nhu", "nh u"}, {"mun", "m Un"}})
        expect(std::string(word) + ": " + sounds(*prizma, word), std::string(word) + ": " + wanted);
    expect(sing(*prizma, {"tun", "ts -", "tun", "dun"}, {"t un", "un t", "un ts", "ts -", "un d", "d un", "un -"}), "t un / un ts > ts - / t un / un d > d un > un -");
    // Every accent: joined, spaced, in capitals and decomposed (letter and accent apart).
    const std::pair<const char*, const char*> accents[] = {
        {"K\303\200", "k a"}, {"K\303\201", "k a"}, {"K\303\202", "k An"}, {"K\303\203", "k An"}, {"K\303\211", "k e'"},
        {"K\303\212", "k e"}, {"K\303\215", "k i"}, {"K\303\223", "k o'"}, {"K\303\224", "k o"}, {"K\303\225", "k On"},
        {"K\303\232", "k u"}, {"K\303\234", "k u"}, {"K\304\250", "k In"}, {"K\305\250", "k Un"}, {"K\341\272\274", "k En"},
        {"avo\314\201", "a.v o'"}, {"av\303\263", "a.v o'"}, {"chape\314\201u", "ch a.p e'.u"}, {"chap\303\251u", "ch a.p e'.u"},
        {"k A\314\200", "k a"}, {"k A\314\201", "k a"}, {"k A\314\202", "k An"}, {"k A\314\203", "k An"}, {"k E\314\201", "k e'"},
        {"k E\314\202", "k e"}, {"k E\314\203", "k En"}, {"k I\314\201", "k i"}, {"k I\314\203", "k In"}, {"k O\314\201", "k o'"},
        {"k O\314\202", "k o"}, {"k O\314\203", "k On"}, {"k U\314\201", "k u"}, {"k U\314\203", "k Un"}, {"k U\314\210", "k u"},
        {"k a\314\200", "k a"}, {"k a\314\201", "k a"}, {"k a\314\202", "k An"}, {"k a\314\203", "k An"}, {"k e\314\201", "k e'"},
        {"k e\314\202", "k e"}, {"k e\314\203", "k En"}, {"k i\314\201", "k i"}, {"k i\314\203", "k In"}, {"k o\314\201", "k o'"},
        {"k o\314\202", "k o"}, {"k o\314\203", "k On"}, {"k u\314\201", "k u"}, {"k u\314\203", "k Un"}, {"k u\314\210", "k u"},
        {"k \303\200", "k a"}, {"k \303\201", "k a"}, {"k \303\202", "k An"}, {"k \303\203", "k An"}, {"k \303\211", "k e'"},
        {"k \303\212", "k e"}, {"k \303\215", "k i"}, {"k \303\223", "k o'"}, {"k \303\224", "k o"}, {"k \303\225", "k On"},
        {"k \303\232", "k u"}, {"k \303\234", "k u"}, {"k \303\240", "k a"}, {"k \303\241", "k a"}, {"k \303\242", "k An"},
        {"k \303\243", "k An"}, {"k \303\251", "k e'"}, {"k \303\252", "k e"}, {"k \303\255", "k i"}, {"k \303\263", "k o'"},
        {"k \303\264", "k o"}, {"k \303\265", "k On"}, {"k \303\272", "k u"}, {"k \303\274", "k u"}, {"k \304\250", "k In"},
        {"k \304\251", "k In"}, {"k \305\250", "k Un"}, {"k \305\251", "k Un"}, {"k \341\272\274", "k En"}, {"k \341\272\275", "k En"},
        {"ka\314\200", "k a"}, {"ka\314\201", "k a"}, {"ka\314\202", "k An"}, {"ka\314\203", "k An"}, {"ke\314\201", "k e'"},
        {"ke\314\202", "k e"}, {"ke\314\203", "k En"}, {"ki\314\201", "k i"}, {"ki\314\203", "k In"}, {"ko\314\201", "k o'"},
        {"ko\314\202", "k o"}, {"ko\314\203", "k On"}, {"ku\314\201", "k u"}, {"ku\314\203", "k Un"}, {"ku\314\210", "k u"},
        {"k\303\240", "k a"}, {"k\303\241", "k a"}, {"k\303\242", "k An"}, {"k\303\243", "k An"}, {"k\303\251", "k e'"},
        {"k\303\252", "k e"}, {"k\303\255", "k i"}, {"k\303\263", "k o'"}, {"k\303\264", "k o"}, {"k\303\265", "k On"},
        {"k\303\272", "k u"}, {"k\303\274", "k u"}, {"k\304\251", "k In"}, {"k\305\251", "k Un"}, {"k\341\272\275", "k En"},
        {"lh e\314\201", "lh e'"}, {"lh \303\251", "lh e'"}, {"mac\314\247a\314\203", "m a.s An"}, {"ma\303\247\303\243", "m a.s An"},
        {"ma\314\203e", "m An y"}, {"m\303\243e", "m An y"}, {"pa\314\203o", "p An w"}, {"po\314\203e", "p On y"}, {"p\303\243o", "p An w"},
        {"p\303\265e", "p On y"},};
    for (const auto& [word, wanted] : accents) expect(std::string(word) + ": " + sounds(*prizma, word), std::string(word) + ": " + wanted);
    // The samples that join consonants, where the bank has them.
    for (const char* a : {"t r", "b r", "p l", "y k", "y t", "w t", "y b", "w s", "ay sh-", "Any sh-"}) prizmaBank.insert(a);
    const std::pair<Lyrics, const char*> joins[] = {
        {{"tra", "pla"}, "t r > r a / a p > p l > l a > a -"},
        {{"a", "stra"}, "- a / a s > t r > r a > a -"},
        {{"noyti"}, "n o + o y > y t > t i > i -"},
        {{"owtru"}, "- o + o w > w t > t r > r u > u -"},
        {{"kay", "ka"}, "k a > a y > y k / k a > a -"},
        {{"kay", "bE"}, "k a > a y > y b / b E > En -"},
        {{"b a y k"}, "b a > a y > y k > k -"},
        {{"m a y sh", "R", "k An y sh"}, "m a > ay sh- / k A > Any sh-"},
        {{"dra"}, "d a > r a > a -"},
    };
    for (const auto& [lyrics, wanted] : joins) expect(sing(*prizma, lyrics, prizmaBank), wanted);
    // A voicebank without the VCC recordings.
    std::erase_if(prizmaBank, [](const std::string& a) { return a.find("y s") != std::string::npos || a.find("w s") != std::string::npos; });
    expect(sing(*prizma, {"k a y s", "R", "k a y s", "t a"}, prizmaBank), "k a > a y > i s- / k a > a y > i s / t a > a -");

    const auto cvc = load(readFile(dir / "pt-BR" / "PT-BR CVC.txt"), "PT-BR CVC");
    const std::set<std::string> cvcBank{"- a", "a -", "a s", "a k", "a t", "t -", "s -", "- s", "- t", "-r a", "-k a", "k a", "s a", "r a", "a s-", "a rh", "_e", "a r", "a h!", "h! a", "- h!"};
    expect(sing(*cvc, {"a", "a", "s a", "e"}, cvcBank), "- a / = / a s > s a / _e");
    expect(sing(*cvc, {"s t r a"}, cvcBank), "- s > - t > -r a > a -");
    expect(sing(*cvc, {"k a", "s t r a"}, cvcBank), "-k a / a s > t - > -r a > a -");
    expect(sing(*cvc, {"k a", "t s r a s t"}, cvcBank), "-k a / a t > t - > s - > -r a > a s- > t -");
    expect(sing(*cvc, {"a", "rh a", "h! a"}, cvcBank), "- a / a rh > r a / a h! > h! a > a -");

    const auto japanese = load(readFile(dir / "ja" / "JA VCV + CVVC.txt"), "JA VCV + CVVC");
    expect(sing(*japanese, {"ka", "しゃ", "ん"}, {"- か", "a しゃ", "a ん", "n R"}), "- か / a しゃ / a ん > n R");
    expect(sing(*japanese, {"か", "shi", "か", "a"}, {"か", "し", "a sh", "i k", "あ", "* あ", "a -"}), "か / a sh > し / i k > か / * あ > a -");
    expect(sing(*japanese, {"ka", "チャ"}, {"ka", "cha", "a ch"}), "ka / a ch > cha");
    expect(sing(*japanese, {"さくら"}, {"- さ", "a く", "u ら", "a R"}), "- さ + a く + u ら > a R");
    expect(sing(*japanese, {"さ", "き", "ち", "か"}, {"- s", "さ", "a ky", "き", "i t", "ち", "か"}), "- s > さ / a ky > き / i t > ち / か");
    expect(sing(*japanese, {"あ", "っ", "か", "- さ", "a t", "た"}, {"- あ", "a k", "か", "- さ", "a t", "た"}), "- あ / a k / か / - さ / a t / た");

    const auto arpa = load(readFile(dir / "en" / "EN Arpasing.txt"), "EN Arpasing");
    expect(sing(*arpa, {"good", "morning"}, {}), "- g > g uh > uh d / d m > m ao + ao r > r n > n ih > ih ng > ng -");
    expect(sing(*arpa, {"read", "R", "read[r iy d]", "R", "r iy d"}, {}), "- r > r eh > eh d > d - / - r > r iy > iy d > d - / - r > r iy > iy d > d -");
    expect(sing(*arpa, {"hi"}, {"- hh", "hh ay", "ay -"}), "- hh > hh ay > ay -");
    expect(sing(*arpa, {"cat"}, {"- k", "k ah", "ae t"}), "- k > k ah > ae t");
    expect(sounds(*arpa, "Don\u2019t,"), "d ow n t");
    expect(sounds(*arpa, "blorking"), "b l ao.r k ih ng");
    expect(sounds(*arpa, "splake"), "s p l ey k");

    const auto french = load(readFile(dir / "fr" / "FR VCCV.txt"), "FR VCCV");
    expect(sing(*french, {"montagne"}, {"- m0", "0 t", "tA", "A J", "J -"}), "- m0 + 0 t > tA > A J > J -");
    const auto fraloids = load(readFile(dir / "fr" / "FR CVVC.txt"), "FR CVVC");
    expect(sing(*fraloids, {"t ah", "r ih"}, {"ta", "a r", "ri", "i -"}), "ta / a r > ri > i -");
    const auto russian = load(readFile(dir / "ru" / "RU VCCV.txt"), "RU VCCV");
    expect(sing(*russian, {"Мир"}, {"- m'", "m'i", "i r", "r -"}), "- m' > m'i > i r > r -");
    const auto russianCvc = load(readFile(dir / "ru" / "RU CVC.txt"), "RU CVC");
    expect(sing(*russianCvc, {"мир"}, {"-m'i", "ir-"}), "-m'i > ir-");
    // As in the test of OpenUtau, and with the finals written in full.
    const auto chinese = load(readFile(dir / "zh" / "ZH CVVC + VCV.txt"), "ZH CVVC + VCV");
    expect(sing(*chinese, {"鸡", "ni", "tai", "美"}, {"- ji", "i ny", "ni", "i t", "tai", "ai m", "mei", "ei R"}), "- ji / i ny > ni / i t > tai / ai m > mei > ei R");
    expect(sing(*chinese, {"tian", "xia"}, {"tian", "ian x", "xia", "a -"}), "tian / ian x > xia > a -");
    const auto arabic = load(readFile(dir / "ar" / "AR CVC + VCCV.txt"), "AR CVC + VCCV");
    expect(sing(*arabic, {"7abibi"}, {"- 7a", "a b", "bi", "i b", "i -"}), "- 7a + a b > bi + i b > bi > i -");

    const auto en = load(readFile(dir / "template.txt"), "template"), pt = load(readFile(dir / "template.pt_BR.txt"), "template.pt_BR");
    const std::set<std::string> cv{"ka", "a k", "a -", "a"};
    expect(sing(*en, {"ka", "ca"}, cv), "ka / a k > ka > a -");
    expect(sing(*pt, {"ka", "ca"}, cv), "ka / a k > ka > a -");

    // Every complete example of the guides has to work.
    for (const char* guide : {"docs/phonemizers.md", "docs/phonemizers.pt-BR.md"}) {
        std::istringstream in(readFile(fs::path(UTAU_SOURCE_DIR) / guide));
        std::string block;
        bool inside = false;
        int tried = 0;
        for (std::string line; std::getline(in, line);) {
            if (line.rfind("```", 0) == 0) {
                if (inside && block.find("[vo") != std::string::npos && (block.find("[note]") != std::string::npos || block.find("[nota]") != std::string::npos)) {
                    load(block, std::string(guide) + " example " + std::to_string(++tried));
                }
                inside = !inside;
                block.clear();
            } else if (inside) block += line + "\n";
        }
        check(tried >= 6, std::string(guide) + ": examples not found");
    }
}

void schedule() {
    // A fresh folder with a random name (portable: no mkdtemp on Windows).
    fs::path name;
    {
        std::random_device rd;
        bool made = false;
        for (int attempt = 0; attempt < 16 && !made; ++attempt) {
            name = fs::temp_directory_path() / ("phonemizer-tests-" + std::to_string(rd()));
            std::error_code ec;
            made = fs::create_directory(name, ec);
        }
        check(made, "temporary folder");
    }
    struct Cleanup { fs::path dir; ~Cleanup() { std::error_code ec; fs::remove_all(dir, ec); } } cleanup{name};
    std::vector<float> wav(44100);
    for (size_t i = 0; i < wav.size(); ++i) wav[i] = 0.3f * static_cast<float>(std::sin(static_cast<double>(i) * 0.03));
    check(core::saveWavFile16((cleanup.dir / "a.wav").string(), 44100, wav), "sample");
    {
        std::ofstream oto(cleanup.dir / "oto.ini");
        for (const char* alias : {"ka", "ta", "ra"}) oto << "a.wav=" << alias << ",50,100,-800,60,20\n";
        for (const char* alias : {"a k", "a t", "t r", "a s", "s -", "a -"}) oto << "a.wav=" << alias << ",50,140,-300,80,30\n";
    }
    audio::VoicebankCache cache;
    core::Voicebank vb;
    check(cache.loadDirectory(cleanup.dir.string(), vb), "voicebank");
    const auto note = [](int id, int start, int length, const char* lyric) {
        core::Note n;
        n.id = id; n.startTick = start; n.lengthTicks = length; n.lyric = lyric;
        return n;
    };
    core::Project project;
    project.tempo = 120;
    const std::vector<core::Note> notes{note(1, 480, 480, "ka"), note(2, 960, 480, "ta"), note(3, 1440, 480, "tra"), note(4, 1920, 240, "+"), note(5, 2640, 480, "kas")};
    project.activeTrack().notes = notes;
    audio::SynthEngine engine;
    const auto automatic = engine.computeNoteTimings(project, notes, cache);
    const auto rendered = engine.renderProject(project, cache).samples;

    cache.setPhonemizer(load("[vowels]\na\n[consonants]\nk t r s\n[note]\n({pv} {c1}) > ({c1} {c2}) > {cl}{v}\n[end]\n{v} {f1} > ({f1} -)\nlast => {v} -\n"
                             , "schedule"));
    for (const double shrink : {1.0, 0.1}) { // also with notes far too short for their samples
        auto phrase = notes;
        for (auto& n : phrase) { n.startTick = static_cast<int>(n.startTick * shrink); n.lengthTicks = static_cast<int>(n.lengthTicks * shrink); }
        const auto t = engine.computeNoteTimings(project, phrase, cache);
        if (shrink == 1.0) {
            std::string got;
            for (const auto& x : t) got += std::to_string(x.noteId) + ":" + x.alias + (x.ending ? "* " : " ");
            expect(got, "1:ka 2:a t 2:ta 3:a t 3:t r 3:ra 3:a -* 5:ka 5:a s* 5:s -* ");
            check(std::abs(t[2].nominalStartSec - 1.0) < 1e-9 && std::abs(t[5].nominalStartSec - 1.5) < 1e-9, "the vowel stays on the beat");
            check(std::abs(t[1].nominalStartSec - t[2].actualStartSec) < 1e-9, "a transition reaches its consonant when the syllable starts");
            check(std::abs(t[6].actualEndSec - 2.25) < 1e-9, "the ending closes the held note");
        }
        for (size_t i = 0; i < t.size(); ++i) {
            check(t[i].actualEndSec > t[i].actualStartSec && t[i].stpExtraMs > -1e-6, "length of " + t[i].alias);
            if (i == 0) continue;
            check(t[i].actualStartSec > t[i - 1].actualStartSec, "order of " + t[i].alias);
            const bool gap = t[i].noteId == 5 && t[i - 1].noteId != 5;
            check(gap || (t[i].crossfadeInSec > 0.0 && std::abs(t[i - 1].actualEndSec - t[i].actualStartSec - t[i].crossfadeInSec) < 1e-9), "gap before " + t[i].alias);
        }
        project.activeTrack().notes = phrase;
        const auto out = engine.renderProject(project, cache).samples;
        double peak = 0.0;
        for (float x : out) peak = std::max(peak, static_cast<double>(std::abs(x)));
        check(peak > 0.05 && peak < 0.99, "audio");
    }
    // The samples after the main one follow the note they sound in: its curves at their real time,
    // its flags, intensity and envelope. "a -" of "tra" sounds in the "+" note that holds it.
    {
        auto voiced = notes;
        for (auto& n : voiced) n.envelope.v1 = 0, n.envelope.v2 = n.envelope.v3 = n.envelope.v5 = 30;
        voiced[2].flags = "g1";
        voiced[3].flags = "g5";
        voiced[2].intensity = 90;
        voiced[3].intensity = 40;
        voiced[3].tensionCurve = {{0.0, -10.0}, {200.0, -90.0}};
        project.activeTrack().notes = voiced;
        const auto spy = std::make_shared<SpyResampler>();
        audio::SynthEngine spied;
        spied.setResampler(spy);
        spied.renderProject(project, cache);
        const auto timings = spied.computeNoteTimings(project, voiced, cache);
        const auto ending = std::find_if(timings.begin(), timings.end(), [](const auto& t) { return t.alias == "a -"; });
        check(ending != timings.end() && spy->asked.count("a -") == 1, "the ending is rendered");
        const auto& req = spy->asked.at("a -");
        check(req.flags == "g5" && req.intensity == 40, "the ending takes the flags and intensity of the note it sounds in");
        check(!req.tensionCurve.empty() && std::abs(req.curveOffsetMs - (ending->actualStartSec - 2.0) * 1000.0) < 1e-6,
              "the curves of an ending are read at its place in the note");
        for (const auto& point : ending->envelope) check(point.value <= 0.3 + 1e-9, "the envelope reaches the ending");
        const auto& main = spy->asked.at("ra");
        check(main.flags == "g1" && main.intensity == 90, "the main sample keeps its own note");
    }
    project.activeTrack().notes = notes;

    // ACPT writes what is in use: accepting it must not move anything.
    auto accepted = notes;
    const auto before = engine.computeNoteTimings(project, notes, cache);
    audio::applyAutoParameters(accepted, before);
    const auto after = engine.computeNoteTimings(project, accepted, cache);
    check(before.size() == after.size(), "samples after ACPT");
    for (size_t i = 0; i < before.size(); ++i) check(std::abs(before[i].actualStartSec - after[i].actualStartSec) < 1e-6, "ACPT moved " + before[i].alias);

    // Each sample of a note has its own lengths. Shortening the final "a -" of "tra" (part 1) moves only
    // that sample's start, towards its end: the transitions "a t", "t r" and the syllable "ra" stay.
    {
        auto edited = notes;
        edited[2].partStretch[1] = {50, 50};
        const auto plain = engine.computeNoteTimings(project, notes, cache);
        const auto shorter = engine.computeNoteTimings(project, edited, cache);
        check(plain.size() == shorter.size(), "samples after stretching an ending");
        bool endingMoved = false;
        for (size_t i = 0; i < plain.size(); ++i) {
            const bool ending = plain[i].noteId == 3 && plain[i].alias == "a -";
            if (ending) {
                endingMoved = shorter[i].actualStartSec > plain[i].actualStartSec + 1e-4;
                check(std::abs(shorter[i].actualEndSec - plain[i].actualEndSec) < 1e-6, "the ending still ends with its note");
                continue;
            }
            check(std::abs(shorter[i].actualStartSec - plain[i].actualStartSec) < 1e-6 && std::abs(shorter[i].nominalStartSec - plain[i].nominalStartSec) < 1e-6,
                  "stretching the ending moved " + plain[i].alias);
        }
        check(endingMoved, "the shorter ending starts later");
        // The main sample's own setting does not reach the ending either.
        auto main = notes;
        main[2].vowelStretch = 50;
        const auto mainOnly = engine.computeNoteTimings(project, main, cache);
        for (size_t i = 0; i < plain.size(); ++i) {
            if (plain[i].noteId == 3 && plain[i].alias == "a -") {
                check(std::abs(mainOnly[i].actualStartSec - plain[i].actualStartSec) < 1e-6 &&
                          std::abs(mainOnly[i].actualEndSec - plain[i].actualEndSec) < 1e-6,
                      "the main sample's vowel leaves the ending alone");
            }
        }
    }

    // A word spread over the "+" after it; what is left over shares the last one. "+~" only holds.
    cache.setPhonemizer(load("[vowels]\na\n[consonants]\nk t r s\n[note]\n!c => +\n({pv} {c}) > {c}{v}\n[end]\nlast => {v} -\n", "words"));
    auto words = std::vector<core::Note>{note(1, 0, 480, "kata"), note(2, 480, 480, "+~"), note(3, 960, 480, "+"), note(4, 1440, 480, "karata"), note(5, 1920, 480, "+"), note(6, 2400, 480, "a")};
    words[3].preUtteranceOverrideMs = 30.0;
    words[3].stpMs = 5.0;
    const auto spread = engine.computeNoteTimings(project, words, cache);
    std::string got;
    for (const auto& x : spread) {
        char at[16];
        std::snprintf(at, sizeof at, "@%.2f", x.nominalStartSec);
        got += std::to_string(x.noteId) + ":" + x.alias + (x.alias.size() == 2 ? at : "") + (x.ending ? "* " : " ");
    }
    expect(got, "1:ka@0.00 3:a t 3:ta@1.00 4:a k 4:ka@1.50 5:ra@2.00 5:a t* 5:ta@2.25* 5:a -* ");
    check(spread.front().tiedNoteIds == std::vector<int>{2} && spread[7].tiedNoteIds == std::vector<int>{6}, "held notes");
    check(std::abs(spread[4].preutterSec - 0.03) < 1e-9 && std::abs(spread[7].stpExtraMs) < 1000.0, "parameters of the first syllable only");
    auto kept = words;
    audio::applyAutoParameters(kept, spread);
    const auto same = engine.computeNoteTimings(project, kept, cache);
    for (size_t i = 0; i < spread.size(); ++i) check(std::abs(spread[i].actualStartSec - same.at(i).actualStartSec) < 1e-6, "ACPT moved syllable " + spread[i].alias);
    words = {note(1, 0, 60, "karatakaratakaratakaratakaratakarata"), note(2, 60, 480, "ka")};
    const auto crowded = engine.computeNoteTimings(project, words, cache);
    for (size_t i = 1; i < crowded.size(); ++i) check(crowded[i].actualStartSec > crowded[i - 1].actualStartSec, "order in a crowded note");
    project.activeTrack().notes = words;
    check(!engine.renderProject(project, cache).samples.empty(), "a crowded note renders");
    project.activeTrack().notes = notes;

    cache.setPhonemizer(nullptr);
    const auto again = engine.computeNoteTimings(project, notes, cache);
    check(again.size() == automatic.size() && engine.renderProject(project, cache).samples == rendered, "automatic mode comes back unchanged");

    // The lead-in from silence ("- k", "-k") at a phrase start can be turned off, in both modes.
    {
        std::ofstream oto(cleanup.dir / "oto.ini", std::ios::app);
        for (const char* alias : {"- k", "-t"}) oto << "a.wav=" << alias << ",50,140,-300,80,30\n";
    }
    audio::VoicebankCache starts;
    check(starts.loadDirectory(cleanup.dir.string(), vb), "voicebank with lead-ins");
    const std::vector<core::Note> phrase{note(1, 480, 480, "ka"), note(2, 960, 480, "ka")};
    const auto aliases = [&]() {
        std::string out;
        for (const auto& x : engine.computeNoteTimings(project, phrase, starts)) out += std::to_string(x.noteId) + ":" + x.alias + " ";
        return out;
    };
    expect(aliases(), "1:- k 1:ka 2:a k 2:ka ");
    starts.setAutoStarts(false);
    expect(aliases(), "1:ka 2:a k 2:ka ");
    starts.setAutoStarts(true);
    starts.setPhonemizer(load("[vowels]\na\n[consonants]\nk t\n[note]\nfirst => (-{c1}) > {c1}{v}\n({pv} {c1}) > {c1}{v}\n", "starts"));
    const std::vector<core::Note> spoken{note(1, 480, 480, "ta"), note(2, 960, 480, "ta")};
    const auto spokenAliases = [&]() {
        std::string out;
        for (const auto& x : engine.computeNoteTimings(project, spoken, starts)) out += std::to_string(x.noteId) + ":" + x.alias + " ";
        return out;
    };
    expect(spokenAliases(), "1:-t 1:ta 2:a t 2:ta ");
    starts.setAutoStarts(false);
    expect(spokenAliases(), "1:ta 2:a t 2:ta ");
    check(core::isPhraseStartAlias("- k") && core::isPhraseStartAlias("-k") && !core::isPhraseStartAlias("-") && !core::isPhraseStartAlias("ka"), "lead-in aliases");
}

// "D3 " is in the map but not in the bank: those notes sing the nearest recorded pitch.
void missingPitch() {
    audio::VoicebankCache cache;
    core::Voicebank vb;
    for (const char* alias : {"B3 か", "F#3 か", "F#3 a", "さ"}) {
        core::OtoEntry e;
        e.wavFile = std::string(alias) + ".wav";
        e.alias = alias;
        vb.entries.push_back(e);
    }
    cache.setVoicebank(vb);
    core::PrefixMap map;
    map.parse("B3\tB3 \t\nA#3\tF#3 \t\nF#3\tF#3 \t\nF3\tD3 \t\nC3\tD3 \t\n");
    cache.setPrefixMap(map);
    const auto alias = [&](const char* lyric, int midi) {
        const auto* plain = cache.findAlias(lyric, midi);
        check(plain == cache.findOto(lyric, midi, ""), "same alias with and without a phonemizer");
        return plain ? plain->alias : std::string("-");
    };
    expect(alias("か", 59), "B3 か");
    expect(alias("か", 58), "F#3 か");
    expect(alias("か", 53), "F#3 か");
    expect(alias("か", 48), "F#3 か");
    expect(alias("さ", 48), "さ");
    expect(alias("a", 59), "-");
    check(cache.prefixMap().entries().at(48).prefix == "D3 ", "the map itself is left as written");
}

} // namespace

/// The builder reads a file into parts and writes it again: every shipped one must sing the same.
void drafts() {
    const fs::path dir = fs::path(UTAU_SOURCE_DIR) / "resources/phonemizers";
    const Lyrics lyrics{"ka", "a", "sa", "R", "tra", "mar", "R", "i", "kat", "pa", "su", "n@U", "hello", "world", "ni", "hao", "かさ", "привет", "bonjour", "salam"};
    std::set<std::string> none;
    int count = 0;
    for (const auto& folder : fs::directory_iterator(dir)) {
        if (!folder.is_directory() || folder.path().filename() == "dictionaries") continue;
        for (const auto& file : fs::directory_iterator(folder.path())) {
            const std::string text = readFile(file.path());
            const std::string again = core::writePhonemizerDraft(core::readPhonemizerDraft(text));
            const auto a = load(text, file.path().filename().string());
            const auto b = load(again, file.path().filename().string() + " written again");
            check(a->name() == b->name(), "the name is kept: " + file.path().string());
            check(core::Phonemizer::languageOf(again) == core::Phonemizer::languageOf(text), "the language is kept");
            // Some aliases exist and some do not, so later formulas are tried too.
            std::set<std::string> bank;
            for (const std::string& l : lyrics) {
                for (auto& s : a->read(l)) {
                    const auto r = a->sing(nullptr, s, nullptr, [&](const std::string& x) { if (std::hash<std::string>{}(x) % 3) bank.insert(x); return true; });
                    (void)r;
                }
            }
            expect(sing(*b, lyrics, none), sing(*a, lyrics, none));
            expect(sing(*b, lyrics, bank), sing(*a, lyrics, bank));
            check(core::readPhonemizerDraft(again).note.size() == core::readPhonemizerDraft(text).note.size(), "the formulas are kept");
            check(core::writePhonemizerDraft(core::readPhonemizerDraft(again)) == again, "a second time writes the same");
            ++count;
        }
    }
    check(count >= 10, "the shipped phonemizers are read as drafts");

    const auto d = core::readPhonemizerDraft("nome = Meu\nidioma = pt-BR # comentário\n\n[vogais]\na e\n[consoantes]\nk s\n[letras]\nc = k\n[nota]\n# o começo\nfirst => - {cv}\n{cv}\n[fim]\nlast => {v} -\n");
    check(d.name == "Meu" && d.language == "pt-BR" && d.portuguese, "heading of a draft");
    check(d.vowels == std::vector<std::string>{"a", "e"} && d.consonants.size() == 2 && d.letters.size() == 1, "sounds of a draft");
    check(d.note.size() == 2 && d.note[0].comment == "o começo" && d.note[0].line == "first => - {cv}" && d.end.size() == 1, "formulas of a draft");

    const auto g = core::guessSounds({"- ka", "a ka", "a k", "ka", "sa", "a s", "i", "- i", "a -", "chi", "ch", "あ", "u R",
                                      "ka2", "a k10", "s100", "i0", "y a", "12"});
    check(g.vowels == std::vector<std::string>{"a", "i", "i0", "u"}, "guessed vowels");
    check(g.consonants == std::vector<std::string>{"ch", "k", "s", "y"}, "guessed consonants");

    for (const char* id : {"CV", "VCV", "CVVC", "CVC", "VCCV", "VCV+CVVC"}) {
        core::PhonemizerDraft m;
        m.name = id;
        m.vowels = {"a", "e", "i", "o", "u"};
        m.consonants = {"k", "s", "t", "r"};
        for (const auto& f : core::phonemizerMethod(id).note) m.note.push_back({f, {}});
        for (const auto& f : core::phonemizerMethod(id).end) m.end.push_back({f, {}});
        const auto p = load(core::writePhonemizerDraft(m), id);
        check(!sing(*p, {"ka", "sa", "tra"}, none).empty(), std::string("a method sings: ") + id);
    }
}

int main() {
    check(core::kanaToRomaji("しゃ") == "sha" && core::kanaToRomaji("ツ") == "tsu" && core::kanaToRomaji("じゃ") == "ja" &&
          core::kanaToRomaji("ん") == "n" && core::kanaToRomaji("ka").empty(), "kana to romaji");
    formulas();
    mistakes();
    shipped();
    drafts();
    schedule();
    missingPitch();
}

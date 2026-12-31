// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/tools/BankCheck.hpp"
#include "core/formats/Cp932.hpp"
#include "core/formats/Encoding.hpp"
#include "core/formats/OtoParser.hpp"
#include "core/formats/PrefixMap.hpp"
#include "core/system/TempFiles.hpp"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>

using namespace utau::core;

namespace {

int failures = 0;

void check(bool ok, const std::string& what) {
    if (ok) return;
    std::cerr << "Bank check test failed: " << what << '\n';
    ++failures;
}

std::size_t countOf(const std::vector<BankIssue>& issues, BankProblem p) {
    std::size_t n = 0;
    for (const auto& i : issues) n += i.problem == p;
    return n;
}

std::string bytesOf(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::ostringstream s;
    s << in.rdbuf();
    return s.str();
}

// Saving an oto.ini keeps what the file was: Shift-JIS (classic UTAU reads it so), CRLF, a UTF-8 BOM.
void otoKeepsItsEncoding() {
    namespace fs = std::filesystem;
    const fs::path dir = uniqueTempPath("oto-encoding-", "");
    fs::create_directories(dir);
    const fs::path oto = dir / "oto.ini";
    const std::string sjisA = "\x82\xA0"; // あ in Shift-JIS

    std::ofstream(oto, std::ios::binary) << sjisA << ".wav=- " << sjisA << ",10,20,-30,40,5\r\n";
    auto entries = loadOtoIniFile(oto.string());
    check(entries.size() == 1 && entries[0].alias == "- \xE3\x81\x82", "Shift-JIS read as UTF-8");
    const std::string original = bytesOf(oto);
    check(saveOtoIniFile(oto.string(), entries), "save");
    const std::string saved = bytesOf(oto);
    const fs::path bak = dir / "oto.ini.bak";
    check(bytesOf(bak) == original, "the replaced oto.ini is kept as .bak");
    check(saveOtoIniFile(oto.string(), entries) && bytesOf(bak) == original, "saving the same keeps the older copy");
    check(saved.rfind(sjisA + ".wav=- " + sjisA + ",10.00,", 0) == 0, "saved back in Shift-JIS");
    check(saved.find("\r\n") != std::string::npos && saved.find("\n") == saved.find("\r\n") + 1, "CRLF kept");

    // A character Shift-JIS has no place for: UTF-8, rather than lose it.
    entries[0].alias = "\xC3\xA7"; // ç
    check(saveOtoIniFile(oto.string(), entries), "save with ç");
    check(bytesOf(oto).find("\xC3\xA7") != std::string::npos, "ç kept as UTF-8");

    // UTF-8 with a BOM keeps the BOM; a new file is plain UTF-8 with \n.
    std::ofstream(oto, std::ios::binary | std::ios::trunc) << "\xEF\xBB\xBF" << "a.wav=a,1,2,3,4,5\n";
    check(saveOtoIniFile(oto.string(), loadOtoIniFile(oto.string())), "save with BOM");
    check(bytesOf(oto).rfind("\xEF\xBB\xBF" "a.wav=a,", 0) == 0, "BOM kept");
    const fs::path fresh = dir / "new" ;
    fs::create_directories(fresh);
    check(saveOtoIniFile((fresh / "oto.ini").string(), {OtoEntry{"a.wav", "a", 1, 2, 3, 4, 5}}), "new file");
    check(bytesOf(fresh / "oto.ini") == "a.wav=a,1.00,2.00,3.00,4.00,5.00\n", "a new file is UTF-8 with \\n");

    // An emptied oto.ini is written (empty), so its deleted aliases do not come back.
    check(saveOtoIniFile(oto.string(), {}) && bytesOf(oto).empty() && loadOtoIniFile(oto.string()).empty(), "emptied");
    std::error_code ec;
    fs::remove_all(dir, ec);
}

/// The CP932 of Android, which has no iconv for it, against the one the other systems use.
void cp932WithoutIconv() {
    int characters = 0, decoded = 0, encoded = 0;
    std::string apart; // the first ones, in hexadecimal
    const auto note = [&apart](const std::string& raw, const std::string& ours, const std::string& iconvs) {
        if (apart.size() > 400) return;
        const auto hex = [](const std::string& s) {
            std::string out;
            for (const unsigned char c : s) (out += "0123456789ABCDEF"[c >> 4]) += "0123456789ABCDEF"[c & 15];
            return out;
        };
        apart += " " + hex(raw) + "=" + hex(ours) + "/" + hex(iconvs);
    };
    for (int lead = 0x81; lead <= 0xFC; ++lead) {
        if (lead >= 0xA0 && lead <= 0xDF) continue;
        for (int trail = 0x40; trail <= 0xFC; ++trail) {
            const std::string raw{static_cast<char>(lead), static_cast<char>(trail)};
            std::string ours, back, theirs;
            const bool known = cp932ToUtf8(raw, ours);
            if (!isShiftJisText(raw)) {
                if (known && !(lead >= 0xF0 && lead <= 0xF9)) { // some iconv leave the user's own characters out
                    ++decoded;
                    note(raw, ours, {});
                }
                continue;
            }
            ++characters;
            if (!known || ours != toUtf8(raw)) {
                ++decoded;
                note(raw, ours, toUtf8(raw));
            }
            // A character with two places may go to the other one, never to another character.
            std::string again;
            encoded += !utf8ToCp932(ours, back) || !cp932ToUtf8(back, again) || again != ours;
        }
    }
    check(characters > 7000 && decoded == 0, "CP932 decoded apart from iconv: " + std::to_string(decoded) + " of " + std::to_string(characters) + ":" + apart);
    check(encoded == 0, "CP932 written as another character: " + std::to_string(encoded));
    std::string out = "kept";
    check(cp932ToUtf8("- \x82\xC5\x82\xA1 \xB1", out) && out == "- でぃ ｱ", "CP932 text with half-width katakana");
    check(utf8ToCp932("- でぃ ｱ", out) && out == "- \x82\xC5\x82\xA1 \xB1", "CP932 text written");
    out = "kept";
    check(!cp932ToUtf8("\x82", out) && !cp932ToUtf8("a\x81\x7F", out) && !utf8ToCp932("ç", out) && !utf8ToCp932("🎵", out) && out == "kept",
          "what is not CP932 is refused");
}

} // namespace

int main() {
    otoKeepsItsEncoding();
    cp932WithoutIconv();
    // A tone range with an octave of many digits is no tone, never an overflow.
    check(PrefixMap::noteNameToMidi("C99999999999") == -1 && PrefixMap::noteNameToMidi("C-2147483648") == -1 &&
              PrefixMap::noteNameToMidi("C4") == 60 && PrefixMap::noteNameToMidi("G9") == 127,
          "note names with absurd octaves");
    const auto everyFile = BankFiles{[](const std::string&) { return true; }, [](const std::string&) { return true; },
                                     [](const std::string&) { return 44100; }};

    // A clean bank has no issues.
    {
        OtoEntry a{"a.wav", "a", 0, 0, 0, 60, 40};
        OtoEntry b{"b.wav", "b", 0, 0, 0, 60, 40};
        check(checkBank({a, b}, everyFile).empty(), "a clean bank has issues");
    }

    // A WAV that is not there is an error, and its other checks are skipped.
    {
        OtoEntry a{"gone.wav", "a", 0, 0, 0, 60, 90};
        BankFiles files = everyFile;
        files.wavExists = [](const std::string&) { return false; };
        const auto issues = checkBank({a}, files);
        check(countOf(issues, BankProblem::MissingWav) == 1, "missing WAV not reported");
        check(countOf(issues, BankProblem::OverlapAbovePreutterance) == 0, "checks ran on a missing WAV");
        check(!issues.empty() && issues[0].severity == BankSeverity::Error, "missing WAV is not an error");
    }

    // Overlap longer than the preutterance is a warning on the entry.
    {
        OtoEntry a{"a.wav", "a", 0, 0, 0, 60, 75};
        OtoEntry b{"b.wav", "b", 0, 0, 0, 60, 40};
        const auto issues = checkBank({a, b}, everyFile);
        check(countOf(issues, BankProblem::OverlapAbovePreutterance) == 1, "overlap above preutterance not reported");
        check(!issues.empty() && issues[0].entry == 0, "overlap issue is on the wrong entry");
    }

    // Repeated alias: every entry that has it is listed.
    {
        OtoEntry a{"a.wav", "a", 0, 0, 0, 60, 40};
        OtoEntry b{"b.wav", "a", 0, 0, 0, 60, 40};
        const auto issues = checkBank({a, b}, everyFile);
        std::set<int> owners;
        for (const auto& i : issues) if (i.problem == BankProblem::DuplicateAlias) owners.insert(i.entry);
        check(owners == std::set<int>({0, 1}), "duplicate alias not listed on both entries");
    }

    // Missing .frq is information, and a sample rate other than 44.1 kHz is converted.
    {
        OtoEntry a{"a.wav", "a", 0, 0, 0, 60, 40};
        BankFiles files = everyFile;
        files.frqExists = [](const std::string&) { return false; };
        files.sampleRate = [](const std::string&) { return 22050; };
        const auto issues = checkBank({a}, files);
        check(countOf(issues, BankProblem::MissingFrq) == 1, "missing .frq not reported");
        check(countOf(issues, BankProblem::SampleRate) == 1, "sample rate not reported");
        for (const auto& i : issues) check(i.severity == BankSeverity::Info, "frq or rate is not information");
    }

    // The sample rate comes from the WAV header: a 22.05 kHz header made by hand.
    {
        const std::string path = (std::filesystem::temp_directory_path() / "utau_bank_rate_test.wav").string();
        std::ofstream f(path, std::ios::binary);
        const unsigned char header[] = {'R','I','F','F', 36,0,0,0, 'W','A','V','E', 'f','m','t',' ', 16,0,0,0,
                                        1,0, 1,0, 0x22,0x56,0,0, 0x44,0xAC,0,0, 2,0, 16,0, 'd','a','t','a', 0,0,0,0};
        f.write(reinterpret_cast<const char*>(header), sizeof header);
        f.close();
        check(wavSampleRateFromHeader(path) == 22050, "sample rate not read from the header");
        std::remove(path.c_str());
        check(wavSampleRateFromHeader(path) == 0, "a missing file has a sample rate");
    }

    if (failures == 0) std::cout << "Bank check tests passed\n";
    return failures == 0 ? 0 : 1;
}

// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// Version tags and their order, as the updater uses them to pick releases and changelogs.
#include "update/Version.hpp"

#include <cstdlib>
#include <iostream>

using namespace utau::update;

namespace {

void check(bool pass, const char* label) {
    if (pass) return;
    std::cerr << "Update test failed: " << label << '\n';
    std::exit(1);
}

int cmp(const char* a, const char* b) {
    return compareVersions(parseVersion(QString::fromLatin1(a)), parseVersion(QString::fromLatin1(b)));
}

} // namespace

int main() {
    check(parseVersion(QStringLiteral("v0.1.0-beta.1")).valid, "parses a tag with v and a pre-release");
    check(parseVersion(QStringLiteral("0.2.0")).valid, "parses a plain version");
    check(!parseVersion(QStringLiteral("latest")).valid, "rejects a name that is not a version");
    check(!parseVersion(QStringLiteral("1.2")).valid, "rejects a version without patch");

    check(cmp("0.1.0", "0.1.0-beta.1") > 0, "a final release is newer than its pre-release");
    check(cmp("0.1.0-beta.1", "0.1.0") < 0, "a pre-release is older than the final release");
    check(cmp("0.1.0-beta.2", "0.1.0-beta.10") < 0, "numeric pre-release identifiers compare as numbers");
    check(cmp("0.2.0", "0.10.0") < 0, "minor versions compare as numbers");
    check(cmp("1.0.0", "v1.0.0") == 0, "the v prefix is ignored");
    check(cmp("0.1.0-alpha", "0.1.0-beta") < 0, "alpha sorts before beta");
    check(cmp("0.1.0-beta", "0.1.0-beta.1") < 0, "a shorter pre-release sorts first");
    check(cmp("0.1.0-rc.1", "0.1.0-beta.9") > 0, "rc sorts after beta");
    check(cmp("0.1.0-1", "0.1.0-alpha") < 0, "numeric identifiers sort before text ones");
    return 0;
}

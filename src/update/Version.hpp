// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// Version numbers of release tags ("v0.2.0", "0.2.0-beta.3") and their ordering.
#pragma once

#include <QRegularExpression>
#include <QString>
#include <QStringList>

namespace utau::update {

struct Version {
    int major = 0;
    int minor = 0;
    int patch = 0;
    QStringList prerelease; // "beta.3" -> {"beta", "3"}; empty for a final release
    bool valid = false;
};

inline Version parseVersion(const QString& text) {
    static const QRegularExpression pattern(QStringLiteral(
        R"(^v?(\d+)\.(\d+)\.(\d+)(?:-([0-9A-Za-z.-]+))?(?:\+[0-9A-Za-z.-]+)?$)"));
    Version v;
    const QRegularExpressionMatch m = pattern.match(text.trimmed());
    if (!m.hasMatch()) return v;
    v.major = m.captured(1).toInt();
    v.minor = m.captured(2).toInt();
    v.patch = m.captured(3).toInt();
    if (m.hasCaptured(4)) v.prerelease = m.captured(4).split(QLatin1Char('.'));
    v.valid = true;
    return v;
}

namespace detail {
inline bool isNumber(const QString& s) {
    if (s.isEmpty()) return false;
    for (const QChar c : s) {
        if (c < QLatin1Char('0') || c > QLatin1Char('9')) return false;
    }
    return true;
}
} // namespace detail

/// Semantic-version order: a final release is newer than its own pre-releases,
/// and numeric pre-release identifiers compare as numbers ("beta.10" > "beta.2").
/// Returns <0, 0 or >0 like a comparison.
inline int compareVersions(const Version& a, const Version& b) {
    if (a.major != b.major) return a.major < b.major ? -1 : 1;
    if (a.minor != b.minor) return a.minor < b.minor ? -1 : 1;
    if (a.patch != b.patch) return a.patch < b.patch ? -1 : 1;
    if (a.prerelease.isEmpty() || b.prerelease.isEmpty()) {
        if (a.prerelease.isEmpty() == b.prerelease.isEmpty()) return 0;
        return a.prerelease.isEmpty() ? 1 : -1;
    }
    const int common = qMin(a.prerelease.size(), b.prerelease.size());
    for (int i = 0; i < common; ++i) {
        const QString& x = a.prerelease[i];
        const QString& y = b.prerelease[i];
        const bool xNum = detail::isNumber(x);
        const bool yNum = detail::isNumber(y);
        if (xNum && yNum) {
            const qlonglong xv = x.toLongLong();
            const qlonglong yv = y.toLongLong();
            if (xv != yv) return xv < yv ? -1 : 1;
        } else if (xNum != yNum) {
            return xNum ? -1 : 1; // numeric identifiers sort before text ones
        } else if (x != y) {
            return x < y ? -1 : 1;
        }
    }
    if (a.prerelease.size() != b.prerelease.size()) {
        return a.prerelease.size() < b.prerelease.size() ? -1 : 1;
    }
    return 0;
}

} // namespace utau::update

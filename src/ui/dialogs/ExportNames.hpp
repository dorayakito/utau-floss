// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QRegularExpression>
#include <QSet>
#include <QString>
#include <QStringList>

namespace utau::ui {

/// `name` as a file name on any system: no folders, no characters Windows refuses, never empty.
inline QString safeFileName(QString name) {
    static const QRegularExpression forbidden(QStringLiteral("[\\x00-\\x1f/\\\\:*?\"<>|]"));
    name.replace(forbidden, QStringLiteral("_"));
    name = name.left(120).trimmed();
    while (name.startsWith(QLatin1Char('.'))) name.remove(0, 1); // ".." and hidden files
    while (name.endsWith(QLatin1Char('.')) || name.endsWith(QLatin1Char(' '))) name.chop(1);
    static const QRegularExpression reserved(QStringLiteral("^(con|prn|aux|nul|com[1-9]|lpt[1-9])(\\..*)?$"),
                                             QRegularExpression::CaseInsensitiveOption);
    if (reserved.match(name).hasMatch()) name.prepend(QLatin1Char('_'));
    return name.isEmpty() ? QStringLiteral("_") : name;
}

/// The file of each layer of a stem export. {projeto} and {camada} in `pattern` are filled in; names
/// that repeat (ignoring case) are numbered, so no stem overwrites another.
inline QStringList stemFileNames(const QString& pattern, const QString& project, const QStringList& layers,
                                 const QString& extension) {
    QStringList names;
    QSet<QString> used;
    for (const QString& layer : layers) {
        QString base = pattern;
        base.replace(QStringLiteral("{projeto}"), project).replace(QStringLiteral("{camada}"), layer);
        base = safeFileName(base);
        QString name = base;
        for (int n = 2; used.contains(name.toLower()); ++n) name = QStringLiteral("%1 (%2)").arg(base).arg(n);
        used.insert(name.toLower());
        names << name + extension;
    }
    return names;
}

} // namespace utau::ui

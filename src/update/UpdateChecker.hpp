// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// Looks for newer releases of UTAU FLOSS on GitHub and installs them.
#pragma once

#include "update/Version.hpp"

#include <QDateTime>
#include <QObject>
#include <QVector>

class QNetworkAccessManager;

namespace utau::update {

/// Stable: the newest release that is not a pre-release.
/// Experimental: the newest release of any kind (pre-releases included).
enum class Channel { Stable, Experimental };

struct Release {
    QString tag;           // "v0.1.0-beta.1"
    Version version;
    QString title;         // the release name
    QString notes;         // release notes, Markdown
    bool prerelease = false;
    QDateTime published;
    QString pageUrl;       // the release page on GitHub
    QString installerUrl;  // the package for this computer, empty if there is none
    QString installerName;
    QString checksumsUrl;  // SHA256SUMS.txt of the release, empty if it has none
};

class UpdateChecker : public QObject {
    Q_OBJECT

public:
    explicit UpdateChecker(QObject* parent = nullptr);

    /// The version this program was built as.
    static QString currentVersion();

    /// Asks GitHub for the releases of `channel`. Emits `checked` with the newest one and
    /// with every release newer than the installed version (newest first).
    void check(Channel channel);

    /// Downloads the package of `release`, checks it against SHA256SUMS.txt and installs it:
    /// Windows runs the installer, macOS opens the disk image, an AppImage is started from
    /// its new copy. Other Linux packages have no installer here: the release page opens.
    void install(const Release& release);

signals:
    void checked(bool found, Release latest, QVector<Release> newer);
    void checkFailed(QString message);
    void downloadProgress(qint64 received, qint64 total);
    void installFailed(QString message);
    void installStatus(QString message);

private:
    void downloadPackage(const Release& release, const QString& expectedSha256);

    QNetworkAccessManager* m_net = nullptr;
};

} // namespace utau::update

// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "update/UpdateChecker.hpp"

#include "UtauVersion.hpp"
#include "ui/app/Translator.hpp"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QStandardPaths>
#include <QSysInfo>
#include <QUrl>

#include <algorithm>
#include <memory>

namespace utau::update {

using utau::ui::T;

namespace {

// Public repository. The User-Agent is generic: nothing about the user is sent.
const char* const kReleasesApi = "https://api.github.com/repos/dorayakito/utau-floss/releases?per_page=30";
const char* const kUserAgent = "UTAU-FLOSS-updater";
const char* const kChecksumsName = "SHA256SUMS.txt";

QNetworkRequest makeRequest(const QUrl& url, bool json) {
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::UserAgentHeader, QString::fromLatin1(kUserAgent));
    if (json) req.setRawHeader("Accept", "application/vnd.github+json");
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setTransferTimeout(60000);
    return req;
}

/// The end of the package name this computer uses, as CI names them. Empty when the
/// program cannot install itself here (a Linux package installed by the system).
QString packageSuffix() {
#if defined(Q_OS_WIN)
    return QStringLiteral("windows-x64-setup.exe");
#elif defined(Q_OS_MACOS)
    return QSysInfo::currentCpuArchitecture() == QLatin1String("arm64")
        ? QStringLiteral("macos-arm64.dmg")
        : QStringLiteral("macos-x86_64.dmg");
#else
    if (!qEnvironmentVariableIsSet("APPIMAGE")) return {};
    const QString arch = QSysInfo::currentCpuArchitecture();
    if (arch == QLatin1String("x86_64")) return QStringLiteral("linux-x86_64.AppImage");
    if (arch == QLatin1String("arm64") || arch == QLatin1String("aarch64")) {
        return QStringLiteral("linux-aarch64.AppImage");
    }
    return {};
#endif
}

Release parseRelease(const QJsonObject& o) {
    Release r;
    r.tag = o.value(QLatin1String("tag_name")).toString();
    r.version = parseVersion(r.tag);
    r.title = o.value(QLatin1String("name")).toString();
    r.notes = o.value(QLatin1String("body")).toString();
    r.prerelease = o.value(QLatin1String("prerelease")).toBool();
    r.published = QDateTime::fromString(o.value(QLatin1String("published_at")).toString(), Qt::ISODate);
    r.pageUrl = o.value(QLatin1String("html_url")).toString();

    const QString suffix = packageSuffix();
    for (const QJsonValue& value : o.value(QLatin1String("assets")).toArray()) {
        const QJsonObject asset = value.toObject();
        const QString name = asset.value(QLatin1String("name")).toString();
        const QString url = asset.value(QLatin1String("browser_download_url")).toString();
        if (name == QLatin1String(kChecksumsName)) {
            r.checksumsUrl = url;
        } else if (!suffix.isEmpty() && name.startsWith(QLatin1String("utau-floss-")) && name.endsWith(suffix)) {
            r.installerUrl = url;
            r.installerName = name;
        }
    }
    return r;
}

/// The SHA-256 for `fileName` in a `sha256sum` style listing ("<hex>  <name>" per line).
QString expectedChecksum(const QByteArray& listing, const QString& fileName) {
    const QStringList lines = QString::fromUtf8(listing).split(QLatin1Char('\n'));
    for (const QString& line : lines) {
        const QStringList parts = line.simplified().split(QLatin1Char(' '));
        if (parts.size() < 2) continue;
        QString name = parts.last();
        if (name.startsWith(QLatin1Char('*'))) name.remove(0, 1);
        if (name == fileName) return parts.first().toLower();
    }
    return {};
}

QString sha256Of(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(&file);
    return QString::fromLatin1(hash.result().toHex());
}

} // namespace

UpdateChecker::UpdateChecker(QObject* parent)
    : QObject(parent), m_net(new QNetworkAccessManager(this)) {}

QString UpdateChecker::currentVersion() {
    return QStringLiteral(UTAU_VERSION);
}

void UpdateChecker::check(Channel channel) {
    QNetworkReply* reply = m_net->get(makeRequest(QUrl(QString::fromLatin1(kReleasesApi)), true));
    connect(reply, &QNetworkReply::finished, this, [this, reply, channel]() {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            emit checkFailed(reply->errorString());
            return;
        }
        const QJsonDocument doc = QJsonDocument::fromJson(reply->readAll());
        if (!doc.isArray()) {
            emit checkFailed(T("GitHub gave an unexpected answer."));
            return;
        }

        QVector<Release> candidates;
        for (const QJsonValue& value : doc.array()) {
            const QJsonObject o = value.toObject();
            if (o.value(QLatin1String("draft")).toBool()) continue;
            Release r = parseRelease(o);
            if (!r.version.valid) continue;
            if (channel == Channel::Stable && r.prerelease) continue;
            candidates.push_back(std::move(r));
        }
        std::stable_sort(candidates.begin(), candidates.end(), [](const Release& a, const Release& b) {
            return compareVersions(a.version, b.version) > 0;
        });

        const Version current = parseVersion(currentVersion());
        QVector<Release> newer;
        for (const Release& r : candidates) {
            if (compareVersions(r.version, current) > 0) newer.push_back(r);
        }
        const bool found = !candidates.isEmpty();
        emit checked(found, found ? candidates.first() : Release{}, newer);
    });
}

void UpdateChecker::install(const Release& release) {
    if (release.installerUrl.isEmpty() || release.checksumsUrl.isEmpty()) {
        // Nothing to install here: send the user to the release page.
        QDesktopServices::openUrl(QUrl(release.pageUrl));
        return;
    }
    emit installStatus(T("Checking the release..."));
    QNetworkReply* reply = m_net->get(makeRequest(QUrl(release.checksumsUrl), false));
    connect(reply, &QNetworkReply::finished, this, [this, reply, release]() {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            emit installFailed(T("Could not read the checksums: %1").arg(reply->errorString()));
            return;
        }
        const QString expected = expectedChecksum(reply->readAll(), release.installerName);
        if (expected.isEmpty()) {
            emit installFailed(T("This release does not publish a checksum for its package. Nothing was installed."));
            return;
        }
        downloadPackage(release, expected);
    });
}

void UpdateChecker::downloadPackage(const Release& release, const QString& expectedSha256) {
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::TempLocation)
        + QStringLiteral("/utau-floss-update");
    QDir().mkpath(dir);
    const QString path = dir + QLatin1Char('/') + release.installerName;

    auto file = std::make_shared<QFile>(path);
    if (!file->open(QIODevice::WriteOnly)) {
        emit installFailed(T("Could not write the download to %1.").arg(path));
        return;
    }
    emit installStatus(T("Downloading %1...").arg(release.installerName));
    QNetworkReply* reply = m_net->get(makeRequest(QUrl(release.installerUrl), false));
    connect(reply, &QNetworkReply::readyRead, this, [reply, file]() { file->write(reply->readAll()); });
    connect(reply, &QNetworkReply::downloadProgress, this, [this](qint64 received, qint64 total) {
        emit downloadProgress(received, total);
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, file, path, release, expectedSha256]() {
        reply->deleteLater();
        file->write(reply->readAll());
        file->close();
        if (reply->error() != QNetworkReply::NoError) {
            QFile::remove(path);
            emit installFailed(T("The download failed: %1").arg(reply->errorString()));
            return;
        }
        if (sha256Of(path) != expectedSha256) {
            QFile::remove(path);
            emit installFailed(T("The downloaded file does not match its published checksum. Nothing was installed."));
            return;
        }

#if defined(Q_OS_WIN)
        // The installer shows its own window. The program closes so the files can be replaced.
        emit installStatus(T("Starting the installer..."));
        QProcess::startDetached(path, {});
        QCoreApplication::quit();
#elif defined(Q_OS_MACOS)
        // Mounts the disk image: the user drags the app to Applications.
        emit installStatus(T("Drag UTAU FLOSS to Applications to finish the update."));
        QDesktopServices::openUrl(QUrl::fromLocalFile(path));
#else
        // AppImage: the new file goes next to the running one and is started; this one closes.
        const QString running = qEnvironmentVariable("APPIMAGE");
        const QString next = QFileInfo(running).absolutePath() + QLatin1Char('/') + release.installerName;
        QFile::remove(next);
        if (!QFile::copy(path, next)) {
            emit installFailed(T("Could not copy the new version next to %1.").arg(running));
            return;
        }
        QFile::setPermissions(next, QFileDevice::ReadOwner | QFileDevice::WriteOwner
            | QFileDevice::ExeOwner | QFileDevice::ReadGroup | QFileDevice::ExeGroup
            | QFileDevice::ReadOther | QFileDevice::ExeOther);
        QProcess::startDetached(next, {});
        QCoreApplication::quit();
#endif
    });
}

} // namespace utau::update

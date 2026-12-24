// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/app/FeatureManager.hpp"
#include "ui/app/Translator.hpp"
#include "core/formats/Archive.hpp"
#include "core/system/Process.hpp"
#include "core/system/UtauPlugin.hpp"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QSysInfo>
#include <QThread>

namespace utau::ui {
namespace {

QString dataRoot() {
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
}

/// A program the user installed: on PATH, or in the usual folders of uv, cargo and Homebrew.
QString findTool(const QString& name) {
    QStringList dirs = QString::fromLocal8Bit(qgetenv("PATH")).split(QDir::listSeparator(), Qt::SkipEmptyParts);
    dirs << QDir::homePath() + "/.local/bin" << QDir::homePath() + "/.cargo/bin" << "/opt/homebrew/bin" << "/usr/local/bin";
    for (const QString& dir : dirs) {
        const QFileInfo info(dir + "/" + name);
        if (info.isFile() && info.isExecutable()) return info.filePath();
    }
    return {};
}

/// The platform name the catalog uses for "setup" commands and "hide".
QString platformOs() {
#if defined(Q_OS_MACOS)
    return QStringLiteral("macos");
#elif defined(Q_OS_WIN)
    return QStringLiteral("windows");
#else
    return QStringLiteral("linux");
#endif
}

/// A copy of the program the computer already has (the catalog's "detect" name), empty when none.
QString systemPath(const FeatureInfo& f) {
    if (f.detect.isEmpty()) return {};
    if (f.detect == "wine") return QString::fromStdString(core::findWine());
#ifdef Q_OS_WIN
    return findTool(f.detect + ".exe");
#else
    return findTool(f.detect);
#endif
}

/// Installs the toolkit from its unpacked folder with uv. Empty when it worked, else the reason.
std::string installToolkitWithUv(const QString& folder) {
    const QString uv = findTool("uv");
    if (uv.isEmpty()) return "uv is not installed. Install it from https://docs.astral.sh/uv/ and try again.";
    QProcess p;
    p.setProcessChannelMode(QProcess::MergedChannels);
    p.start(uv, {"tool", "install", "--force", "--python", "3.12", folder});
    if (!p.waitForStarted(10000)) return "uv could not be started.";
    if (!p.waitForFinished(-1) || p.exitCode() != 0) {
        return "uv could not install the toolkit: " + p.readAll().right(600).toStdString();
    }
    return {};
}

/// Catalog key of this machine's download: "aarch64", "x86_64"... on Linux, "macos-aarch64"... on macOS,
/// "windows-x86_64"... on Windows (a Linux library would not load there).
QString platformKey() {
    QString a = QSysInfo::currentCpuArchitecture();
    if (a == "arm64") a = QStringLiteral("aarch64");
#if defined(Q_OS_MACOS)
    a.prepend("macos-");
#elif defined(Q_OS_WIN)
    a.prepend("windows-");
#endif
    return a;
}

const char* kManifest = ".utau-rt-feature.json";

} // namespace

FeatureManager::FeatureManager(QObject* parent) : QObject(parent), m_net(new QNetworkAccessManager(this)) {
    loadCatalog();
}

void FeatureManager::rescanPlugins() {
    // The same folders as the Plugins menu.
    const std::vector<std::string> dirs = {(QCoreApplication::applicationDirPath() + "/plugins").toStdString(),
                                           (dataRoot() + "/plugins").toStdString()};
    const auto plugins = core::discoverUtauPlugins(dirs);
    m_foundPlugins.clear();
    for (const FeatureInfo& f : m_features) {
        if (!f.byHand() || f.match.isEmpty()) continue;
        std::vector<std::string> tokens;
        for (const QString& m : f.match) tokens.push_back(m.toStdString());
        for (const auto& plugin : plugins) {
            if (core::utauPluginMatches(plugin, tokens)) {
                m_foundPlugins.insert(f.id);
                break;
            }
        }
    }
}

FeatureManager::~FeatureManager() {
    cancel();
}

void FeatureManager::loadCatalog() {
    // The features, then the resamplers and wavtools of their own window.
    for (const char* file : {":/features/catalog.json", ":/features/resamplers.json"}) loadCatalog(file);
}

void FeatureManager::loadCatalog(const QString& file) {
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly)) return;
    const QJsonArray list = QJsonDocument::fromJson(f.readAll()).object().value("features").toArray();
    for (const QJsonValue& v : list) {
        const QJsonObject o = v.toObject();
        bool hidden = false; // e.g. Wine is not needed on Windows
        for (const QJsonValue& h : o.value("hide").toArray()) hidden = hidden || h.toString() == platformOs();
        if (hidden) continue;
        FeatureInfo info;
        info.id = o.value("id").toString();
        info.kind = o.value("kind").toString();
        info.name = o.value("name").toString();
        info.version = o.value("version").toString();
        info.description = o.value("description").toString();
        info.author = o.value("author").toString();
        info.license = o.value("license").toString();
        info.homepage = o.value("homepage").toString();
        info.requirement = o.value("requirement").toString();
        info.page = o.value("page").toString();
        for (const QJsonValue& m : o.value("match").toArray()) info.match << m.toString();
        info.library = o.value("library").toString();
        info.detect = o.value("detect").toString();
        info.included = o.value("included").toBool();
        info.setup = o.value("setup").toObject().value(platformOs()).toString();
        for (const QJsonValue& r : o.value("requires").toArray()) info.dependencies << r.toString();
        const QJsonObject downloads = o.value("downloads").toObject();
        QJsonObject d = downloads.value(platformKey()).toObject();
        if (d.isEmpty()) d = downloads.value("any").toObject();
        info.url = d.value("url").toString();
        info.sha256 = d.value("sha256").toString().toLower();
        info.size = static_cast<qint64>(d.value("size").toDouble());
        info.strip = d.value("strip").toInt();
        info.file = QFileInfo(d.value("file").toString()).fileName(); // a bare name: nothing outside the folder
        if (d.contains("library")) info.library = d.value("library").toString(); // named differently per system
        // Only https sources with a pinned hash are ever downloaded.
        if (!info.url.startsWith("https://") || info.sha256.size() != 64) info.url.clear();
        if (!info.id.isEmpty() && !info.id.contains('/') && !info.id.contains("..")) m_features << info;
    }
}

const FeatureInfo* FeatureManager::find(const QString& id) const {
    for (const auto& f : m_features) {
        if (f.id == id) return &f;
    }
    return nullptr;
}

QString FeatureManager::installDir(const QString& id) const {
    const FeatureInfo* f = find(id);
    if (f && f->kind == "utau-plugin") return dataRoot() + "/plugins/" + id; // found by the Plugins menu
    return dataRoot() + "/features/" + id;
}

qint64 FeatureManager::diskUsage(const QString& id) const {
    if (!isManaged(id)) return 0;
    qint64 total = 0;
    QDirIterator it(installDir(id), QDir::Files | QDir::Hidden | QDir::System | QDir::NoSymLinks, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        total += it.fileInfo().size();
    }
    return total;
}

bool FeatureManager::isManaged(const QString& id) const {
    const FeatureInfo* f = find(id);
    if (!f || f->kind == "builtin") return false;
    if (!QFile::exists(installDir(id) + "/" + kManifest)) return false;
    // A runtime library built for another system does not count as installed.
    return f->library.isEmpty() || QFile::exists(installDir(id) + "/" + f->library);
}

QString FeatureManager::executablePath(const QString& id) const {
    const FeatureInfo* f = find(id);
    if (!f) return {};
    if (isManaged(id) && !f->library.isEmpty()) return installDir(id) + "/" + f->library;
    return systemPath(*f);
}

bool FeatureManager::isInstalled(const QString& id) const {
    const FeatureInfo* f = find(id);
    if (!f) return false;
    if (f->kind == "builtin") return QSettings("utau-rt", "utau-rt").value("features/" + id + "/enabled", false).toBool();
    if (f->byHand()) return m_foundPlugins.contains(id); // unzipped by the user into a plugins folder
    return isManaged(id) || !systemPath(*f).isEmpty(); // installed here, or a copy the computer already has
}

bool FeatureManager::isAvailable(const QString& id) const {
    const FeatureInfo* f = find(id);
    if (!f) return false;
    if (f->kind == "builtin") return true;
    if (f->url.isEmpty() && f->setup.isEmpty() && f->page.isEmpty()) return false; // nothing to download or to run here
    for (const QString& dep : f->dependencies) {
        if (!isAvailable(dep)) return false;
    }
    return true;
}

QStringList FeatureManager::installPlan(const QString& id) const {
    QStringList plan;
    const FeatureInfo* f = find(id);
    if (!f) return plan;
    for (const QString& dep : f->dependencies) {
        if (isInstalled(dep)) continue;
        for (const QString& sub : installPlan(dep)) {
            if (!plan.contains(sub)) plan << sub;
        }
    }
    if (!isInstalled(id)) plan << id;
    return plan;
}

void FeatureManager::setEnabled(const QString& id, bool on) {
    QSettings("utau-rt", "utau-rt").setValue("features/" + id + "/enabled", on);
    emit changed();
}

void FeatureManager::install(const QString& id) {
    if (isBusy()) return;
    const FeatureInfo* f = find(id);
    if (!f) return;
    if (f->kind == "builtin") {
        setEnabled(id, true);
        emit finished(id, true, QString());
        return;
    }
    m_target = id;
    m_queue = installPlan(id);
    startNext();
}

void FeatureManager::cancel() {
    m_queue.clear();
    if (m_reply) {
        QNetworkReply* r = m_reply;
        m_reply = nullptr;
        r->abort();
        r->deleteLater();
    }
    if (m_file) {
        m_file->remove();
        m_file.reset();
    }
}

void FeatureManager::startNext() {
    if (m_queue.isEmpty()) {
        const QString target = m_target;
        m_target.clear();
        emit changed();
        emit finished(target, true, QString());
        return;
    }
    m_current = m_queue.takeFirst();
    const FeatureInfo* f = find(m_current);
    if (!f || f->url.isEmpty()) {
        fail(T("No download for this computer."));
        return;
    }
    QDir().mkpath(dataRoot() + "/features/.downloads");
    m_file = std::make_unique<QFile>(dataRoot() + "/features/.downloads/" + m_current + ".part");
    if (!m_file->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        fail(T("Cannot write the download."));
        return;
    }
    m_received = 0;

    QNetworkRequest req{QUrl(f->url)};
    req.setHeader(QNetworkRequest::UserAgentHeader, "UTAU-RT");
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setTransferTimeout(60000);
    m_reply = m_net->get(req);
    emit stateChanged(m_target, T("Downloading %1...").arg(f->name));

    const qint64 limit = f->size > 0 ? f->size + f->size / 10 + (1 << 20) : (qint64(1) << 31);
    connect(m_reply, &QNetworkReply::readyRead, this, [this, limit]() {
        if (!m_reply || !m_file) return;
        const QByteArray chunk = m_reply->readAll();
        m_received += chunk.size();
        if (m_received > limit) { // more than the catalog announced: stop rather than fill the disk
            fail(T("The download is larger than expected."));
            return;
        }
        m_file->write(chunk);
    });
    connect(m_reply, &QNetworkReply::downloadProgress, this, [this](qint64 got, qint64 total) {
        const FeatureInfo* cur = find(m_current);
        emit progress(m_target, got, total > 0 ? total : (cur ? cur->size : 0));
    });
    connect(m_reply, &QNetworkReply::finished, this, &FeatureManager::onDownloadFinished);
}

void FeatureManager::onDownloadFinished() {
    QNetworkReply* reply = m_reply;
    if (!reply) return; // cancelled
    m_reply = nullptr;
    reply->deleteLater();
    if (!m_file) return;
    if (reply->error() != QNetworkReply::NoError) {
        fail(T("Download failed: %1").arg(reply->errorString()));
        return;
    }
    m_file->write(reply->readAll());
    m_file->close();
    const FeatureInfo* f = find(m_current);
    QFile check(m_file->fileName());
    QCryptographicHash fileHash(QCryptographicHash::Sha256);
    if (check.open(QIODevice::ReadOnly)) fileHash.addData(&check);
    const QString fileDigest = QString::fromLatin1(fileHash.result().toHex());
    if (!f || fileDigest != f->sha256) {
        fail(T("The download does not match the expected checksum, so it was discarded."));
        return;
    }
    const QString archive = m_file->fileName();
    m_file.reset();
    unpack(*f, archive);
}

void FeatureManager::unpack(const FeatureInfo& f, const QString& archive) {
    emit stateChanged(m_target, T("Installing %1...").arg(f.name));
    const QString dest = installDir(f.id);
    const QString staging = dest + ".partial";
    QDir(staging).removeRecursively();
    QDir().mkpath(staging);
    const FeatureInfo info = f;
    auto error = std::make_shared<std::string>();
    auto ok = std::make_shared<bool>(false);
    QThread* worker = QThread::create([archive, staging, info, error, ok]() {
        if (!info.file.isEmpty()) {
            // a single file, such as a model: kept as it came
            *ok = QFile::copy(archive, staging + "/" + info.file);
            if (!*ok) *error = "the download could not be copied.";
        } else if (archive.endsWith(".tar.xz")) {
            // the built-in reader has no xz: the system tar does it (macOS and Linux both have one)
            const int code = core::runProcess({"tar", "-xJf", archive.toStdString(), "-C", staging.toStdString(),
                                               "--strip-components=" + std::to_string(info.strip)});
            *ok = code == 0;
            if (!*ok) *error = "tar could not unpack the download.";
        } else {
            *ok = core::extractArchive(archive.toStdString(), staging.toStdString(), *error, info.strip);
        }
        // a program downloaded as a bare file has no permission to run yet
        if (*ok && !info.library.isEmpty()) {
            QFile program(staging + "/" + info.library);
            if (program.exists()) {
                program.setPermissions(program.permissions() | QFileDevice::ExeOwner | QFileDevice::ExeGroup |
                                       QFileDevice::ExeOther);
            }
        }
        // a toolkit is a Python program: uv installs it into its own environment, from the unpacked folder
        if (*ok && info.kind == "toolkit") {
            const std::string why = installToolkitWithUv(staging);
            if (!why.empty()) { *ok = false; *error = why; }
        }
    });
    QPointer<FeatureManager> self(this);
    connect(worker, &QThread::finished, this, [self, worker, archive, staging, dest, info, error, ok]() {
        worker->deleteLater();
        QFile::remove(archive);
        if (!self) return;
        if (!*ok) {
            QDir(staging).removeRecursively();
            self->fail(T("Could not install: %1").arg(QString::fromStdString(*error)));
            return;
        }
        QSaveFile manifest(staging + "/" + kManifest);
        if (manifest.open(QIODevice::WriteOnly)) {
            QJsonObject o{{"id", info.id}, {"version", info.version}, {"sha256", info.sha256}, {"source", info.url}};
            manifest.write(QJsonDocument(o).toJson());
            manifest.commit();
        }
        QDir(dest).removeRecursively();
        if (!QDir().rename(staging, dest)) {
            QDir(staging).removeRecursively();
            self->fail(T("Could not finish the installation."));
            return;
        }
        self->startNext();
    });
    worker->start();
}

void FeatureManager::fail(const QString& message) {
    const QString target = m_target;
    m_queue.clear();
    if (m_reply) {
        QNetworkReply* r = m_reply;
        m_reply = nullptr;
        r->abort();
        r->deleteLater();
    }
    if (m_file) {
        m_file->remove();
        m_file.reset();
    }
    m_target.clear();
    emit changed();
    emit finished(target, false, message);
}

bool FeatureManager::uninstall(const QString& id, QString& error) {
    const FeatureInfo* f = find(id);
    if (!f) return false;
    if (f->kind == "builtin") {
        setEnabled(id, false);
        return true;
    }
    // Keep libraries that another installed feature still needs.
    for (const auto& other : m_features) {
        if (other.id != id && other.dependencies.contains(id) && isInstalled(other.id)) {
            error = T("%1 is still needed by %2.").arg(f->name, other.name);
            return false;
        }
    }
    const QString dir = installDir(id);
    if (!QFile::exists(dir + "/" + kManifest)) {
        error = T("Not installed by UTAU FLOSS.");
        return false;
    }
    if (!QDir(dir).removeRecursively()) {
        error = T("Could not remove %1.").arg(dir);
        return false;
    }
    emit changed();
    return true;
}

} // namespace utau::ui

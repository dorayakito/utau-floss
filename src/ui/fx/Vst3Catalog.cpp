// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/fx/Vst3Catalog.hpp"
#include "ui/app/Translator.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>
#include <QThread>
#include <QTimer>

#include <algorithm>

namespace utau::ui {

namespace {

constexpr int kScanTimeoutMs = 30000;

QString cachePath() {
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    return dir + "/vst3-plugins.json";
}

} // namespace

Vst3Catalog& Vst3Catalog::instance() {
    static auto* catalog = new Vst3Catalog();
    return *catalog;
}

Vst3Catalog::Vst3Catalog() { load(); }

void Vst3Catalog::setFolders(const QStringList& folders, bool system) {
    m_folders = folders;
    m_system = system;
}

QStringList Vst3Catalog::folders() const {
    QStringList out = m_folders;
    if (m_system) {
        for (const auto& f : audio::vst3::defaultFolders()) out << QString::fromStdString(f);
    }
    out.removeDuplicates();
    return out;
}

qint64 Vst3Catalog::stampOf(const QString& bundle) {
    // A bundle is a folder: its binary changes on an update, the folder's own time often does not.
    QFileInfo info(bundle);
    qint64 stamp = info.lastModified().toMSecsSinceEpoch();
    const QString contents = bundle + "/Contents";
    if (QFileInfo(contents).isDir()) {
        QDirIterator it(contents, QDir::Files, QDirIterator::Subdirectories);
        int seen = 0;
        while (it.hasNext() && seen++ < 64) {
            it.next();
            stamp = std::max(stamp, it.fileInfo().lastModified().toMSecsSinceEpoch());
        }
    }
    return stamp;
}

void Vst3Catalog::refresh(bool force) {
    if (scanning()) return;
    std::vector<std::string> dirs;
    for (const QString& f : folders()) dirs.push_back(f.toStdString());
    QStringList bundles;
    for (const auto& b : audio::vst3::findBundles(dirs)) bundles << QString::fromStdString(b);

    bool removed = false;
    for (auto it = m_entries.begin(); it != m_entries.end();) {
        if (!bundles.contains(it.key())) {
            it = m_entries.erase(it);
            removed = true;
        } else {
            ++it;
        }
    }
    m_queue.clear();
    for (const QString& b : bundles) {
        const auto it = m_entries.constFind(b);
        if (force || it == m_entries.constEnd() || it->stamp != stampOf(b)) m_queue << b;
    }
    m_total = static_cast<int>(m_queue.size());
    m_done = 0;
    if (removed) {
        save();
        emit changed();
    }
    if (m_queue.isEmpty()) {
        emit progress(0, 0, {});
        return;
    }
    // A few at once: opening a bundle mostly waits for the disk and the plugin's own start-up.
    const int parallel = std::clamp(QThread::idealThreadCount() / 2, 1, 4);
    for (int i = 0; i < parallel; ++i) startNext();
}

void Vst3Catalog::startNext() {
    if (m_queue.isEmpty()) return;
    const QString bundle = m_queue.takeFirst();
    m_running.insert(bundle);
    emit progress(m_done, m_total, QFileInfo(bundle).completeBaseName());
    auto* process = new QProcess(this);
    auto* timer = new QTimer(process);
    timer->setSingleShot(true);
    connect(timer, &QTimer::timeout, process, [this, bundle, process]() {
        process->kill();
        finished(bundle, process, true);
    });
    connect(process, &QProcess::finished, this, [this, bundle, process, timer]() {
        if (!timer->isActive()) return; // timed out: already handled
        timer->stop();
        finished(bundle, process, false);
    });
    connect(process, &QProcess::errorOccurred, this, [this, bundle, process, timer](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart || !timer->isActive()) return;
        timer->stop();
        finished(bundle, process, false);
    });
    timer->start(kScanTimeoutMs);
    process->start(QCoreApplication::applicationFilePath(), {QStringLiteral("--scan-vst3"), bundle});
}

void Vst3Catalog::finished(const QString& bundle, QProcess* process, bool timedOut) {
    Entry entry;
    entry.stamp = stampOf(bundle);
    const QString out = QString::fromUtf8(process->readAllStandardOutput());
    for (const QString& line : out.split('\n', Qt::SkipEmptyParts)) {
        audio::vst3::PluginInfo info;
        if (audio::vst3::fromLine(line.toStdString(), info)) entry.plugins.push_back(info);
    }
    if (entry.plugins.isEmpty()) {
        if (timedOut) entry.error = T("Took too long to open.");
        else if (process->exitStatus() == QProcess::CrashExit) entry.error = T("The plugin crashed while opening.");
        else entry.error = QString::fromUtf8(process->readAllStandardError()).trimmed();
        if (entry.error.isEmpty()) entry.error = T("No effects in this bundle.");
    }
    m_entries[bundle] = entry;
    m_running.remove(bundle);
    process->deleteLater();
    ++m_done;
    emit progress(m_done, m_total, QFileInfo(bundle).completeBaseName());
    if (!m_queue.isEmpty()) {
        startNext();
    } else if (m_running.isEmpty()) {
        save();
        emit changed();
    }
}

QVector<audio::vst3::PluginInfo> Vst3Catalog::plugins() const {
    QVector<audio::vst3::PluginInfo> out;
    for (const auto& e : m_entries) out += e.plugins;
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) {
        const QString va = QString::fromStdString(a.vendor), vb = QString::fromStdString(b.vendor);
        if (va.compare(vb, Qt::CaseInsensitive) != 0) return va.compare(vb, Qt::CaseInsensitive) < 0;
        return QString::fromStdString(a.name).compare(QString::fromStdString(b.name), Qt::CaseInsensitive) < 0;
    });
    return out;
}

QMap<QString, QString> Vst3Catalog::failures() const {
    QMap<QString, QString> out;
    for (auto it = m_entries.begin(); it != m_entries.end(); ++it) {
        if (!it->error.isEmpty()) out[it.key()] = it->error;
    }
    return out;
}

const audio::vst3::PluginInfo* Vst3Catalog::find(const std::string& kind) const {
    std::string path, cid;
    if (!audio::vst3::parseKind(kind, path, cid)) return nullptr;
    const auto it = m_entries.constFind(QString::fromStdString(path));
    if (it == m_entries.constEnd()) return nullptr;
    for (const auto& p : it->plugins) {
        if (p.classId == cid) return &p;
    }
    return nullptr;
}

void Vst3Catalog::load() {
    QFile file(cachePath());
    if (!file.open(QIODevice::ReadOnly)) return;
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    for (const auto& v : root.value("bundles").toArray()) {
        const QJsonObject b = v.toObject();
        Entry e;
        e.stamp = static_cast<qint64>(b.value("stamp").toDouble());
        e.error = b.value("error").toString();
        for (const auto& pv : b.value("plugins").toArray()) {
            const QJsonObject p = pv.toObject();
            audio::vst3::PluginInfo info;
            info.path = b.value("path").toString().toStdString();
            info.classId = p.value("id").toString().toStdString();
            info.name = p.value("name").toString().toStdString();
            info.vendor = p.value("vendor").toString().toStdString();
            info.version = p.value("version").toString().toStdString();
            info.subCategories = p.value("sub").toString().toStdString();
            e.plugins.push_back(info);
        }
        m_entries[b.value("path").toString()] = e;
    }
}

void Vst3Catalog::save() const {
    QJsonArray bundles;
    for (auto it = m_entries.begin(); it != m_entries.end(); ++it) {
        QJsonObject b;
        b["path"] = it.key();
        b["stamp"] = static_cast<double>(it->stamp);
        if (!it->error.isEmpty()) b["error"] = it->error;
        QJsonArray plugins;
        for (const auto& p : it->plugins) {
            plugins.append(QJsonObject{{"id", QString::fromStdString(p.classId)},
                                       {"name", QString::fromStdString(p.name)},
                                       {"vendor", QString::fromStdString(p.vendor)},
                                       {"version", QString::fromStdString(p.version)},
                                       {"sub", QString::fromStdString(p.subCategories)}});
        }
        b["plugins"] = plugins;
        bundles.append(b);
    }
    QFile file(cachePath());
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) file.write(QJsonDocument(QJsonObject{{"bundles", bundles}}).toJson(QJsonDocument::Compact));
}

} // namespace utau::ui

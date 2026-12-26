// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/app/Recovery.hpp"

#include "core/system/AtomicFile.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QUuid>

namespace utau::ui {

namespace {
QString originOf(const QString& file) { return file + QStringLiteral(".origin"); }
QString lockOf(const QString& file) { return file + QStringLiteral(".lock"); }
} // namespace

RecoveryStore::RecoveryStore(QString folder) : m_folder(std::move(folder)) {
    m_file = QStringLiteral("%1/%2-%3.recovery.ufloss")
                 .arg(m_folder)
                 .arg(QCoreApplication::applicationPid())
                 .arg(QUuid::createUuid().toString(QUuid::Id128).left(8));
}

bool RecoveryStore::write(const core::UflossDocument& project, const QString& originalPath) {
    QDir().mkpath(m_folder);
    if (!m_lock) {
        auto lock = std::make_unique<QLockFile>(lockOf(m_file));
        lock->setStaleLockTime(0); // stale only when its program is gone, however old
        if (!lock->tryLock(0)) return false;
        m_lock = std::move(lock);
    }
    // Whole paths: the copy is not in the project's folder. The .origin goes last: only a whole copy
    // is ever offered.
    const std::string text = core::serializeUfloss(project, {});
    return !text.empty() && core::writeFileAtomically(m_file.toStdString(), text) &&
           core::writeFileAtomically(originOf(m_file).toStdString(), originalPath.toStdString());
}

void RecoveryStore::clear() {
    QFile::remove(originOf(m_file));
    QFile::remove(m_file);
    m_lock.reset();
}

std::vector<RecoveryStore::Copy> RecoveryStore::orphans() {
    std::vector<Copy> found;
    const QDir dir(m_folder);
    for (const QFileInfo& info : dir.entryInfoList({QStringLiteral("*.recovery.ufloss"), QStringLiteral("*.recovery.ust")}, QDir::Files, QDir::Time)) {
        const QString file = info.absoluteFilePath();
        if (info.fileName() == QFileInfo(m_file).fileName()) continue;
        QFile origin(originOf(file));
        if (!origin.open(QIODevice::ReadOnly)) continue; // copies of earlier versions are left alone
        QLockFile lock(lockOf(file));
        lock.setStaleLockTime(0);
        if (!lock.tryLock(0)) continue; // its program is still open
        const QString original = QString::fromUtf8(origin.readAll());
        origin.close();
        const QFileInfo project(original);
        if (!original.isEmpty() && project.exists() && project.lastModified() > info.lastModified()) {
            discard(file); // saved since: nothing to recover
            continue;
        }
        found.push_back({file, original, info.lastModified()});
    }
    return found;
}

void RecoveryStore::discard(const QString& file) {
    QFile::remove(originOf(file));
    QFile::remove(file);
}

} // namespace utau::ui

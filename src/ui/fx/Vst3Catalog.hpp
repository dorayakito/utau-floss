// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// The VST3 effects found in the registered folders. Each bundle is opened in a child process (the
// program itself, with --scan-vst3), so a plugin that crashes takes only that process down; what was
// found is kept on disk and a bundle is opened again only when it changes.
#pragma once

#include "audio/fx/Vst3Host.hpp"

#include <QMap>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QVector>

class QProcess;

namespace utau::ui {

class Vst3Catalog : public QObject {
    Q_OBJECT

public:
    static Vst3Catalog& instance();

    /// The folders to search: the user's, and the system's when `system`.
    void setFolders(const QStringList& folders, bool system);
    QStringList folders() const;
    /// Looks for new and changed bundles in the background. `force`: opens every bundle again.
    void refresh(bool force = false);
    bool scanning() const { return !m_queue.isEmpty() || !m_running.isEmpty(); }

    QVector<audio::vst3::PluginInfo> plugins() const;
    /// Bundles that could not be opened, with the reason.
    QMap<QString, QString> failures() const;
    /// The plugin a slot names, if it is still installed.
    const audio::vst3::PluginInfo* find(const std::string& kind) const;

signals:
    void progress(int done, int total, const QString& bundle);
    void changed();

private:
    Vst3Catalog();
    struct Entry {
        qint64 stamp = 0; ///< Modification time of the bundle when it was opened
        QString error;
        QVector<audio::vst3::PluginInfo> plugins;
    };
    void load();
    void save() const;
    void startNext();
    void finished(const QString& bundle, QProcess* process, bool timedOut);
    static qint64 stampOf(const QString& bundle);

    QStringList m_folders;
    bool m_system = true;
    QMap<QString, Entry> m_entries;
    QStringList m_queue;
    QSet<QString> m_running;
    int m_total = 0, m_done = 0;
};

} // namespace utau::ui

// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/formats/UflossFile.hpp"

#include <QDateTime>
#include <QLockFile>
#include <QString>

#include <memory>
#include <vector>

namespace utau::ui {

/// The autosave's recovery copies. Each running program writes one of its own and holds a lock on it;
/// a copy whose program is gone without removing it (a crash) is offered at the next start.
class RecoveryStore {
public:
    struct Copy {
        QString file;         ///< Written by the autosave: .ufloss, or .ust by versions up to rc.4
        QString originalPath; ///< The project it was a copy of; empty when it had never been saved
        QDateTime saved;
    };

    explicit RecoveryStore(QString folder);

    bool write(const core::UflossDocument& project, const QString& originalPath);
    /// Removes this program's copy: the project was saved, closed or given up.
    void clear();
    /// Copies left by programs that are gone, newest first. One older than its project is removed.
    std::vector<Copy> orphans();
    void discard(const QString& file);
    QString file() const { return m_file; }

private:
    QString m_folder, m_file;
    std::unique_ptr<QLockFile> m_lock;
};

} // namespace utau::ui

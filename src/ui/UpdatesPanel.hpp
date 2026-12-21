// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// The "Updates" tab of Settings: installed version, channel, check, changelog and install.
#pragma once

#include "update/UpdateChecker.hpp"

#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QTextBrowser;

namespace utau::ui {

class UpdatesPanel : public QWidget {
    Q_OBJECT

public:
    explicit UpdatesPanel(QWidget* parent = nullptr);

private:
    void checkNow();
    void showResult(bool found, const update::Release& latest, const QVector<update::Release>& newer);
    void installLatest();

    update::UpdateChecker* m_checker = nullptr;
    QComboBox* m_channel = nullptr;
    QCheckBox* m_autoCheck = nullptr;
    QPushButton* m_checkButton = nullptr;
    QPushButton* m_installButton = nullptr;
    QLabel* m_status = nullptr;
    QTextBrowser* m_changes = nullptr;
    QProgressBar* m_progress = nullptr;
    update::Release m_latest;
    QVector<update::Release> m_newer;
};

} // namespace utau::ui

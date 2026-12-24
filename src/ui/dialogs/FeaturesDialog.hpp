// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDialog>
#include <QMap>

class QLabel;
class QProgressBar;
class QPushButton;

namespace utau::ui {

class FeatureManager;

/// "Features" window: optional extras that are installed or switched on only when wanted.
class FeaturesDialog : public QDialog {
    Q_OBJECT
public:
    FeaturesDialog(FeatureManager* manager, QWidget* parent = nullptr);

signals:
    void resamplersRequested(); ///< The Resamplers and Wavtools window should open

private:
    struct Row {
        QLabel* status = nullptr;
        QPushButton* action = nullptr;
        QPushButton* remove = nullptr;
        QProgressBar* bar = nullptr;
    };
    void refresh();
    void onAction(const QString& id);
    void onRemove(const QString& id);

    FeatureManager* m_manager;
    QLabel* m_summary = nullptr; ///< How many are installed and the room they take
    QMap<QString, Row> m_rows;
};

} // namespace utau::ui

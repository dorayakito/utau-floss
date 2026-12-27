// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDialog>
#include <QMap>

class QFrame;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QTabWidget;
class QVBoxLayout;

namespace utau::ui {

class FeatureManager;
struct FeatureInfo;

/// "Features" window: optional extras that are installed or switched on only when wanted, in three
/// tabs (features, UTAU plugins, resamplers and wavtools), each with its own search.
class FeaturesDialog : public QDialog {
    Q_OBJECT
public:
    enum Tab { FeaturesTab, PluginsTab, ResamplersTab };
    FeaturesDialog(FeatureManager* manager, QWidget* parent = nullptr);
    void showTab(Tab tab);

signals:
    /// The installed resampler or wavtool `id` should be the one in use.
    void useRequested(const QString& id);

private:
    struct Row {
        QFrame* card = nullptr;
        QString text; ///< Name, author and description, for the search
        QLabel* status = nullptr;
        QPushButton* action = nullptr;
        QPushButton* remove = nullptr;
        QProgressBar* bar = nullptr;
    };
    /// A tab of cards: those of the UTAU plugins, or the other features.
    QWidget* makePage(bool plugins);
    void addCard(const FeatureInfo& f, QWidget* host, QVBoxLayout* list);
    void filter(bool plugins, const QString& text);
    void refresh();
    void onAction(const QString& id);
    void onRemove(const QString& id);

    FeatureManager* m_manager;
    QLabel* m_summary = nullptr; ///< How many are installed and the room they take
    QTabWidget* m_tabs = nullptr;
    QMap<QString, Row> m_rows;
};

} // namespace utau::ui

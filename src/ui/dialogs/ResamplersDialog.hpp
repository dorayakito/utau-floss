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

namespace utau::ui {

class FeatureManager;

/// "Resamplers and Wavtools" window, from the list of the OpenUtau wiki: the ones with a download
/// that can be checked are installed here and offered in the resampler list; the others open their
/// author's page.
class ResamplersDialog : public QDialog {
    Q_OBJECT
public:
    ResamplersDialog(FeatureManager* manager, QWidget* parent = nullptr);
    /// Shown as a page of another window: no Close button of its own.
    void hideButtons();

signals:
    /// The installed resampler or wavtool `id` should be the one in use.
    void useRequested(const QString& id);

private:
    struct Row {
        QFrame* card = nullptr;
        QString text; ///< Name, author and description, for the filter
        QLabel* status = nullptr;
        QPushButton* action = nullptr;
        QPushButton* use = nullptr;
        QPushButton* remove = nullptr;
        QProgressBar* bar = nullptr;
    };
    void refresh();
    void filter(const QString& text);
    void onAction(const QString& id);
    void onRemove(const QString& id);

    FeatureManager* m_manager;
    QLineEdit* m_search = nullptr;
    QWidget* m_buttons = nullptr;
    QLabel* m_summary = nullptr; ///< How many are installed and the room they take
    QMap<QString, Row> m_rows;
};

} // namespace utau::ui

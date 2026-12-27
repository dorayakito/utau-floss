// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "audio/engine/SynthEngine.hpp"

#include <QDialog>
#include <QStringList>

#include <atomic>

class QLabel;
class QProgressBar;
class QPushButton;

namespace utau::ui {

/// What the export thread writes and the dialog reads. The thread never touches widgets.
struct ExportProgress {
    enum class Stage : int { Rendering, Finishing, Writing, Encoding };
    std::atomic<int> stage{0};        ///< A Stage
    std::atomic<int> job{0};          ///< The file being made, from 0
    std::atomic<bool> cancel{false};  ///< Set by the dialog; the thread stops at the next check
    std::atomic<bool> finished{false};
    audio::RenderProgress render;     ///< Notes of the file being rendered
};

/// Shows how far the export is: the file, the notes being rendered and an overall bar.
/// Closing it, or Cancel, asks the export to stop; files already written stay.
class ExportProgressDialog : public QDialog {
    Q_OBJECT
public:
    ExportProgressDialog(ExportProgress& progress, QStringList fileNames, QWidget* parent);

    /// Called from the UI thread, every few milliseconds, while the export runs.
    void refresh();

protected:
    void reject() override; ///< Esc and the window's close button cancel the export

private:
    ExportProgress& m_progress;
    QStringList m_fileNames;
    QLabel* m_file = nullptr;
    QLabel* m_detail = nullptr;
    QProgressBar* m_bar = nullptr;
    QPushButton* m_cancel = nullptr;
};

} // namespace utau::ui

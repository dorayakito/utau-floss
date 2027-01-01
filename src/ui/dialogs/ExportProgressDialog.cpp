// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/dialogs/ExportProgressDialog.hpp"
#include "ui/app/Translator.hpp"

#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>
#include <string>

namespace utau::ui {

namespace {
/// Share of one file's bar given to rendering; the rest is mixing and writing.
constexpr double kRenderShare = 0.9;
constexpr int kBarSteps = 1000;
} // namespace

ExportProgressDialog::ExportProgressDialog(ExportProgress& progress, QStringList fileNames, QWidget* parent)
    : QDialog(parent), m_progress(progress), m_fileNames(std::move(fileNames)) {
    setWindowTitle(T("Exporting..."));
    setWindowModality(Qt::ApplicationModal); // the song is being rendered: the rest of the window waits
    setMinimumWidth(460);

    auto* title = new QLabel(T("Exporting..."), this);
    title->setObjectName("title");
    m_file = new QLabel(this);
    m_file->setWordWrap(true);
    m_bar = new QProgressBar(this);
    m_bar->setRange(0, kBarSteps);
    m_bar->setTextVisible(false);
    m_detail = new QLabel(this);
    m_detail->setObjectName("dim");
    m_detail->setWordWrap(true);

    m_cancel = new QPushButton(T("Cancel"), this);
    m_cancel->setFocusPolicy(Qt::NoFocus);
    connect(m_cancel, &QPushButton::clicked, this, [this]() { reject(); });

    auto* buttons = new QHBoxLayout();
    buttons->addStretch(1);
    buttons->addWidget(m_cancel);

    auto* layout = new QVBoxLayout(this);
    layout->setSpacing(10);
    layout->addWidget(title);
    layout->addWidget(m_file);
    layout->addWidget(m_bar);
    layout->addWidget(m_detail);
    layout->addLayout(buttons);
}

void ExportProgressDialog::refresh() {
    const int jobs = std::max(1, static_cast<int>(m_fileNames.size()));
    const int job = std::clamp(m_progress.job.load(), 0, jobs - 1);
    const auto stage = static_cast<ExportProgress::Stage>(m_progress.stage.load());
    const QString name = m_fileNames.isEmpty() ? QString() : QFileInfo(m_fileNames[job]).fileName();
    m_file->setText(jobs > 1 ? T("%1 of %2: %3").arg(job + 1).arg(jobs).arg(name) : name);

    const bool cancelling = m_progress.cancel.load();
    m_cancel->setEnabled(!cancelling);
    if (cancelling) {
        m_detail->setText(T("Cancelling..."));
        m_bar->setRange(0, 0);
        return;
    }

    // Rendering moves the bar; the short steps after it, and the encoder, show a busy bar.
    if (stage == ExportProgress::Stage::Rendering && audio::wineStarting()) {
        m_detail->setText(T("Opening Wine. The first time can take a minute..."));
        m_bar->setRange(0, 0);
        return;
    }
    if (stage == ExportProgress::Stage::Rendering) {
        const int total = m_progress.render.total.load();
        const int done = std::clamp(m_progress.render.done.load(), 0, std::max(0, total));
        const double inFile = total > 0 ? kRenderShare * done / total : 0.0;
        m_bar->setRange(0, kBarSteps);
        m_bar->setValue(static_cast<int>((job + inFile) / jobs * kBarSteps));
        const std::string alias = m_progress.render.currentAlias();
        m_detail->setText(total > 0
            ? T("Rendering: %1 of %2 notes (%3)").arg(done).arg(total).arg(QString::fromStdString(alias))
            : T("Preparing..."));
        return;
    }
    m_bar->setRange(0, 0);
    switch (stage) {
    case ExportProgress::Stage::Finishing: m_detail->setText(T("Mixing and normalizing...")); break;
    case ExportProgress::Stage::Writing: m_detail->setText(T("Writing WAV...")); break;
    case ExportProgress::Stage::Encoding: m_detail->setText(T("Encoding...")); break;
    case ExportProgress::Stage::Rendering: break;
    }
}

void ExportProgressDialog::reject() {
    // Stays on screen until the export thread stops: the caller closes it then.
    m_progress.cancel.store(true);
    m_cancel->setEnabled(false);
    m_detail->setText(T("Cancelling..."));
}

} // namespace utau::ui

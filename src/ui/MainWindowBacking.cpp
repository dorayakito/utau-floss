// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// The instrumental: an audio file (MP3, WAV, OGG) placed on the project's timeline, played with the
// singing and drawn as a band under the ruler, where dragging it lines it up with the notes.
#include "ui/MainWindow.hpp"
#include "ui/ButtonWidth.hpp"
#include "ui/Translator.hpp"
#include "ui/PianoRollWidget.hpp"

#include <QDoubleSpinBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QUrl>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QSlider>
#include <QStatusBar>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <filesystem>

namespace utau::ui {

namespace {

QString fileNameOf(const std::string& path) {
    return QString::fromStdString(std::filesystem::path(path).filename().string());
}

} // namespace

QWidget* MainWindow::createBackingRow(QWidget* parent) {
    auto* row = new QWidget(parent);
    auto* outer = new QVBoxLayout(row);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(2);

    // Nothing imported yet: one button.
    auto* importBtn = new QPushButton(QStringLiteral("\u266A  ") + T("Import instrumental..."), row);
    importBtn->setToolTip(T("Import an instrumental (MP3, WAV or OGG) to sing along with"));
    connect(importBtn, &QPushButton::clicked, this, &MainWindow::onImportBacking);
    m_backingEmpty = importBtn;
    outer->addWidget(importBtn);

    // Imported: name, mute, remove; volume; offset.
    auto* full = new QWidget(row);
    auto* box = new QVBoxLayout(full);
    box->setContentsMargins(2, 2, 2, 2);
    box->setSpacing(3);

    auto* top = new QHBoxLayout();
    top->setSpacing(3);
    auto* icon = new QLabel(QStringLiteral("\u266A"), full);
    m_backingName = new QLabel(full);
    m_backingName->setMinimumWidth(40);
    m_backingName->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred); // long names are cut, not widening the panel
    m_backingLocate = new QPushButton(T("Locate..."), full);
    m_backingLocate->setToolTip(T("The file was moved or deleted: choose it again (the offset is kept)"));
    m_backingMute = new QPushButton(T("M"), full);
    setCompactWidth(m_backingMute, 26);
    m_backingMute->setCheckable(true);
    m_backingMute->setToolTip(T("Mute the instrumental"));
    auto* removeBtn = new QPushButton(QStringLiteral("\u00D7"), full);
    setCompactWidth(removeBtn, 26);
    removeBtn->setToolTip(T("Remove the instrumental from the project"));
    top->addWidget(icon);
    top->addWidget(m_backingName, 1);
    top->addWidget(m_backingLocate);
    top->addWidget(m_backingMute);
    top->addWidget(removeBtn);
    box->addLayout(top);

    auto* gainRow = new QHBoxLayout();
    gainRow->setSpacing(4);
    gainRow->addWidget(new QLabel(T("Volume"), full));
    m_backingGain = new QSlider(Qt::Horizontal, full);
    m_backingGain->setRange(-40, 6);
    m_backingGain->setValue(0);
    m_backingGain->setToolTip(T("Instrumental volume"));
    gainRow->addWidget(m_backingGain, 1);
    m_backingGainLabel = new QLabel(QStringLiteral("0 dB"), full);
    m_backingGainLabel->setMinimumWidth(48);
    m_backingGainLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    gainRow->addWidget(m_backingGainLabel);
    box->addLayout(gainRow);

    auto* offsetRow = new QHBoxLayout();
    offsetRow->setSpacing(4);
    offsetRow->addWidget(new QLabel(T("Sync"), full));
    m_backingOffset = new QDoubleSpinBox(full);
    m_backingOffset->setRange(-600000.0, 600000.0);
    m_backingOffset->setDecimals(1);
    m_backingOffset->setSingleStep(10.0);
    m_backingOffset->setSuffix(QStringLiteral(" ms"));
    m_backingOffset->setToolTip(T("Positive: the instrumental starts later. Drag the band under the ruler to line it up "
                                  "(Shift: fine steps; double-click the band: reset)."));
    offsetRow->addWidget(m_backingOffset, 1);
    box->addLayout(offsetRow);
    outer->addWidget(full);
    m_backingFull = full;

    m_backingUndoTimer = new QTimer(this);
    m_backingUndoTimer->setSingleShot(true);
    m_backingUndoTimer->setInterval(600);
    connect(m_backingUndoTimer, &QTimer::timeout, this, [this]() { pushUndoSnapshot(); });

    connect(m_backingOffset, &QDoubleSpinBox::valueChanged, this, [this](double ms) {
        if (m_updatingBackingRow) return;
        m_project.backing.offsetMs = ms;
        m_pianoRoll->setBackingOffsetMs(ms);
        pushBackingToPlayer();
        scheduleBackingUndo();
    });
    connect(m_backingGain, &QSlider::valueChanged, this, [this](int db) {
        m_backingGainLabel->setText(QString::number(db) + QStringLiteral(" dB"));
        if (m_updatingBackingRow) return;
        m_project.backing.gainDb = db;
        pushBackingToPlayer();
        scheduleBackingUndo();
    });
    connect(m_backingMute, &QPushButton::toggled, this, [this](bool on) {
        if (m_updatingBackingRow) return;
        m_project.backing.muted = on;
        applyBacking();
        scheduleBackingUndo();
    });
    connect(m_backingLocate, &QPushButton::clicked, this, [this]() {
        const QString file = QFileDialog::getOpenFileName(
            this, T("Locate the instrumental"), QString::fromStdString(m_project.backing.path),
            T("Audio files") + QStringLiteral(" (") + QString::fromLatin1(audio::backingFileGlobs()) + QStringLiteral(")"));
        if (!file.isEmpty()) startBackingLoad(file.toStdString(), true, true);
    });
    connect(removeBtn, &QPushButton::clicked, this, &MainWindow::removeBacking);

    // The band in the roll drives the same offset.
    connect(m_pianoRoll, &PianoRollWidget::backingOffsetChanged, this, [this](double ms) {
        m_project.backing.offsetMs = ms;
        m_updatingBackingRow = true;
        m_backingOffset->setValue(ms);
        m_updatingBackingRow = false;
        pushBackingToPlayer();
    });
    connect(m_pianoRoll, &PianoRollWidget::backingOffsetCommitted, this, [this]() {
        m_backingUndoTimer->stop();
        pushUndoSnapshot();
        statusBar()->showMessage(T("Instrumental offset: %1 ms").arg(m_project.backing.offsetMs, 0, 'f', 1));
    });

    updateBackingRow();
    return row;
}

void MainWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (!event->mimeData()->hasUrls()) return;
    for (const QUrl& url : event->mimeData()->urls()) {
        if (url.isLocalFile() && audio::isBackingFile(url.toLocalFile().toStdString())) {
            event->acceptProposedAction();
            return;
        }
    }
}

void MainWindow::dropEvent(QDropEvent* event) {
    for (const QUrl& url : event->mimeData()->urls()) {
        if (!url.isLocalFile() || !audio::isBackingFile(url.toLocalFile().toStdString())) continue;
        event->acceptProposedAction();
        startBackingLoad(url.toLocalFile().toStdString(), true, false);
        return;
    }
}

void MainWindow::scheduleBackingUndo() {
    if (m_backingUndoTimer) m_backingUndoTimer->start();
}

void MainWindow::onImportBacking() {
    const QString start = m_project.backing.path.empty() ? QString() : QString::fromStdString(m_project.backing.path);
    const QString file = QFileDialog::getOpenFileName(
        this, T("Import instrumental"), start,
        T("Audio files") + QStringLiteral(" (") + QString::fromLatin1(audio::backingFileGlobs()) + QStringLiteral(")"));
    if (!file.isEmpty()) startBackingLoad(file.toStdString(), true, false);
}

void MainWindow::startBackingLoad(const std::string& path, bool fromUser, bool keepSettings) {
    if (m_playing) onPause();
    const int id = ++m_backingLoadId;
    m_backingLoading = path;
    statusBar()->showMessage(T("Loading instrumental..."));
    struct Result {
        std::shared_ptr<const audio::BackingAudio> audio;
        std::string error;
    };
    auto result = std::make_shared<Result>();
    QThread* worker = QThread::create([result, path]() { result->audio = audio::loadBackingAudio(path, &result->error); });
    QPointer<MainWindow> self(this);
    connect(worker, &QThread::finished, this, [self, worker, result, path, id, fromUser, keepSettings]() {
        worker->deleteLater();
        if (!self || id != self->m_backingLoadId) return; // another file was chosen meanwhile
        self->m_backingLoading.clear();
        if (!result->audio) {
            const QString why = QCoreApplication::translate("utau", result->error.c_str());
            if (fromUser) {
                QMessageBox::warning(self, T("Import instrumental"), why);
            } else {
                self->m_backingMissing = true;
                self->statusBar()->showMessage(T("The instrumental could not be loaded: %1").arg(why));
            }
            self->applyBacking();
            return;
        }
        self->m_backingMissing = false;
        self->m_backingAudio = result->audio;
        if (fromUser) {
            const core::BackingTrack kept = self->m_project.backing;
            self->m_project.backing = keepSettings ? kept : core::BackingTrack{};
            self->m_project.backing.path = path;
        }
        self->applyBacking();
        if (fromUser) {
            self->pushUndoSnapshot();
            self->statusBar()->showMessage(T("Instrumental loaded: %1 (%2 s). Drag the band under the ruler to line it up.")
                                               .arg(fileNameOf(path))
                                               .arg(result->audio->durationSec(), 0, 'f', 1));
        } else {
            self->statusBar()->clearMessage();
        }
    });
    worker->start();
}

void MainWindow::removeBacking() {
    if (m_project.backing.path.empty()) return;
    if (m_playing) onPause();
    ++m_backingLoadId; // a load still running is not wanted any more
    m_backingLoading.clear();
    m_backingAudio.reset();
    m_backingMissing = false;
    m_project.backing = {};
    applyBacking();
    pushUndoSnapshot();
}

void MainWindow::syncBackingFromProject() {
    const core::BackingTrack& b = m_project.backing;
    if (b.path.empty()) {
        if (m_backingAudio || m_backingLoading.size()) {
            ++m_backingLoadId;
            m_backingLoading.clear();
            m_backingAudio.reset();
        }
        m_backingMissing = false;
    } else if (m_backingAudio && m_backingAudio->path == b.path) {
        // already here: only the offset, volume and mute may differ
    } else if (m_backingLoading != b.path) {
        m_backingAudio.reset();
        m_backingMissing = false;
        startBackingLoad(b.path, false, false);
    }
    applyBacking();
}

void MainWindow::applyBacking() {
    const core::BackingTrack& b = m_project.backing;
    m_pianoRoll->setBacking(m_backingAudio, b.offsetMs, b.muted);
    pushBackingToPlayer();
    updateBackingRow();
}

void MainWindow::pushBackingToPlayer() {
    const core::BackingTrack& b = m_project.backing;
    if (!m_backingAudio || b.muted) { // muted: it must not keep the playback going after the notes end, either
        m_player.setBacking(nullptr, 0, 1.0f);
        return;
    }
    // Stream frame 0 is the project's time at the tick where playback started.
    const double startSec = core::tempoMapOf(m_project).secondsAt(m_playStartTick);
    const long long origin = std::llround((startSec - b.offsetMs / 1000.0) * audio::BackingAudio::kRate);
    const float gain = static_cast<float>(std::pow(10.0, b.gainDb / 20.0));
    m_player.setBacking(m_backingAudio->stereo, origin, gain);
}

void MainWindow::updateBackingRow() {
    if (!m_backingFull) return;
    const core::BackingTrack& b = m_project.backing;
    const bool has = !b.path.empty();
    m_backingEmpty->setVisible(!has);
    m_backingFull->setVisible(has);
    if (!has) return;
    const bool loading = !m_backingLoading.empty();
    m_updatingBackingRow = true;
    QString name = fileNameOf(b.path);
    if (loading) name += QStringLiteral("  ") + T("(loading...)");
    else if (m_backingMissing) name += QStringLiteral("  ") + T("(not found)");
    m_backingName->setText(name);
    m_backingName->setToolTip(QString::fromStdString(b.path));
    m_backingName->setStyleSheet(m_backingMissing ? QStringLiteral("color:#d9534f;") : QString());
    m_backingLocate->setVisible(m_backingMissing);
    m_backingMute->setChecked(b.muted);
    m_backingGain->setValue(static_cast<int>(std::lround(b.gainDb)));
    m_backingGainLabel->setText(QString::number(static_cast<int>(std::lround(b.gainDb))) + QStringLiteral(" dB"));
    m_backingOffset->setValue(b.offsetMs);
    const bool usable = m_backingAudio != nullptr;
    m_backingGain->setEnabled(usable);
    m_backingOffset->setEnabled(usable);
    m_backingMute->setEnabled(usable);
    m_updatingBackingRow = false;
}

} // namespace utau::ui

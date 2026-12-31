// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// The instrumentals: audio files (MP3, WAV, OGG) placed on the project's timeline, played with the
// singing and drawn as bands under the ruler, where dragging one lines it up with the notes.
#include "ui/mainwindow/MainWindow.hpp"
#include "ui/fx/EffectsWindow.hpp"
#include "ui/widgets/ButtonWidth.hpp"
#include "ui/app/PhoneSupport.hpp"
#include "ui/app/Translator.hpp"
#include "ui/widgets/PhoneMenu.hpp"
#include "ui/pianoroll/PianoRollWidget.hpp"

#include "core/formats/UstParser.hpp"

#include <QDoubleSpinBox>
#include <QFileDialog>
#include "ui/app/FileDialogs.hpp"
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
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

QString audioFilter() {
    return T("Audio files") + QStringLiteral(" (") + QString::fromLatin1(audio::backingFileGlobs()) + QStringLiteral(")");
}

} // namespace

QWidget* MainWindow::createBackingRow(QWidget* parent) {
    auto* box = new QWidget(parent);
    auto* outer = new QVBoxLayout(box);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(2);

    // One row per instrumental, built by updateBackingRow.
    m_backingRows = new QWidget(box);
    auto* rows = new QVBoxLayout(m_backingRows);
    rows->setContentsMargins(0, 0, 0, 0);
    rows->setSpacing(4);
    outer->addWidget(m_backingRows);

    // Always there: one more can be added at any time.
    auto* importBtn = new QPushButton(QStringLiteral("\u266A  ") + T("Import instrumental..."), box);
    importBtn->setToolTip(T("Add instrumentals (MP3, WAV or OGG) to sing along with. You can also drop audio files on the window."));
    connect(importBtn, &QPushButton::clicked, this, &MainWindow::onImportBacking);
    outer->addWidget(importBtn);

    m_backingUndoTimer = new QTimer(this);
    m_backingUndoTimer->setSingleShot(true);
    m_backingUndoTimer->setInterval(600);
    connect(m_backingUndoTimer, &QTimer::timeout, this, [this]() { pushUndoSnapshot(); });

    // The bands in the roll drive the same offsets.
    connect(m_pianoRoll, &PianoRollWidget::backingOffsetChanged, this, [this](int index, double ms) {
        if (index < 0 || index >= static_cast<int>(m_project.backings.size())) return;
        m_project.backings[static_cast<size_t>(index)].offsetMs = ms;
        if (index < static_cast<int>(m_backingRowWidgets.size())) {
            m_updatingBackingRow = true;
            m_backingRowWidgets[static_cast<size_t>(index)].offset->setValue(ms);
            m_updatingBackingRow = false;
        }
        pushBackingToPlayer();
    });
    connect(m_pianoRoll, &PianoRollWidget::backingOffsetCommitted, this, [this](int index) {
        if (index < 0 || index >= static_cast<int>(m_project.backings.size())) return;
        m_backingUndoTimer->stop();
        pushUndoSnapshot();
        statusBar()->showMessage(T("Instrumental offset: %1 ms").arg(m_project.backings[static_cast<size_t>(index)].offsetMs, 0, 'f', 1));
    });
    connect(m_pianoRoll, &PianoRollWidget::backingGainChanged, this, [this](int index, double db) {
        if (index < 0 || index >= static_cast<int>(m_project.backings.size())) return;
        m_project.backings[static_cast<size_t>(index)].gainDb = db;
        if (index < static_cast<int>(m_backingRowWidgets.size())) {
            m_updatingBackingRow = true;
            m_backingRowWidgets[static_cast<size_t>(index)].gain->setValue(static_cast<int>(std::lround(db)));
            m_updatingBackingRow = false;
        }
        pushBackingToPlayer();
        scheduleBackingUndo();
    });
    connect(m_pianoRoll, &PianoRollWidget::backingMenuRequested, this, &MainWindow::showBackingMenu);

    updateBackingRow();
    return box;
}

void MainWindow::scheduleBackingUndo() {
    if (m_backingUndoTimer) m_backingUndoTimer->start();
}

void MainWindow::onImportBacking() {
    const QString start = m_project.backings.empty() ? QString() : QFileInfo(QString::fromStdString(m_project.backings.back().path)).absolutePath();
    const QStringList files = utau::ui::getOpenFileNames(this, T("Import instrumental"), start, audioFilter());
    addBackingFiles(files);
}

void MainWindow::addBackingFiles(const QStringList& paths) {
    for (const QString& file : paths) {
        if (static_cast<int>(m_project.backings.size() + m_backings.loadingCount()) >= static_cast<int>(core::kMaxBackings)) {
            QMessageBox::information(this, T("Import instrumental"), T("A project can have up to %1 instrumentals.").arg(core::kMaxBackings));
            return;
        }
        startBackingLoad(file.toStdString(), -1, true);
    }
}

void MainWindow::startBackingLoad(const std::string& path, int replaceIndex, bool add) {
    const bool fromUser = add || replaceIndex >= 0;
    if (fromUser && m_playing) onPause();
    if (!fromUser && (m_backings.has(path) || m_backings.loading(path))) return; // here, or on its way
    if (m_backings.has(path) && fromUser) {
        // Already decoded (the same file twice, or Locate on a file that is here): no need to read it again.
        m_backings.found(path);
        if (add) {
            core::BackingTrack b;
            b.path = path;
            m_project.backings.push_back(b);
        } else if (replaceIndex < static_cast<int>(m_project.backings.size())) {
            m_project.backings[static_cast<size_t>(replaceIndex)].path = path;
        }
        applyBacking();
        pushUndoSnapshot();
        return;
    }
    m_backings.startLoading(path);
    updateBackingRow();
    statusBar()->showMessage(T("Loading instrumental..."));
    struct Result {
        std::shared_ptr<const audio::BackingAudio> audio;
        std::string error;
    };
    auto result = std::make_shared<Result>();
    QThread* worker = QThread::create([result, path]() { result->audio = audio::loadBackingAudio(path, &result->error); });
    QPointer<MainWindow> self(this);
    connect(worker, &QThread::finished, this, [self, worker, result, path, replaceIndex, add, fromUser]() {
        worker->deleteLater();
        if (!self) return;
        const bool named = std::any_of(self->m_project.backings.begin(), self->m_project.backings.end(),
                                       [&path](const core::BackingTrack& b) { return b.path == path; });
        if (!fromUser && !named) { // another project was opened meanwhile, or an undo took it away
            self->m_backings.failed(path, false); // nothing to keep
            self->applyBacking();
            return;
        }
        if (!result->audio) {
            const QString why = QCoreApplication::translate("utau", result->error.c_str());
            self->m_backings.failed(path, !fromUser);
            if (fromUser) {
                QMessageBox::warning(self, T("Import instrumental"), fileNameOf(path) + QStringLiteral(": ") + why);
            } else {
                self->statusBar()->showMessage(T("The instrumental could not be loaded: %1").arg(why));
            }
            self->applyBacking();
            return;
        }
        self->m_backings.loaded(path, result->audio);
        if (add) {
            core::BackingTrack b;
            b.path = path;
            self->m_project.backings.push_back(b);
        } else if (replaceIndex >= 0 && replaceIndex < static_cast<int>(self->m_project.backings.size())) {
            self->m_project.backings[static_cast<size_t>(replaceIndex)].path = path; // offset, volume and mute stay
        }
        self->applyBacking();
        if (fromUser) {
            self->pushUndoSnapshot();
            self->statusBar()->showMessage(T("Instrumental loaded: %1 (%2 s). Drag its band under the ruler to line it up.")
                                               .arg(fileNameOf(path))
                                               .arg(result->audio->durationSec(), 0, 'f', 1));
        } else if (self->m_backings.loadingCount() == 0) {
            self->statusBar()->clearMessage();
        }
    });
    worker->start();
}

void MainWindow::removeBacking(int index) {
    if (index < 0 || index >= static_cast<int>(m_project.backings.size())) return;
    if (m_playing) onPause();
    if (m_effectsWindow && m_effectsTrack >= kBackingFx) { // the ones after it change places
        m_effectsWindow->closePluginWindows();
        m_effectsWindow->hide();
        m_effectsTrack = -1;
    }
    m_project.backings.erase(m_project.backings.begin() + index);
    applyBacking();
    pushUndoSnapshot();
}

void MainWindow::locateBacking(int index) {
    if (index < 0 || index >= static_cast<int>(m_project.backings.size())) return;
    const QString file = utau::ui::getOpenFileName(this, T("Locate the instrumental"),
                                                      QString::fromStdString(m_project.backings[static_cast<size_t>(index)].path), audioFilter());
    if (!file.isEmpty()) startBackingLoad(file.toStdString(), index, false);
}

void MainWindow::showBackingMenu(int index, const QPoint& globalPos) {
    if (index < 0 || index >= static_cast<int>(m_project.backings.size())) return;
    const core::BackingTrack& b = m_project.backings[static_cast<size_t>(index)];
    const bool loaded = m_backings.has(b.path);
    QMenu menu(this);
    QAction* convert = menu.addAction(T("Convert to vocal arrangement..."), this, [this, index]() { convertBackingToNotes(index); });
    convert->setEnabled(loaded && !m_transcribing);
    convert->setToolTip(T("Turns a sung recording into notes and a pitch curve, on a new layer (GAME)"));
    menu.addSeparator();
    QAction* mute = menu.addAction(T("Mute"), this, [this, index](bool on) {
        if (index >= static_cast<int>(m_project.backings.size())) return;
        m_project.backings[static_cast<size_t>(index)].muted = on;
        applyBacking();
        pushUndoSnapshot();
    });
    mute->setCheckable(true);
    mute->setChecked(b.muted);
    menu.addAction(T("Reset sync"), this, [this, index]() {
        if (index >= static_cast<int>(m_project.backings.size())) return;
        m_project.backings[static_cast<size_t>(index)].offsetMs = 0.0;
        applyBacking();
        pushUndoSnapshot();
    });
    const auto fxCount = std::count_if(b.effects.begin(), b.effects.end(), [](const core::EffectSlot& e) { return !e.bypass; });
    menu.addAction(fxCount > 0 ? T("Effects (%1)...").arg(fxCount) : T("Effects..."), this,
                   [this, index]() { openEffects(kBackingFx + index); });
    menu.addAction(T("Locate..."), this, [this, index]() { locateBacking(index); });
    menu.addSeparator();
    menu.addAction(T("Remove from project"), this, [this, index]() { removeBacking(index); });
    execMenu(menu, globalPos, this, T("Instrumental"));
}

void MainWindow::syncBackingFromProject() {
    // Decoded files the project no longer names are let go; the ones it names and lacks are loaded.
    std::set<std::string> wanted;
    for (const core::BackingTrack& b : m_project.backings) wanted.insert(b.path);
    for (const std::string& path : m_backings.keepOnly(wanted)) startBackingLoad(path);
    applyBacking();
}

void MainWindow::applyBacking() {
    std::vector<PianoRollWidget::BackingBand> bands;
    for (const core::BackingTrack& b : m_project.backings) {
        PianoRollWidget::BackingBand band;
        band.audio = m_backings.find(b.path);
        band.path = b.path;
        band.offsetMs = b.offsetMs;
        band.gainDb = b.gainDb;
        band.muted = b.muted;
        band.effects = static_cast<int>(std::count_if(b.effects.begin(), b.effects.end(), [](const core::EffectSlot& e) { return !e.bypass; }));
        if (!band.audio) band.status = m_backings.loading(b.path) ? T("Loading...")
            : phoneUi() ? T("File not found: hold here to locate it") : T("File not found: right-click to locate it");
        bands.push_back(std::move(band));
    }
    m_pianoRoll->setBackings(std::move(bands));
    pushBackingToPlayer();
    updateBackingRow();
}

void MainWindow::pushBackingToPlayer() {
    // Stream frame 0 is the project's time at the tick where playback started.
    const double startSec = core::tempoMapOf(m_project).secondsAt(m_playStartTick);
    std::vector<audio::AudioPlayer::BackingSource> sources;
    const bool soloed = m_project.anySolo(); // only the soloed layers are heard then
    for (size_t i = 0; i < m_project.backings.size(); ++i) {
        const core::BackingTrack& b = m_project.backings[i];
        const auto decoded = m_backings.find(b.path);
        if (!decoded) continue;
        audio::AudioPlayer::BackingSource s;
        s.stereo = decoded->stereo;
        s.originFrame = std::llround((startSec - b.offsetMs / 1000.0) * audio::BackingAudio::kRate);
        if (!b.effects.empty()) s.chain = backingChain(static_cast<int>(i));
        s.gain = b.muted || soloed ? 0.0f : static_cast<float>(std::pow(10.0, b.gainDb / 20.0));
        sources.push_back(std::move(s));
    }
    m_player.setBackings(std::move(sources));
}

void MainWindow::updateBackingRow() {
    if (!m_backingRows) return;
    // The rows are rebuilt only when the files or their states change, never while one is being edited.
    QString key;
    for (const core::BackingTrack& b : m_project.backings) {
        key += QString::fromStdString(b.path) + QLatin1Char('|') +
               QString::number(m_backings.loading(b.path)) + QString::number(m_backings.has(b.path)) + QLatin1Char('\n');
    }
    if (key != m_backingRowsKey || m_backingRowWidgets.size() != m_project.backings.size()) {
        m_backingRowsKey = key;
        m_backingRowWidgets.clear();
        auto* layout = static_cast<QVBoxLayout*>(m_backingRows->layout());
        while (QLayoutItem* item = layout->takeAt(0)) {
            if (QWidget* w = item->widget()) {
                w->hide();
                w->deleteLater(); // it may be the one whose signal brought us here
            }
            delete item;
        }
        for (size_t i = 0; i < m_project.backings.size(); ++i) {
            const int index = static_cast<int>(i);
            auto* full = new QWidget(m_backingRows);
            full->setContextMenuPolicy(Qt::CustomContextMenu);
            full->setProperty("utauHoldMenu", true);
            connect(full, &QWidget::customContextMenuRequested, this,
                    [this, full, index](const QPoint& pos) { showBackingMenu(index, full->mapToGlobal(pos)); });
            auto* box = new QVBoxLayout(full);
            box->setContentsMargins(2, 2, 2, 2);
            box->setSpacing(3);
            BackingRow row;
            auto* top = new QHBoxLayout();
            top->setSpacing(3);
            auto* icon = new QLabel(QStringLiteral("\u266A"), full);
            row.name = new QLabel(full);
            row.name->setMinimumWidth(40);
            row.name->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred); // long names are cut, not widening the panel
            row.locate = new QPushButton(T("Locate..."), full);
            row.locate->setToolTip(T("The file was moved or deleted: choose it again (the offset is kept)"));
            row.mute = new QPushButton(T("M"), full);
            setCompactWidth(row.mute, 26);
            row.mute->setCheckable(true);
            row.mute->setToolTip(T("Mute the instrumental"));
            auto* more = new QPushButton(QStringLiteral("\u22EF"), full);
            setCompactWidth(more, 26);
            more->setToolTip(T("More: convert to vocal arrangement, reset sync, remove"));
            auto* removeBtn = new QPushButton(QStringLiteral("\u00D7"), full);
            setCompactWidth(removeBtn, 26);
            removeBtn->setToolTip(T("Remove the instrumental from the project"));
            top->addWidget(icon);
            top->addWidget(row.name, 1);
            top->addWidget(row.locate);
            top->addWidget(row.mute);
            top->addWidget(more);
            top->addWidget(removeBtn);
            box->addLayout(top);

            auto* gainRow = new QHBoxLayout();
            gainRow->setSpacing(4);
            gainRow->addWidget(new QLabel(T("Volume"), full));
            row.gain = new QSlider(Qt::Horizontal, full);
            row.gain->setRange(core::kMinBackingGainDb, core::kMaxBackingGainDb);
            row.gain->setToolTip(T("Instrumental volume"));
            gainRow->addWidget(row.gain, 1);
            row.gainLabel = new QLabel(full);
            row.gainLabel->setMinimumWidth(48);
            row.gainLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
            gainRow->addWidget(row.gainLabel);
            box->addLayout(gainRow);

            auto* offsetRow = new QHBoxLayout();
            offsetRow->setSpacing(4);
            offsetRow->addWidget(new QLabel(T("Sync"), full));
            row.offset = new QDoubleSpinBox(full);
            row.offset->setRange(-600000.0, 600000.0);
            row.offset->setDecimals(1);
            row.offset->setSingleStep(10.0);
            row.offset->setSuffix(QStringLiteral(" ms"));
            row.offset->setToolTip(T("Positive: the instrumental starts later. Drag its band under the ruler to line it up "
                                     "(Shift: fine steps; double-click the band: reset)."));
            offsetRow->addWidget(row.offset, 1);
            box->addLayout(offsetRow);
            layout->addWidget(full);

            connect(row.offset, &QDoubleSpinBox::valueChanged, this, [this, index](double ms) {
                if (m_updatingBackingRow || index >= static_cast<int>(m_project.backings.size())) return;
                m_project.backings[static_cast<size_t>(index)].offsetMs = ms;
                m_pianoRoll->setBackingOffsetMs(index, ms);
                pushBackingToPlayer();
                scheduleBackingUndo();
            });
            QLabel* gainLabel = row.gainLabel;
            connect(row.gain, &QSlider::valueChanged, this, [this, index, gainLabel](int db) {
                gainLabel->setText(QString::number(db) + QStringLiteral(" dB"));
                if (m_updatingBackingRow || index >= static_cast<int>(m_project.backings.size())) return;
                m_project.backings[static_cast<size_t>(index)].gainDb = db;
                m_pianoRoll->setBackingGainDb(index, db);
                pushBackingToPlayer();
                scheduleBackingUndo();
            });
            connect(row.mute, &QPushButton::toggled, this, [this, index](bool on) {
                if (m_updatingBackingRow || index >= static_cast<int>(m_project.backings.size())) return;
                m_project.backings[static_cast<size_t>(index)].muted = on;
                applyBacking();
                scheduleBackingUndo();
            });
            connect(row.locate, &QPushButton::clicked, this, [this, index]() { locateBacking(index); });
            connect(more, &QPushButton::clicked, this, [this, more, index]() { showBackingMenu(index, more->mapToGlobal(QPoint(0, more->height()))); });
            connect(removeBtn, &QPushButton::clicked, this, [this, index]() { removeBacking(index); });
            m_backingRowWidgets.push_back(row);
        }
    }

    m_updatingBackingRow = true;
    for (size_t i = 0; i < m_backingRowWidgets.size(); ++i) {
        const core::BackingTrack& b = m_project.backings[i];
        const BackingRow& row = m_backingRowWidgets[i];
        const bool loading = m_backings.loading(b.path);
        const bool usable = m_backings.has(b.path);
        const bool missing = !usable && !loading;
        QString name = fileNameOf(b.path);
        if (loading) name += QStringLiteral("  ") + T("(loading...)");
        else if (missing) name += QStringLiteral("  ") + T("(not found)");
        row.name->setText(name);
        row.name->setToolTip(QString::fromStdString(b.path));
        row.name->setStyleSheet(missing ? QStringLiteral("color:#d9534f;") : QString());
        row.locate->setVisible(missing);
        row.mute->setChecked(b.muted);
        row.gain->setValue(static_cast<int>(std::lround(b.gainDb)));
        row.gainLabel->setText(QString::number(static_cast<int>(std::lround(b.gainDb))) + QStringLiteral(" dB"));
        row.offset->setValue(b.offsetMs);
        row.gain->setEnabled(usable);
        row.offset->setEnabled(usable);
        row.mute->setEnabled(usable);
    }
    m_updatingBackingRow = false;
}

} // namespace utau::ui

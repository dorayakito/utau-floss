// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/MainWindow.hpp"
#include "ui/AutoOtoAligner.hpp"
#include "ui/AutoOtoDialog.hpp"
#include "ui/AutoPitchDialog.hpp"
#include "ui/FeatureManager.hpp"
#include "ui/FeaturesDialog.hpp"
#include "ui/HarmonyDialog.hpp"
#include "ui/PianoRollWidget.hpp"
#include "ui/Translator.hpp"

#include "core/AutoOto.hpp"
#include "core/AutoPitch.hpp"
#include "core/HarmonyGenerator.hpp"
#include "core/OnnxModel.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QFile>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPointer>
#include <QProgressDialog>
#include <QStatusBar>
#include <QThread>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>

namespace utau::ui {
namespace {

QString readText(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    return QString::fromUtf8(f.read(4 << 20));
}

} // namespace

void MainWindow::buildFeaturesMenu() {
    m_features = new FeatureManager(this);
    m_autoPitchModel = std::make_shared<std::unique_ptr<core::OnnxModel>>();
    m_featuresMenu = menuBar()->addMenu(T("F&eatures"));
    connect(m_features, &FeatureManager::changed, this, &MainWindow::refreshFeaturesMenu);
    connect(m_features, &FeatureManager::changed, this, &MainWindow::refreshPluginsMenu); // plugins land in plugins/
    connect(m_features, &FeatureManager::changed, this, [this]() { // hifisampler, the chosen resampler, came or went
        if (m_settings.resamplerMode == 5 && m_features->isInstalled("hifisampler") != (m_hifisampler != nullptr)) applySettings();
    });
    refreshFeaturesMenu();
}

void MainWindow::refreshFeaturesMenu() {
    if (!m_featuresMenu) return;
    m_featuresMenu->clear();
    m_featuresMenu->addAction(T("Manage Features..."), this, [this]() {
        FeaturesDialog dlg(m_features, this);
        dlg.exec();
    });
    m_featuresMenu->addSeparator();
    bool any = false;
    if (m_features->isInstalled("autooto")) {
        m_featuresMenu->addAction(T("Auto oto..."), this, &MainWindow::runAutoOto);
        m_featuresMenu->addSeparator();
        any = true;
    }
    if (m_features->isInstalled("harmony")) {
        m_featuresMenu->addAction(T("Harmony Generator..."), this, &MainWindow::runHarmonyGenerator);
        any = true;
    }
    if (m_features->isInstalled("autopitch") && m_features->isInstalled("onnxruntime")) {
        m_featuresMenu->addAction(T("AutoPitch..."), this, &MainWindow::runAutoPitch);
        any = true;
    }
    if (!any) {
        QAction* hint = m_featuresMenu->addAction(T("(Turn features on in Manage Features)"));
        hint->setEnabled(false);
    }
}

void MainWindow::runHarmonyGenerator() {
    syncActiveTrackFromRoll();
    const core::Track base = m_project.activeTrack();
    std::vector<std::pair<int, int>> toneDur;
    for (const auto& n : base.notes) {
        if (n.lyric != "R" && n.lyric != "r") toneDur.push_back({n.noteNum, n.lengthTicks});
    }
    if (toneDur.empty()) {
        statusBar()->showMessage(T("No notes for the harmony generator."));
        return;
    }
    const auto keys = core::harmony::detectKeys(toneDur, 1);
    const auto& sel = m_pianoRoll->selectedNoteIds();
    HarmonyDialog dlg(keys.empty() ? core::harmony::KeyEstimate{} : keys.front(), !sel.empty(), this);
    if (dlg.exec() != QDialog::Accepted) return;
    const core::harmony::Options opts = dlg.options();
    const auto result = core::harmony::generate(base.notes, std::vector<int>(sel.begin(), sel.end()), opts);

    const double gain = std::pow(10.0, opts.harmonyVolumeDb / 20.0);
    int added = 0;
    for (const auto& voice : result.voices) {
        if (voice.notes.empty()) continue;
        core::Track t;
        t.id = static_cast<int>(m_project.tracks.size()) + 1;
        t.name = base.name + " - " + T(voice.label.c_str()).toStdString();
        t.color = base.color;
        t.pan = base.pan;
        t.volume = base.volume * gain;
        t.globalFlags = base.globalFlags;
        int id = 1;
        for (auto n : voice.notes) {
            n.id = id++;
            t.notes.push_back(std::move(n));
        }
        m_project.tracks.push_back(std::move(t));
        ++added;
    }
    if (added == 0) {
        statusBar()->showMessage(T("The harmony generator found no notes to harmonize."));
        return;
    }
    refreshLayersList();
    updateGhostTracks();
    pushUndoSnapshot();
    static const char* names[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    statusBar()->showMessage(T("%1 harmony layer(s) added (key: %2 %3).")
                                 .arg(added)
                                 .arg(names[result.keyIndex % 12])
                                 .arg(result.minor ? T("minor") : T("major")));
}

void MainWindow::runAutoOto() {
    if (m_autoOtoRunning) return;
    const QString root = QString::fromStdString(m_voicebank.rootDir);
    // the aligner is offered only when the toolkit is installed and answers
    const QString mvt = m_features->isInstalled("mvt") ? findMvt() : QString();
    const std::vector<AlignLanguage> languages = mvt.isEmpty() ? std::vector<AlignLanguage>{} : alignLanguages(mvt);
    AutoOtoDialog dlg(root, languages, this);
    if (dlg.exec() != QDialog::Accepted) return;
    const QString folder = dlg.folder();
    if (folder.isEmpty()) return;
    const core::autooto::Settings settings = dlg.settings();
    const bool replace = dlg.replaceExisting();
    const bool aligner = dlg.useAligner();
    const QString language = dlg.alignLanguage();
    const QString model = dlg.alignModel();

    m_autoOtoRunning = true;
    QPointer<QProgressDialog> progress = new QProgressDialog(T("Making oto entries..."), QString(), 0, 0, this);
    progress->setWindowModality(Qt::WindowModal);
    progress->setMinimumDuration(300);
    progress->setAttribute(Qt::WA_DeleteOnClose);

    auto report = std::make_shared<core::autooto::Report>();
    const std::string dir = folder.toStdString();
    QThread* worker = QThread::create([report, dir, settings, replace, aligner, mvt, language, model]() {
        core::autooto::AlignedTimings aligned;
        const core::autooto::AlignedTimings* timings = nullptr;
        if (aligner) {
            std::vector<std::string> skipped;
            const auto recordings = core::autooto::findRecordings(dir, skipped);
            if (!recordings.empty()) {
                const std::string why = alignRecordings(mvt, recordings, model, language, aligned);
                if (!why.empty()) {
                    report->error = why;
                    return;
                }
                timings = &aligned;
            }
        }
        *report = core::autooto::generateFolder(dir, settings, replace, timings);
    });
    QPointer<MainWindow> self(this);
    connect(worker, &QThread::finished, this, [self, worker, report, progress, root]() {
        worker->deleteLater();
        if (progress) progress->close();
        if (!self) return;
        self->m_autoOtoRunning = false;
        if (!report->error.empty()) {
            QMessageBox::warning(self, T("Auto oto"), QString::fromStdString(report->error));
            return;
        }
        // reload the voicebank so the oto editor and the piano roll show the new entries
        if (!root.isEmpty()) self->loadVoicebankDirectory(root);
        QString message = T("Auto oto wrote %1 entries for %2 recording(s); %3 left out.")
                              .arg(report->entries)
                              .arg(report->files)
                              .arg(report->skipped.size());
        self->statusBar()->showMessage(message);
        if (!report->skipped.empty()) {
            QStringList lines;
            for (size_t i = 0; i < report->skipped.size() && i < 20; ++i) {
                lines << QString::fromStdString(report->skipped[i]);
            }
            QMessageBox::information(self, T("Auto oto"), message + "\n\n" + lines.join("\n"));
        }
    });
    worker->start();
    progress->show();
}

void MainWindow::runAutoPitch() {
    if (m_autoPitchRunning) return;
    const FeatureInfo* runtime = m_features->find("onnxruntime");
    if (!runtime || !m_features->isInstalled("autopitch") || !m_features->isInstalled("onnxruntime")) {
        statusBar()->showMessage(T("Install AutoPitch in Features first."));
        return;
    }
    if (!m_mode2Check->isChecked()) {
        // The model draws its curve on top of Mode2's default portamento.
        if (QMessageBox::question(this, T("AutoPitch"),
                                  T("AutoPitch is made for Mode2: it adds to the automatic portamento between "
                                    "notes. Turn Mode2 on now?")) == QMessageBox::Yes) {
            m_mode2Check->setChecked(true);
        }
    }
    const QString lib = m_features->installDir("onnxruntime") + "/" + runtime->library;
    const QString dir = m_features->installDir("autopitch");
    core::autopitch::Config cfg;
    std::string error;
    if (!core::autopitch::parseConfig(readText(dir + "/autopitch.onnx.config.json").toStdString(),
                                      readText(dir + "/autopitch.onnx.vocab.json").toStdString(), cfg, error)) {
        QMessageBox::warning(this, T("AutoPitch"), QString::fromStdString(error));
        return;
    }

    const std::vector<core::Note> notes = m_pianoRoll->notes();
    const double tempo = m_project.tempo;

    m_autoPitchRunning = true;
    QPointer<QProgressDialog> progress = new QProgressDialog(T("AutoPitch is drawing the pitch curve..."), QString(), 0, 0, this);
    progress->setWindowModality(Qt::WindowModal);
    progress->setMinimumDuration(300);
    progress->setAttribute(Qt::WA_DeleteOnClose);

    struct Job {
        core::autopitch::Curve curve;
        std::string error;
        bool ok = false;
    };
    auto job = std::make_shared<Job>();
    auto model = m_autoPitchModel;
    const std::string modelPath = (dir + "/autopitch.onnx").toStdString();
    const std::string libPath = lib.toStdString();
    QThread* worker = QThread::create([job, model, modelPath, libPath, notes, tempo, cfg]() mutable {
        if (!*model) {
            *model = core::OnnxModel::load(libPath, modelPath, job->error);
            if (!*model) return;
        }
        core::OnnxModel& m = **model;
        const std::string classInput = m.hasInput("phoneme_class_ids") ? "phoneme_class_ids" : "lyric_ids";
        auto runner = [&m, classInput](const std::vector<float>& f, const std::vector<std::int64_t>& ids, int ch,
                                       int len, std::vector<float>& out, std::string& err) {
            std::vector<core::OnnxModel::Input> in;
            in.push_back({"features", {1, ch, len}, f, {}});
            if (!ids.empty() && m.hasInput(classInput)) in.push_back({classInput, {1, len}, {}, ids});
            return m.run(in, "pitd_base_residual", out, err);
        };
        // Always the whole layer: the notes around a selection give it its context, and the scope
        // can then be changed in the dialog without running the model again.
        job->ok = core::autopitch::predict(notes, {}, tempo, cfg, runner, job->curve, job->error);
    });
    QPointer<MainWindow> self(this);
    connect(worker, &QThread::finished, this, [self, worker, job, progress, tempo]() {
        worker->deleteLater();
        if (progress) progress->close();
        if (!self) return;
        self->m_autoPitchRunning = false;
        if (!job->ok) {
            QMessageBox::warning(self, T("AutoPitch"), QString::fromStdString(job->error));
            return;
        }
        self->refineAutoPitch(job->curve, tempo);
    });
    worker->start();
    progress->show();
}

void MainWindow::refineAutoPitch(const core::autopitch::Curve& curve, double tempo) {
    const std::vector<core::Note> original = m_pianoRoll->notes();
    const auto& selSet = m_pianoRoll->selectedNoteIds();
    const std::vector<int> selected(selSet.begin(), selSet.end());
    const int originalPlayhead = m_pianoRoll->playheadTick();
    if (m_playing) haltPlayback();

    AutoPitchDialog dlg(static_cast<int>(selected.size()), this);
    int changed = 0;
    const auto preview = [&]() {
        auto notes = original;
        const auto shaped = core::autopitch::shapeCurve(curve, original, tempo, dlg.shape());
        changed = core::autopitch::applyToNotes(notes, shaped, tempo, dlg.onlySelected() ? selected : std::vector<int>{});
        m_pianoRoll->replaceNotes(std::move(notes));
    };
    // Plays from the playhead when it is over the notes being changed, else from the first one.
    const auto play = [&]() {
        int from = std::numeric_limits<int>::max(), to = 0;
        for (const auto& n : original) {
            if (n.lyric == "R" || n.lyric == "r") continue;
            if (dlg.onlySelected() && !std::binary_search(selected.begin(), selected.end(), n.id)) continue;
            from = std::min(from, n.startTick);
            to = std::max(to, n.startTick + n.lengthTicks);
        }
        if (m_playing) haltPlayback();
        m_pianoRoll->setPlayheadTick(originalPlayhead >= from && originalPlayhead < to ? originalPlayhead : from);
        onPlayToggle();
        dlg.setPlaying(m_playing);
    };
    // What is playing was rendered from the old curve: start over once the slider rests.
    QTimer replay;
    replay.setSingleShot(true);
    replay.setInterval(350);
    connect(&replay, &QTimer::timeout, &dlg, [&]() { if (m_playing) play(); });
    connect(&dlg, &AutoPitchDialog::shapeChanged, &dlg, [&]() {
        preview();
        if (m_playing) replay.start();
    });
    connect(&dlg, &AutoPitchDialog::listenClicked, &dlg, [&]() {
        if (!m_playing) return play();
        haltPlayback();
        dlg.setPlaying(false);
    });
    connect(m_playTimer, &QTimer::timeout, &dlg, [&]() { dlg.setPlaying(m_playing); }); // reached the end

    preview();
    const bool accepted = dlg.exec() == QDialog::Accepted;
    replay.stop();
    if (m_playing) haltPlayback();
    m_pianoRoll->setPlayheadTick(originalPlayhead);
    if (!accepted) {
        m_pianoRoll->replaceNotes(original);
        syncActiveTrackFromRoll(); // listening and autosave copy the preview into the project
        return;
    }
    dlg.saveShape();
    onNotesChanged();
    statusBar()->showMessage(T("AutoPitch drew the pitch of %1 note(s).").arg(changed));
}

} // namespace utau::ui

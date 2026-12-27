// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/mainwindow/MainWindow.hpp"
#include "ui/app/PhoneSupport.hpp"
#include "ui/dialogs/AutoPitchDialog.hpp"
#include "ui/app/FeatureManager.hpp"
#include "ui/dialogs/FeaturesDialog.hpp"
#include "ui/dialogs/ResamplersDialog.hpp"
#include "ui/dialogs/HarmonyDialog.hpp"
#include "ui/pianoroll/PianoRollWidget.hpp"
#include "ui/app/Translator.hpp"

#include "core/tools/AutoPitch.hpp"
#include "core/tools/HarmonyGenerator.hpp"
#include "core/tools/OnnxModel.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPointer>
#include <QProgressDialog>
#include <QStandardPaths>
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
        if (m_settings.resamplerMode == 6 && neuralResamplerReady() != m_neuralInUse) applySettings(); // it or a model came or went
        syncInstalledTools();
    });
    connect(m_features, &FeatureManager::finished, this, [this](const QString& id, bool ok, const QString&) {
        // An installed resampler joins the list at once; it is chosen with Use.
        const FeatureInfo* f = m_features->find(id);
        if (!ok || !f || f->kind != "resampler") return;
        const QString path = m_features->executablePath(id);
        if (!path.isEmpty() && !m_settings.externalResamplers.contains(path)) {
            m_settings.externalResamplers << path;
            m_settings.save();
            refreshResamplerCombo();
        }
    });
    refreshFeaturesMenu();
}

void MainWindow::openResamplersDialog() {
    openFeaturesDialog(FeaturesDialog::ResamplersTab);
}

void MainWindow::openFeaturesDialog(int tab) {
    FeaturesDialog dlg(m_features, this);
    dlg.showTab(static_cast<FeaturesDialog::Tab>(tab));
    connect(&dlg, &FeaturesDialog::useRequested, this, [this](const QString& id) {
        const FeatureInfo* f = m_features->find(id);
        const QString path = m_features->executablePath(id);
        if (!f || path.isEmpty()) return;
        if (f->kind == "wavtool") {
            m_settings.wavtoolMode = 1;
            m_settings.externalWavtoolPath = path;
            statusBar()->showMessage(T("Wavtool: %1").arg(f->name), 4000);
        } else {
            if (!m_settings.externalResamplers.contains(path)) m_settings.externalResamplers << path;
            m_settings.resamplerMode = 2;
            m_settings.externalResamplerPath = path;
            statusBar()->showMessage(T("Resampler: %1").arg(f->name), 4000);
        }
        m_settings.save();
        applySettings();
        refreshResamplerCombo();
    });
    dlg.exec();
}

void MainWindow::syncInstalledTools() {
    // Resamplers and wavtools that were removed leave the lists, and the choice falls back to the built-in ones.
    const QString root = QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/features") + "/";
    const auto gone = [&](const QString& path) { return QDir::cleanPath(path).startsWith(root) && !QFileInfo::exists(path); };
    bool changed = false;
    for (qsizetype i = m_settings.externalResamplers.size() - 1; i >= 0; --i) {
        if (gone(m_settings.externalResamplers[i])) {
            m_settings.externalResamplers.removeAt(i);
            changed = true;
        }
    }
    if (m_settings.resamplerMode == 2 && gone(m_settings.externalResamplerPath)) {
        m_settings.resamplerMode = 0;
        m_settings.externalResamplerPath.clear();
        changed = true;
    }
    if (m_settings.wavtoolMode == 1 && gone(m_settings.externalWavtoolPath)) {
        m_settings.wavtoolMode = 0;
        m_settings.externalWavtoolPath.clear();
        changed = true;
    }
    if (!changed) return;
    m_settings.save();
    applySettings();
    refreshResamplerCombo();
}

void MainWindow::refreshFeaturesMenu() {
    if (!m_featuresMenu) return;
    m_featuresMenu->clear();
    m_featuresMenu->addAction(T("Manage Features..."), this, [this]() { openFeaturesDialog(FeaturesDialog::FeaturesTab); });
    if (!phoneUi()) m_featuresMenu->addAction(T("Resamplers and Wavtools..."), this, &MainWindow::openResamplersDialog);
    m_featuresMenu->addSeparator();
    bool any = false;
    if (m_features->isInstalled("harmony")) {
        m_featuresMenu->addAction(T("Harmony Generator..."), this, &MainWindow::runHarmonyGenerator);
        any = true;
    }
    if (m_features->isInstalled("autopitch") && m_features->isInstalled("onnxruntime")) {
        m_featuresMenu->addAction(T("AutoPitch..."), this, &MainWindow::runAutoPitch);
        any = true;
    }
    if (m_features->isInstalled("showcase")) {
        m_featuresMenu->addAction(T("Show&case (Video for TikTok, YouTube)..."), this, &MainWindow::onShowcase);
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
        t.id = 1; // one no other layer has: its effects and its place in the mix go by it
        for (const auto& other : m_project.tracks) t.id = std::max(t.id, other.id + 1);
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

void MainWindow::runAutoPitch() {
    if (m_autoPitchDialog) { // one at a time; the open window draws its own curves
        m_autoPitchDialog->raise();
        m_autoPitchDialog->activateWindow();
        return;
    }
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
    const std::vector<core::Note> notes = m_pianoRoll->notes();
    const core::TempoMap tempo = core::tempoMapOf(m_project); // the notes keep their seconds through the changes

    QPointer<QProgressDialog> progress = new QProgressDialog(T("AutoPitch is drawing the pitch curve..."), QString(), 0, 0, this);
    progress->setWindowModality(Qt::WindowModal);
    progress->setMinimumDuration(300);
    progress->setAttribute(Qt::WA_DeleteOnClose);
    drawAutoPitch(notes, tempo, AutoPitchDialog::savedTake(),
                  [this, progress, tempo](const core::autopitch::Curve& curve, const std::string& error) {
        if (progress) progress->close();
        if (!error.empty()) {
            QMessageBox::warning(this, T("AutoPitch"), QString::fromStdString(error));
            return;
        }
        refineAutoPitch(curve, tempo);
    });
    if (m_autoPitchRunning && progress) progress->show();
}

void MainWindow::drawAutoPitch(const std::vector<core::Note>& notes, const core::TempoMap& tempo, const core::autopitch::Take& take,
                               std::function<void(const core::autopitch::Curve&, const std::string&)> done) {
    const FeatureInfo* runtime = m_features->find("onnxruntime");
    const QString dir = m_features->installDir("autopitch");
    core::autopitch::Config cfg;
    std::string error;
    if (!runtime) error = "ONNX Runtime not found";
    if (!error.empty() ||
        !core::autopitch::parseConfig(readText(dir + "/autopitch.onnx.config.json").toStdString(),
                                      readText(dir + "/autopitch.onnx.vocab.json").toStdString(), cfg, error)) {
        done({}, error);
        return;
    }
    m_autoPitchRunning = true;

    struct Job {
        core::autopitch::Curve curve;
        std::string error;
        bool ok = false;
    };
    auto job = std::make_shared<Job>();
    auto model = m_autoPitchModel;
    const std::string modelPath = (dir + "/autopitch.onnx").toStdString();
    const std::string libPath = (m_features->installDir("onnxruntime") + "/" + runtime->library).toStdString();
    QThread* worker = QThread::create([job, model, modelPath, libPath, notes, tempo, cfg, take]() {
        if (!*model) {
            *model = core::OnnxModel::load(libPath, modelPath, job->error);
            if (!*model) return;
        }
        core::OnnxModel& m = **model;
        const std::string classInput = m.hasInput("phoneme_class_ids") ? "phoneme_class_ids" : "lyric_ids";
        auto runner = [&m, classInput](const std::vector<float>& f, const std::vector<std::int64_t>& ids, int ch,
                                       int len, std::vector<float>& out, std::string& err) {
            std::vector<core::OnnxModel::Input> in;
            in.push_back({"features", {1, ch, len}, f, {}, {}});
            if (!ids.empty() && m.hasInput(classInput)) in.push_back({classInput, {1, len}, {}, ids, {}});
            return m.run(in, "pitd_base_residual", out, err);
        };
        // Always the whole layer: the notes around a selection give it its context, and the scope
        // can then be changed in the dialog without running the model again.
        job->ok = core::autopitch::predictTake(notes, tempo, cfg, take, runner, job->curve, job->error);
    });
    QPointer<MainWindow> self(this);
    connect(worker, &QThread::finished, this, [self, worker, job, done = std::move(done)]() {
        worker->deleteLater();
        if (!self) return;
        self->m_autoPitchRunning = false;
        if (!job->ok && job->error.empty()) job->error = "unknown error";
        done(job->curve, job->ok ? std::string() : job->error);
    });
    worker->start();
}

void MainWindow::refineAutoPitch(const core::autopitch::Curve& curve, const core::TempoMap& tempo) {
    // The window stays in front without blocking: the piano roll can be played, scrolled and edited
    // while the sliders are moved. Its state lives here, for as long as the window is open.
    struct State {
        core::autopitch::Curve curve;
        core::TempoMap tempo;
        std::vector<core::Note> original; ///< The notes before AutoPitch, given back by Cancel
        std::vector<core::Note> base;     ///< What the curve is applied to: the original, or the user's later edits
        std::vector<core::Note> shown;    ///< The last preview put on the roll
        std::vector<int> selected;
        int track = 0;
        int changed = 0;
        bool edited = false;              ///< The notes were edited by hand while the window was open
        QTimer replay;
        QTimer redraw;                    ///< Asks the model again once the take rests
        core::autopitch::Take drawn;      ///< The take `curve` was drawn with
    };
    auto st = std::make_shared<State>();
    st->curve = curve;
    st->tempo = tempo;
    st->original = m_pianoRoll->notes();
    st->base = st->original;
    const auto& selSet = m_pianoRoll->selectedNoteIds();
    st->selected.assign(selSet.begin(), selSet.end());
    st->track = m_project.activeTrackIndex;

    auto* dlg = new AutoPitchDialog(static_cast<int>(st->selected.size()), this);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    dlg->setWindowModality(Qt::NonModal);
    dlg->setWindowFlag(Qt::Tool); // above the main window, out of the way of the dock
    m_autoPitchDialog = dlg;
    st->drawn = dlg->take(); // the saved one, which runAutoPitch has just used

    // Notes changed by hand since the last preview become what the curve is drawn on.
    const auto takeEdits = [this, st]() {
        if (m_project.activeTrackIndex != st->track) return false; // another layer is being edited now
        if (m_pianoRoll->notes() != st->shown && !st->shown.empty()) {
            st->base = m_pianoRoll->notes();
            st->edited = true;
        }
        return true;
    };
    const auto preview = [this, st, dlg, takeEdits]() {
        if (!takeEdits()) return;
        auto notes = st->base;
        const auto shaped = core::autopitch::shapeCurve(st->curve, st->base, st->tempo, dlg->shape());
        st->changed = core::autopitch::applyToNotes(notes, shaped, st->tempo, dlg->onlySelected() ? st->selected : std::vector<int>{});
        st->shown = notes;
        m_pianoRoll->replaceNotes(std::move(notes));
    };
    // Plays from the playhead when it is over the notes being changed, else from the first one.
    const auto play = [this, st, dlg]() {
        int from = std::numeric_limits<int>::max(), to = 0;
        for (const auto& n : st->base) {
            if (n.lyric == "R" || n.lyric == "r") continue;
            if (dlg->onlySelected() && !std::binary_search(st->selected.begin(), st->selected.end(), n.id)) continue;
            from = std::min(from, n.startTick);
            to = std::max(to, n.startTick + n.lengthTicks);
        }
        if (m_playing) haltPlayback();
        const int head = m_pianoRoll->playheadTick();
        if (from != std::numeric_limits<int>::max()) m_pianoRoll->setPlayheadTick(head >= from && head < to ? head : from);
        onPlayToggle();
        dlg->setPlaying(m_playing);
    };
    // What is playing was rendered from the old curve: start over once the slider rests.
    st->replay.setSingleShot(true);
    st->replay.setInterval(350);
    connect(&st->replay, &QTimer::timeout, dlg, [this, play]() { if (m_playing) play(); });
    connect(dlg, &AutoPitchDialog::shapeChanged, dlg, [this, st, preview]() {
        preview();
        if (m_playing) st->replay.start();
    });
    // A new take needs the model. One run at a time: what changed meanwhile is drawn right after.
    st->redraw.setSingleShot(true);
    st->redraw.setInterval(120);
    connect(dlg, &AutoPitchDialog::takeChanged, dlg, [st, dlg]() {
        dlg->setDrawing(true);
        st->redraw.start();
    });
    connect(&st->redraw, &QTimer::timeout, dlg, [this, st, dlg, takeEdits]() {
        if (m_autoPitchRunning) return st->redraw.start();
        const core::autopitch::Take take = dlg->take();
        if (take == st->drawn) return dlg->setDrawing(false); // moved and brought back
        takeEdits();
        drawAutoPitch(st->base, st->tempo, take,
                      [this, st, take, open = QPointer<AutoPitchDialog>(dlg)](const core::autopitch::Curve& curve, const std::string& error) {
            if (!open || !open->isVisible()) return; // closed while the model was drawing
            if (error.empty()) {
                st->curve = curve;
                st->drawn = take;
                emit open->shapeChanged();
            } else {
                statusBar()->showMessage(T("AutoPitch could not redraw the curve: %1").arg(QString::fromStdString(error)));
                if (open->take() == take) open->setTake(st->drawn); // the window tells what is on the roll
            }
            if (open->take() == st->drawn) {
                st->redraw.stop();
                open->setDrawing(false);
            }
        });
    });
    connect(dlg, &AutoPitchDialog::listenClicked, dlg, [this, dlg, play]() {
        if (!m_playing) return play();
        haltPlayback();
        dlg->setPlaying(false);
    });
    connect(m_playTimer, &QTimer::timeout, dlg, [this, dlg]() { dlg->setPlaying(m_playing); });
    connect(dlg, &QDialog::finished, this, [this, st, dlg](int result) {
        st->replay.stop();
        st->redraw.stop();
        if (m_playing) haltPlayback();
        const bool sameLayer = m_project.activeTrackIndex == st->track;
        if (result != QDialog::Accepted) {
            // Cancel takes the curve away; edits made by hand meanwhile stay.
            if (sameLayer) {
                m_pianoRoll->replaceNotes(st->edited ? st->base : st->original);
                syncActiveTrackFromRoll(); // listening and autosave copy the preview into the project
            }
            return;
        }
        if (!sameLayer) return;
        dlg->saveShape();
        onNotesChanged();
        statusBar()->showMessage(T("AutoPitch drew the pitch of %1 note(s).").arg(st->changed));
    });

    preview();
    dlg->show();
}

} // namespace utau::ui

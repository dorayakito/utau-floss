// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// "Convert to vocal arrangement": an imported recording becomes a layer of notes with its pitch curve.
// GAME (or SOME) finds the notes, RMVPE the pitch; all of them come from the Features window.
#include "ui/mainwindow/MainWindow.hpp"
#include "ui/app/FeatureManager.hpp"
#include "ui/pianoroll/PianoRollWidget.hpp"
#include "ui/app/Translator.hpp"

#include "audio/analysis/VocalTranscriber.hpp"
#include "core/tools/AutoPitch.hpp"
#include "core/lyrics/ReferenceNotes.hpp"
#include "core/model/TempoMap.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QStandardItemModel>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointer>
#include <QProgressDialog>
#include <QPushButton>
#include <QStatusBar>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>

#include <atomic>
#include <filesystem>
#include <memory>
#include <mutex>

namespace utau::ui {

namespace {

QString megabytes(qint64 bytes) { return QString::number(std::max<qint64>(1, bytes / (1024 * 1024))); }

/// The choices before a conversion.
class TranscribeDialog : public QDialog {
public:
    TranscribeDialog(const QString& fileName, bool hasGame, bool hasSome, bool hasRmvpe, const QStringList& languages,
                     QWidget* parent)
        : QDialog(parent) {
        setWindowTitle(T("Convert to vocal arrangement"));
        auto* col = new QVBoxLayout(this);
        auto* intro = new QLabel(T("<b>%1</b> becomes notes and a pitch curve on a layer. A clean vocal, without the "
                                   "instrumental, gives the best result.").arg(fileName.toHtmlEscaped()),
                                 this);
        intro->setWordWrap(true);
        col->addWidget(intro);
        auto* form = new QFormLayout();
        m_engine = new QComboBox(this);
        m_engine->addItem(T("GAME (recommended)"));
        m_engine->addItem(T("SOME (older)"));
        m_engine->setCurrentIndex(hasGame ? 0 : 1);
        setItemEnabled(0, hasGame);
        setItemEnabled(1, hasSome);
        form->addRow(T("Model"), m_engine);
        m_language = new QComboBox(this);
        m_language->addItem(T("Any"), QString());
        for (const QString& code : languages) m_language->addItem(languageName(code), code);
        form->addRow(T("Language"), m_language);
        m_destination = new QComboBox(this);
        m_destination->addItem(T("A new layer"));
        m_destination->addItem(T("Replace the active layer"));
        form->addRow(T("Put the notes in"), m_destination);
        m_snap = new QComboBox(this);
        m_snap->addItem(T("Off (as sung)"), 0);
        m_snap->addItem(QStringLiteral("1/32"), 60);
        m_snap->addItem(QStringLiteral("1/16"), 120);
        form->addRow(T("Snap to grid"), m_snap);
        m_lyrics = new QLineEdit(this);
        m_lyrics->setPlaceholderText(T("Optional: the lyric, one syllable per note"));
        form->addRow(T("Lyrics"), m_lyrics);
        col->addLayout(form);
        m_pitch = new QCheckBox(T("Pitch curve from the recording (RMVPE)"), this);
        m_pitch->setChecked(hasRmvpe);
        m_pitch->setEnabled(hasRmvpe);
        if (!hasRmvpe) m_pitch->setToolTip(T("Install RMVPE in Features for the pitch curve"));
        col->addWidget(m_pitch);
        m_mute = new QCheckBox(T("Mute the recording afterwards"), this);
        m_mute->setChecked(true);
        col->addWidget(m_mute);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
        buttons->button(QDialogButtonBox::Ok)->setText(T("Convert"));
        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        connect(m_engine, &QComboBox::currentIndexChanged, this, [this](int i) { m_language->setEnabled(i == 0); });
        col->addWidget(buttons);
    }

    audio::transcribe::Options options() const {
        audio::transcribe::Options o;
        o.engine = m_engine->currentIndex() == 0 ? audio::transcribe::Engine::Game : audio::transcribe::Engine::Some;
        o.language = m_language->currentData().toString().toStdString();
        o.pitchCurve = m_pitch->isChecked();
        return o;
    }
    bool replaceLayer() const { return m_destination->currentIndex() == 1; }
    int snapTicks() const { return m_snap->currentData().toInt(); }
    QString lyrics() const { return m_lyrics->text(); }
    bool muteAfter() const { return m_mute->isChecked(); }

private:
    void setItemEnabled(int index, bool on) {
        // A model that is not installed stays in the list, greyed out, so that it is clear it exists.
        if (auto* model = qobject_cast<QStandardItemModel*>(m_engine->model())) {
            if (QStandardItem* item = model->item(index)) item->setEnabled(on);
        }
    }
    static QString languageName(const QString& code) {
        if (code == QLatin1String("ja")) return T("Japanese");
        if (code == QLatin1String("en")) return T("English");
        if (code == QLatin1String("zh")) return T("Chinese (Mandarin)");
        if (code == QLatin1String("yue")) return T("Cantonese");
        return code;
    }
    QComboBox* m_engine = nullptr;
    QComboBox* m_language = nullptr;
    QComboBox* m_destination = nullptr;
    QComboBox* m_snap = nullptr;
    QLineEdit* m_lyrics = nullptr;
    QCheckBox* m_pitch = nullptr;
    QCheckBox* m_mute = nullptr;
};

} // namespace

bool MainWindow::ensureTranscriptionModels() {
    const bool runtime = m_features->isInstalled("onnxruntime");
    const bool game = m_features->isInstalled("game"), some = m_features->isInstalled("some");
    if (runtime && (game || some)) return true;
    if (m_features->isBusy()) {
        QMessageBox::information(this, T("Convert to vocal arrangement"),
                                 T("Another feature is being installed. Try again when it is done."));
        return false;
    }
    // What each choice downloads, with its dependencies.
    const auto planSize = [this](const QString& id) {
        qint64 total = 0;
        for (const QString& dep : m_features->installPlan(id)) {
            if (const FeatureInfo* f = m_features->find(dep)) total += f->size;
        }
        return total;
    };
    QMessageBox box(this);
    box.setWindowTitle(T("Convert to vocal arrangement"));
    box.setIcon(QMessageBox::Information);
    box.setText(T("Converting a recording into notes needs the GAME model, with RMVPE for the pitch curve."));
    box.setInformativeText(T("They are downloaded once from their official pages (openvpi and yxlllc) and checked "
                             "before they are installed. The models are for non-commercial use only (CC BY-NC-SA 4.0). "
                             "You can also install them later in Features > Manage Features."));
    QPushButton* installGame = box.addButton(T("Install GAME + RMVPE (%1 MB)").arg(megabytes(planSize("game"))), QMessageBox::AcceptRole);
    QPushButton* installSome = box.addButton(T("Install SOME + RMVPE (%1 MB)").arg(megabytes(planSize("some"))), QMessageBox::ActionRole);
    box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(installGame);
    installGame->setEnabled(m_features->isAvailable("game"));
    installSome->setEnabled(m_features->isAvailable("some"));
    box.exec();
    QString id;
    if (box.clickedButton() == installGame) id = QStringLiteral("game");
    else if (box.clickedButton() == installSome) id = QStringLiteral("some");
    if (id.isEmpty()) return false;

    // The download runs in the background; the conversion asks again once it is done.
    auto* progress = new QProgressDialog(T("Downloading %1...").arg(m_features->find(id)->name), T("Cancel"), 0, 1000, this);
    progress->setWindowModality(Qt::WindowModal);
    progress->setMinimumDuration(0);
    progress->setAttribute(Qt::WA_DeleteOnClose);
    auto conns = std::make_shared<QList<QMetaObject::Connection>>();
    const auto disconnectAll = [conns]() {
        for (const auto& c : *conns) QObject::disconnect(c);
    };
    *conns << connect(m_features, &FeatureManager::stateChanged, progress, [progress](const QString&, const QString& status) {
        progress->setLabelText(status);
    });
    *conns << connect(m_features, &FeatureManager::progress, progress, [this, progress](const QString& part, qint64 got, qint64 total) {
        if (const FeatureInfo* f = m_features->find(part)) progress->setLabelText(T("Downloading %1...").arg(f->name));
        progress->setValue(total > 0 ? static_cast<int>(got * 1000 / total) : 0);
    });
    *conns << connect(m_features, &FeatureManager::finished, this, [this, progress, disconnectAll](const QString&, bool ok, const QString& message) {
        disconnectAll();
        if (progress) progress->close();
        if (!ok) {
            if (!message.isEmpty()) QMessageBox::warning(this, T("Convert to vocal arrangement"), message);
            return;
        }
        statusBar()->showMessage(T("Installed. Right-click the recording again and choose Convert to vocal arrangement."), 10000);
    });
    connect(progress, &QProgressDialog::canceled, this, [this, disconnectAll]() {
        disconnectAll();
        m_features->cancel();
    });
    m_features->install(id);
    return false;
}

void MainWindow::convertBackingToNotes(int index) {
    if (m_transcribing || index < 0 || index >= static_cast<int>(m_project.backings.size())) return;
    const core::BackingTrack backing = m_project.backings[static_cast<size_t>(index)];
    const auto found = m_backingAudio.find(backing.path);
    if (found == m_backingAudio.end() || !found->second->stereo) {
        statusBar()->showMessage(T("The recording is not loaded yet."));
        return;
    }
    if (!ensureTranscriptionModels()) return;

    const FeatureInfo* runtime = m_features->find("onnxruntime");
    audio::transcribe::Models models;
    models.runtimeLib = (m_features->installDir("onnxruntime") + "/" + runtime->library).toStdString();
    if (m_features->isInstalled("game")) models.gameDir = m_features->installDir("game").toStdString();
    if (m_features->isInstalled("some")) models.someDir = m_features->installDir("some").toStdString();
    if (m_features->isInstalled("rmvpe")) models.rmvpeModel = (m_features->installDir("rmvpe") + "/rmvpe.onnx").toStdString();

    QStringList languages;
    for (const std::string& code : audio::transcribe::gameLanguages(models.gameDir)) languages << QString::fromStdString(code);
    const QString fileName = QString::fromStdString(std::filesystem::path(backing.path).filename().string());
    TranscribeDialog dlg(fileName, !models.gameDir.empty(), !models.someDir.empty(), !models.rmvpeModel.empty(), languages, this);
    if (dlg.exec() != QDialog::Accepted) return;
    const audio::transcribe::Options options = dlg.options();

    // The models take the recording in mono.
    const std::vector<float>& stereo = *found->second->stereo;
    auto mono = std::make_shared<std::vector<float>>(stereo.size() / 2);
    for (size_t i = 0; i < mono->size(); ++i) (*mono)[i] = 0.5f * (stereo[2 * i] + stereo[2 * i + 1]);

    m_transcribing = true;
    QPointer<QProgressDialog> progress = new QProgressDialog(T("Loading the model..."), T("Cancel"), 0, 1000, this);
    progress->setWindowModality(Qt::WindowModal);
    progress->setMinimumDuration(0);
    progress->setAttribute(Qt::WA_DeleteOnClose);
    struct Job {
        audio::transcribe::Result result;
        std::string error;
        bool ok = false;
        std::atomic<bool> cancel{false};
        std::atomic<int> permille{0};
        std::mutex mutex;
        std::string stage;
    };
    auto job = std::make_shared<Job>();
    connect(progress, &QProgressDialog::canceled, this, [job]() { job->cancel = true; });
    // The worker only writes numbers; a timer shows them, so no widget is touched off the main thread.
    auto* poll = new QTimer(progress);
    connect(poll, &QTimer::timeout, progress, [progress, job]() {
        if (!progress) return;
        progress->setValue(job->permille.load());
        std::lock_guard<std::mutex> lock(job->mutex);
        progress->setLabelText(T(job->stage.c_str()));
    });
    poll->start(100);

    QThread* worker = QThread::create([job, mono, models, options]() {
        job->ok = audio::transcribe::transcribe(*mono, audio::BackingAudio::kRate, models, options, job->result, job->error,
                                                [job](double fraction, const std::string& stage) {
                                                    job->permille = static_cast<int>(fraction * 1000.0);
                                                    std::lock_guard<std::mutex> lock(job->mutex);
                                                    job->stage = stage;
                                                    return !job->cancel.load();
                                                });
    });
    QPointer<MainWindow> self(this);
    const bool replace = dlg.replaceLayer();
    const int snap = dlg.snapTicks();
    const QString lyrics = dlg.lyrics();
    const bool muteAfter = dlg.muteAfter();
    connect(worker, &QThread::finished, this, [self, worker, job, progress, backing, index, replace, snap, lyrics, muteAfter, fileName]() {
        worker->deleteLater();
        if (progress) progress->close();
        if (!self) return;
        self->m_transcribing = false;
        if (!job->ok) {
            if (job->error != "cancelled") {
                QMessageBox::warning(self, T("Convert to vocal arrangement"), QCoreApplication::translate("utau", job->error.c_str()));
            }
            return;
        }
        const core::TempoMap tempo = core::tempoMapOf(self->m_project);
        const double offsetSec = backing.offsetMs / 1000.0;
        const bool withPitch = !job->result.pitchMidi.empty();
        std::vector<core::Note> notes = audio::transcribe::toNotes(job->result, tempo, offsetSec, snap, withPitch);
        if (notes.empty()) {
            QMessageBox::information(self, T("Convert to vocal arrangement"), T("No sung notes were found in %1.").arg(fileName));
            return;
        }
        const auto syllables = core::splitLyricSyllables(lyrics.toStdString());
        for (size_t i = 0; i < notes.size() && i < syllables.size(); ++i) notes[i].lyric = syllables[i];
        if (withPitch) {
            const auto curve = audio::transcribe::pitchCurve(job->result, notes, tempo, offsetSec);
            core::autopitch::applyToNotes(notes, curve, tempo, {});
        }

        self->syncActiveTrackFromRoll();
        const size_t count = notes.size();
        if (replace) {
            self->m_project.activeTrack().notes = std::move(notes);
            self->switchActiveTrack(self->m_project.activeTrackIndex);
            self->refreshLayersList();
        } else {
            core::Track t;
            int nextId = 1;
            for (const auto& tr : self->m_project.tracks) nextId = std::max(nextId, tr.id + 1);
            t.id = nextId;
            t.name = (QFileInfo(fileName).completeBaseName() + QStringLiteral(" (") + T("vocal") + QStringLiteral(")")).toStdString();
            t.color = "#8E5CE6";
            t.notes = std::move(notes);
            self->m_project.tracks.push_back(std::move(t));
            self->refreshLayersList();
            self->switchActiveTrack(static_cast<int>(self->m_project.tracks.size()) - 1);
        }
        if (muteAfter && index < static_cast<int>(self->m_project.backings.size()) &&
            self->m_project.backings[static_cast<size_t>(index)].path == backing.path) {
            self->m_project.backings[static_cast<size_t>(index)].muted = true;
            self->applyBacking();
        }
        self->pushUndoSnapshot();
        self->statusBar()->showMessage(T("%1 notes made from %2.").arg(count).arg(fileName), 8000);
    });
    worker->start();
}

} // namespace utau::ui

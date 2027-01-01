// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// MainWindow: playing, pausing, stopping and hearing one note.
#include "ui/mainwindow/MainWindow.hpp"
#include "ui/app/DiscordPresence.hpp"
#include "ui/widgets/OtoEditorWidget.hpp"
#include "ui/fx/EffectsWindow.hpp"
#include "ui/fx/Vst3Catalog.hpp"
#include "audio/resamplers/NeuralResampler.hpp"
#include "ui/app/FeatureManager.hpp"
#include "ui/app/Translator.hpp"
#include "ui/app/FileDialogs.hpp"
#include "core/model/Vibrato.hpp"
#include "core/lyrics/JapanesePhonemizer.hpp"
#include "core/formats/ProjectImport.hpp"
#include "tainah.h"
#include "ui/dialogs/ColorThemeEditor.hpp"
#include "core/system/StringUtils.hpp"
#include "core/system/UtauPlugin.hpp"
#include "ui/pianoroll/ArrangementWidget.hpp"
#include "ui/pianoroll/MinimapWidget.hpp"
#include "ui/pianoroll/PianoRollWidget.hpp"
#include "ui/pianoroll/RenderProgressOverlay.hpp"
#include "ui/widgets/MetalToolBar.hpp"
#include "ui/widgets/ToolBarControls.hpp"

#include <QFileInfo>
#include <QMessageBox>
#include <QGuiApplication>
#include <QHostAddress>
#include <QScreen>
#include <QTimer>

#include <unordered_map>
#include <unordered_set>
#include <algorithm>
#include <cmath>
#include <vector>
#include <QStatusBar>
#include <QWindow>

namespace utau::ui {

void MainWindow::onPlayToggle() {
    if (m_playing) {
        onPause();
        return;
    }

    stopAudition();
    syncActiveTrackFromRoll();
    bool hasAnyNotes = false;
    for (const auto& t : m_project.tracks) {
        if (!t.notes.empty()) {
            hasAnyNotes = true;
            break;
        }
    }
    if (!hasAnyNotes) {
        statusBar()->showMessage(T("No notes to play."));
        return;
    }

    stopRenderThread();
    audio::retryWine(); // it may have been allowed since
    syncLayerVoices(); // the singers and phonemizers the layers name, before the render reads them
    syncTrackEffects(true);
    // A loop is rendered from its start, and played from the playhead when that is inside it.
    const int head = m_pianoRoll->playheadTick();
    const bool looping = m_loopOn && m_loopTo > m_loopFrom;
    const int resume = looping && (head < m_loopFrom || head >= m_loopTo) ? m_loopFrom : head;
    m_playStartTick = looping ? m_loopFrom : head;
    m_pianoRoll->setPlayheadTick(resume);
    m_lastPlaybackTick = resume;
    pushClicksToPlayer();
    const audio::StreamSetup setup = playbackSetup(resume, looping ? m_loopFrom : 0, looping ? m_loopTo : 0,
                                                   std::exchange(m_countInNext, false) && m_settings.countIn);
    if (!m_player.startStream(audio::SynthEngine::kDefaultSampleRate, 2, setup)) {
        QMessageBox::warning(this, T("Audio Error"), T("Failed to initialize audio device (PulseAudio/PipeWire/ALSA)."));
        return;
    }

    pushBackingToPlayer(); // from the tick where this playback starts
    startLayerMix();
    m_playing = true;
    m_playKey->setIconKind(IconKey::Icon::Pause);
    m_pianoRoll->setPlaybackActive(true);
    // One playhead step per frame of the screen (60 Hz, 120 Hz...), so the motion has no beat.
    const QScreen* screen = windowHandle() ? windowHandle()->screen() : QGuiApplication::primaryScreen();
    const double hz = screen ? screen->refreshRate() : 60.0;
    m_playTimer->setInterval(std::clamp(static_cast<int>(1000.0 / std::max(30.0, hz)), 4, 16));
    m_playTimer->start();
    updateDiscord();
    if (m_settings.followPlayhead) m_pianoRoll->followPlayhead(true);
    m_renderCancel.store(false, std::memory_order_release);
    // Comparar A/B: B plays with its own resampler and project flags; A is the current choice.
    const int wantedResampler = m_voiceCompareB ? m_settings.abResamplerMode : m_settings.resamplerMode;
    if (wantedResampler != m_installedResampler) installResampler(wantedResampler);
    core::Project projSnap = m_project;
    if (m_voiceCompareB) {
        projSnap.globalFlags = m_settings.abFlags.toStdString();
        for (auto& track : projSnap.tracks) track.globalFlags = projSnap.globalFlags;
    }
    const int startTick = m_playStartTick;
    m_renderProgress.reset();
    m_renderThread = std::thread([this, projSnap, startTick]() {
        m_synth.renderLayersStreaming(
            projSnap, m_vbCache, startTick, m_renderCancel,
            [this](size_t frames, const std::vector<std::span<const float>>& voices) {
                if (!m_renderCancel.load(std::memory_order_acquire)) m_player.pushLayerSamples(frames, voices);
            },
            &m_renderProgress, [this](const core::Track& track) -> audio::VoicebankCache& { return cacheForTrack(track); });
        m_player.finishStream();
    });
    statusBar()->showMessage(T("Playing (%1)...").arg(QString::fromStdString(m_synth.resamplerName())));
}

void MainWindow::onWineChanged() {
    if (m_exporting) return; // the export's dialog tells it
    updateRenderProgress();
    showWineProblem();
}

/// Why the .exe tool does not sing, and what to do. The song stops: it would play in silence.
void MainWindow::showWineProblem() {
    const audio::WineProblem problem = audio::wineProblem();
    if (problem == audio::WineProblem::None) return;
    if (m_playing) onPause();
    QString text = T("Wine was not found. It is needed to run .exe resamplers and wavtools.");
    if (problem == audio::WineProblem::Blocked) {
        text = T("The system did not let Wine open, so the .exe resampler or wavtool could not run.");
#ifdef Q_OS_MACOS
        QString path = QFileInfo(QString::fromStdString(core::findWine())).canonicalFilePath();
        if (const int app = path.indexOf(".app/"); app >= 0) path.truncate(app + 4);
        text += "\n\n" + T("macOS blocks it because it is not signed. If you trust your copy of Wine, run this in the Terminal and press Play again:") +
                "\n\nxattr -dr com.apple.quarantine \"" + path + "\"";
#endif
    }
    if (problem == audio::WineProblem::Failed) {
        text = T("Wine opened but does not work, so the .exe resampler or wavtool could not run.");
#ifdef Q_OS_MACOS
        // Seen with Wine 11.0: it cannot prepare its folder when the system gives no name for the computer.
        if (const QString host = QSysInfo::machineHostName(); !QHostAddress(host).isNull()) {
            text += "\n\n" + T("The network name of this computer is a number (%1), and Wine may fail with that. Give it a name in the Terminal and press Play again:").arg(host) +
                    "\n\nsudo scutil --set HostName Mac";
        }
#endif
    }
    text += "\n\n" + T("Tainah and the other built-in resamplers work without Wine.");
    auto* box = new QMessageBox(QMessageBox::Warning, T("Wine"), text, QMessageBox::Ok, this);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setTextInteractionFlags(Qt::TextSelectableByMouse); // to copy the command
    box->open();
}

int MainWindow::currentPlaybackTick() const {
    const double elapsedSec = m_player.currentFrame() / std::max(1, m_player.sampleRate());
    const core::TempoMap tempo = core::tempoMapOf(m_project);
    return static_cast<int>(tempo.ticksAt(tempo.secondsAt(m_playStartTick) + elapsedSec));
}

void MainWindow::haltPlayback() {
    stopAudition();
    m_playing = false;
    m_playKey->setIconKind(IconKey::Icon::Play);
    m_pianoRoll->setPlaybackActive(false);
    m_playTimer->stop();
    updateDiscord();
    stopRenderThread();
    m_player.stop();
    m_renderBarHideTimer->stop();
    m_renderOverlay->hide();
    m_renderProgress.reset();
    resumeWork();
    updateSingerLook(); // back to the selected note
}

void MainWindow::onPause() {
    if (!m_playing) return;
    const int tick = currentPlaybackTick(); // read before the device is stopped
    haltPlayback();
    m_playStartTick = tick;
    m_pianoRoll->setPlayheadTick(tick);
    const double sec = core::tempoMapOf(m_project).secondsAt(tick);
    statusBar()->showMessage(T("Paused at %1:%2")
                                 .arg(static_cast<int>(sec) / 60)
                                 .arg(QString::number(std::fmod(sec, 60.0), 'f', 2).rightJustified(5, '0')));
}

void MainWindow::onStop() {
    haltPlayback();
    m_playStartTick = 0;
    m_pianoRoll->setPlayheadTick(0);
    if (m_settings.followPlayhead) m_pianoRoll->followPlayhead(true);
    statusBar()->showMessage(T("Stopped."));
}

void MainWindow::onPlaybackTick() {
    if (!m_player.isPlaying()) {
        onStop();
        return;
    }
    updateLayerMix(); // whatever changed it: a knob, a button, undo
    pushBackingToPlayer(); // a solo silences the instrumentals
    updateRenderProgress();
    const int tick = currentPlaybackTick();
    m_pianoRoll->setPlayheadTick(tick);
    // Back at the loop's start the view has to jump there, not only follow on.
    const bool wrapped = tick < std::exchange(m_lastPlaybackTick, tick);
    if (m_settings.followPlayhead && !m_minimap->isDragging() && !m_arrangement->isDragging()) m_pianoRoll->followPlayhead(wrapped);
    m_arrangement->syncWithRoll();
    m_minimap->syncWithRoll(); // now, so that both are drawn in the same frame
    updateSingerLook();
}

void MainWindow::onNoteAuditionRequested(const core::Note& note) {
    if (m_playing || !m_settings.auditionOnClick) return;
    if (note.lyric == "R" || note.lyric == "r" || note.lyric.empty()) return;
    core::Note preview = note;
    if (core::isContinuationLyric(note.lyric)) {
        // Play the vowel this note is holding.
        std::vector<core::Note> sorted = m_pianoRoll->notes();
        std::stable_sort(sorted.begin(), sorted.end(),
                         [](const core::Note& a, const core::Note& b) { return a.startTick < b.startTick; });
        size_t i = 0;
        while (i < sorted.size() && sorted[i].id != note.id) ++i;
        while (core::isTiedToPrevious(sorted, i, core::tempoMapOf(m_project))) --i;
        if (i < sorted.size()) {
            const std::string vowel = core::extractTrailingVowel(sorted[i].lyric);
            preview.lyric = vowel.empty() ? sorted[i].lyric : vowel;
        }
    }
    // Held: it sounds until the button is let go (releaseHeldAudition), and a drag to another pitch
    // plays the new one.
    auditionNote(preview, kHeldAuditionMs, true);
}

void MainWindow::releaseHeldAudition() {
    if (!m_holdingAudition) return;
    m_holdingAudition = false;
    // A quick click still sounds a moment, as before.
    const int gen = ++m_auditionGeneration;
    const qint64 left = std::max<qint64>(0, kShortAuditionMs - m_auditionClock.elapsed());
    QTimer::singleShot(static_cast<int>(left), this, [this, gen]() {
        if (gen == m_auditionGeneration && !m_playing) m_player.fadeOutBuffer(60.0);
    });
}

void MainWindow::auditionNote(const core::Note& note, double maxMs, bool held) {
    if (m_playing || note.lyric == "R" || note.lyric == "r" || note.lyric.empty()) return;
    stopAudition();
    ++m_auditionGeneration;
    // Only while the button is down: a release that came first (a quick click) leaves it short.
    held = held && (QGuiApplication::mouseButtons() & Qt::LeftButton);
    if (held) {
        if (!m_holdingAudition) m_auditionClock.start();
        m_holdingAudition = true;
    }
    auto& track = m_project.activeTrack();
    core::Note sung = note;
    if (sung.phonemizer.empty()) sung.phonemizer = track.phonemizer;
    requestAudition({sung, {}, &cacheForTrack(track), maxMs, held ? maxMs : 0.0, held, m_auditionGeneration});
}

void MainWindow::requestAudition(AuditionJob job) {
    // Only what the preview reads of the project: its tempo and flags, not the notes.
    job.project = m_project;
    for (auto& t : job.project.tracks) t.notes.clear();
    if (m_settings.resamplerMode == 2) stopWork(); // an external program may not run twice at once
    std::lock_guard lock(m_auditionMutex);
    m_auditionPending = std::move(job);
    if (m_auditionRunning) return; // the worker takes it when it is done with the one it has
    if (m_auditionThread.joinable()) m_auditionThread.join(); // finished: it cleared m_auditionRunning
    m_auditionRunning = true;
    m_auditionThread = std::thread([this]() {
        for (;;) {
            AuditionJob next;
            {
                std::lock_guard lock(m_auditionMutex);
                if (!m_auditionPending) {
                    m_auditionRunning = false;
                    return;
                }
                next = std::move(*m_auditionPending);
                m_auditionPending.reset();
            }
            auto rendered = next.render ? next.render()
                                        : m_synth.renderNotePreview(next.note, next.project, *next.cache, next.maxMs, next.minMs, &m_auditionCancel);
            QMetaObject::invokeMethod(this, [this, gen = next.generation, held = next.held,
                                             samples = std::move(rendered.samples), rate = rendered.sampleRate]() mutable {
                if (m_settings.resamplerMode == 2) resumeWork();
                if (gen != m_auditionGeneration || m_playing) return; // a newer click, or the song plays
                m_player.playBuffer(std::move(samples), rate);
                // Let go before it was ready (a quick click): it still sounds only a moment.
                if (held && !m_holdingAudition) {
                    QTimer::singleShot(kShortAuditionMs, this, [this, gen]() {
                        if (gen == m_auditionGeneration && !m_playing) m_player.fadeOutBuffer(60.0);
                    });
                }
            }, Qt::QueuedConnection);
        }
    });
}

void MainWindow::waitAudition() {
    {
        std::lock_guard lock(m_auditionMutex);
        m_auditionPending.reset();
    }
    m_auditionCancel.store(true);
    if (m_auditionThread.joinable()) m_auditionThread.join();
    m_auditionCancel.store(false);
    ++m_auditionGeneration; // what it posted is not played
}

void MainWindow::onKeyAuditionRequested(int midiNote) {
    if (m_playing || !m_settings.auditionOnClick) return;
    core::Note n;
    n.noteNum = midiNote;
    n.lyric = "a";
    n.lengthTicks = 240;
    stopAudition();
    n.phonemizer = m_project.activeTrack().phonemizer;
    ++m_auditionGeneration;
    const bool held = QGuiApplication::mouseButtons() & Qt::LeftButton;
    if (held) {
        m_auditionClock.start();
        m_holdingAudition = true;
    }
    requestAudition({n, {}, &activeCache(), held ? kHeldAuditionMs : 200.0, held ? kHeldAuditionMs : 0.0, held,
                     m_auditionGeneration});
}

} // namespace utau::ui

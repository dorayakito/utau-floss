// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// The showcase: the song is rendered once (voices and instrumentals), then the showcase window
// turns it into a video.
#include "ui/mainwindow/MainWindow.hpp"

#include "audio/playback/BackingAudio.hpp"
#include "core/tools/Showcase.hpp"
#include "core/model/TempoMap.hpp"
#include "ui/dialogs/ExportProgressDialog.hpp"
#include "ui/app/FeatureManager.hpp"
#include "ui/pianoroll/PianoRollWidget.hpp"
#include "ui/app/Translator.hpp"
#include "ui/showcase/ShowcaseDialog.hpp"

#include <QCoreApplication>
#include <QFileInfo>
#include <QStandardPaths>
#include <QStatusBar>
#include <QThread>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <thread>

namespace utau::ui {

void MainWindow::onShowcase() {
    onStop();
    syncActiveTrackFromRoll();

    const core::TempoMap tempo = core::tempoMapOf(m_project);
    bool anySolo = false;
    for (const auto& t : m_project.tracks) anySolo = anySolo || t.solo;
    const auto audible = [anySolo](const core::Track& t) { return !t.muted && (!anySolo || t.solo); };

    auto source = std::make_shared<ShowcaseSource>();
    source->projectName = m_projectPath.isEmpty() ? T("Untitled") : QFileInfo(m_projectPath).completeBaseName();
    int lastEnd = 0;
    std::vector<int> sung(m_project.tracks.size(), 0);
    for (size_t i = 0; i < m_project.tracks.size(); ++i) {
        const core::Track& track = m_project.tracks[i];
        ShowcaseSource::Layer layer;
        layer.name = QString::fromStdString(track.name);
        layer.color = QColor(QString::fromStdString(track.color));
        const core::Voicebank& vb = voicebankForTrack(track);
        if (!vb.entries.empty() || !vb.rootDir.empty()) layer.singer = QString::fromStdString(vb.name);
        for (const std::string& relative : {vb.portraitPath, vb.imagePath}) {
            if (relative.empty() || vb.rootDir.empty()) continue;
            layer.portrait = QImage(QString::fromStdString((std::filesystem::path(vb.rootDir) / relative).string()));
            if (!layer.portrait.isNull()) break;
        }
        source->layers.push_back(std::move(layer));
        if (!audible(track)) continue;
        for (const core::Note& n : track.notes) {
            const std::string text = core::showcaseLyric(n.lyric);
            const std::string key = n.lyric;
            if (text.empty() && (key == "R" || key == "r" || key.empty())) continue; // rests are not drawn
            ShowcaseSource::Note note;
            note.start = tempo.secondsAt(n.startTick);
            note.end = tempo.secondsAt(n.startTick + n.lengthTicks);
            note.key = n.noteNum;
            note.lyric = QString::fromStdString(text);
            note.layer = static_cast<int>(i);
            note.tick = n.startTick;
            source->notes.push_back(std::move(note));
            lastEnd = std::max(lastEnd, n.startTick + n.lengthTicks);
            if (!text.empty()) ++sung[i];
        }
    }
    if (source->notes.empty()) {
        statusBar()->showMessage(T("No notes to show: the showcase needs a song with notes."));
        return;
    }
    std::stable_sort(source->notes.begin(), source->notes.end(),
                     [](const ShowcaseSource::Note& a, const ShowcaseSource::Note& b) { return a.start < b.start; });
    source->mainLayer = static_cast<int>(std::max_element(sung.begin(), sung.end()) - sung.begin());

    // The voices, rendered as in Export (off the UI thread, with the same progress window).
    stopWork();
    syncLayerVoices();
    syncTrackEffects(true);
    const audio::fx::EffectsForTrack effects = effectsForRender();
    m_exporting = true;
    audio::retryWine();
    ExportProgress progress;
    ExportProgressDialog dialog(progress, {T("Showcase")}, this);
    dialog.show();
    const core::Project project = m_project;
    audio::RenderResult rendered;
    std::thread worker([&]() {
        rendered = m_synth.renderProject(project, m_vbCache, 0, &progress.render, &progress.cancel,
                                         [this](const core::Track& track) -> audio::VoicebankCache& { return cacheForTrack(track); }, effects);
        progress.finished.store(true, std::memory_order_release);
    });
    while (!progress.finished.load(std::memory_order_acquire)) {
        dialog.refresh();
        QCoreApplication::processEvents(QEventLoop::AllEvents, 16);
        QThread::msleep(8);
    }
    worker.join();
    dialog.hide();
    m_exporting = false;
    resumeWork();
    updateRenderProgress();
    if (progress.cancel.load()) {
        statusBar()->showMessage(T("Showcase cancelled."));
        return;
    }
    if (audio::wineProblem() != audio::WineProblem::None) {
        showWineProblem();
        return;
    }

    // The song: voices and the instrumentals that are heard, in stereo, long enough for all of them.
    const int rate = rendered.sampleRate;
    const size_t srcCh = static_cast<size_t>(std::max(1, rendered.channels));
    size_t frames = rendered.samples.size() / srcCh;
    frames = std::max(frames, static_cast<size_t>(std::llround((tempo.secondsAt(lastEnd) + 1.5) * rate)));
    struct Mixed { const core::BackingTrack* track; std::shared_ptr<const std::vector<float>> stereo; };
    std::vector<Mixed> backings;
    if (rate == audio::BackingAudio::kRate) {
        for (size_t i = 0; i < m_project.backings.size(); ++i) {
            const core::BackingTrack& b = m_project.backings[i];
            const auto decoded = m_backings.find(b.path);
            if (b.muted || m_project.anySolo() || !decoded || !decoded->stereo) continue;
            auto stereo = decoded->stereo;
            if (const auto chain = backingChain(static_cast<int>(i))) {
                stereo = std::make_shared<const std::vector<float>>(audio::withEffects(*stereo, *chain));
            }
            backings.push_back({&b, stereo});
            const double end = b.offsetMs / 1000.0 + static_cast<double>(stereo->size() / 2) / rate;
            frames = std::max(frames, static_cast<size_t>(std::llround(std::max(0.0, end) * rate)));
        }
    }
    source->sampleRate = rate;
    source->stereo.assign(frames * 2, 0.0f);
    for (size_t f = 0; f < rendered.samples.size() / srcCh; ++f) {
        const float* in = &rendered.samples[f * srcCh];
        source->stereo[f * 2] = in[0];
        source->stereo[f * 2 + 1] = srcCh >= 2 ? in[1] : in[0];
    }
    for (const Mixed& b : backings) {
        const long long first = std::llround(-b.track->offsetMs / 1000.0 * rate);
        audio::mixBacking(source->stereo.data(), frames, *b.stereo, first,
                          static_cast<float>(std::pow(10.0, b.track->gainDb / 20.0)));
    }
    // A safety limit, not a normalizer: the sum of voices and instrumental can pass full scale.
    float peak = 0.0f;
    for (float v : source->stereo) peak = std::max(peak, std::abs(v));
    if (peak > 0.99f) {
        const float gain = 0.99f / peak;
        for (float& v : source->stereo) v *= gain;
    }
    source->mono.resize(frames);
    for (size_t f = 0; f < frames; ++f) source->mono[f] = 0.5f * (source->stereo[f * 2] + source->stereo[f * 2 + 1]);
    source->duration = static_cast<double>(frames) / rate;

    const QString folder = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation) + QLatin1Char('/') + source->projectName;
    ShowcaseDialog showcase(source, m_player, m_features->executablePath(QStringLiteral("ffmpeg")), folder, m_showcase, this);
    connect(&showcase, &ShowcaseDialog::styleChanged, this, [this, &showcase]() {
        // Part of the project, but not of its undo: Ctrl+Z on a note must not change the video.
        m_showcase = showcase.style();
        m_showcaseOwn = true;
        setDirty(true);
    });
    showcase.exec();
    m_player.stop();
}

} // namespace utau::ui

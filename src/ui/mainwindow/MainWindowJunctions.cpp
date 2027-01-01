// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// MainWindow: renders the layer in the background to draw its waveform and to listen to its junctions.
#include "ui/mainwindow/MainWindow.hpp"
#include "ui/widgets/JunctionBalloon.hpp"
#include "ui/widgets/JunctionPanel.hpp"
#include "ui/pianoroll/PianoRollWidget.hpp"
#include "ui/widgets/ToolBarControls.hpp"
#include "ui/app/Translator.hpp"

#include <QButtonGroup>
#include <QAbstractButton>
#include <QLabel>
#include <QStatusBar>
#include <QTimer>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>

#include <unordered_map>

namespace utau::ui {

namespace {

constexpr double kPeaksPerSec = 400.0;
constexpr double kBeforeSec = 0.55, kAfterSec = 0.65; ///< Heard around a junction

QString ms(double value) { return T("%1 ms").arg(std::lround(value)); }

/// Adds `clip` to `out`, with its ends faded so that it does not click.
void appendFaded(std::vector<float>& out, std::span<const float> clip) {
    const size_t fade = std::min<size_t>(clip.size() / 4, 900);
    for (size_t i = 0; i < clip.size(); ++i) {
        const size_t edge = std::min(i, clip.size() - 1 - i);
        out.push_back(edge < fade ? clip[i] * static_cast<float>(edge) / static_cast<float>(fade) : clip[i]);
    }
}

} // namespace

void MainWindow::setupJunctions() {
    m_analysisTimer = new QTimer(this);
    m_analysisTimer->setSingleShot(true);
    m_analysisTimer->setInterval(350);
    connect(m_analysisTimer, &QTimer::timeout, this, &MainWindow::startAnalysis);
    m_auditionTimer = new QTimer(this);
    m_auditionTimer->setInterval(50);
    connect(m_auditionTimer, &QTimer::timeout, this, &MainWindow::onAuditionTick);

    m_balloon = new JunctionBalloon(m_pianoRoll);
    connect(m_pianoRoll, &PianoRollWidget::viewPainted, this, &MainWindow::placeBalloon);
    connect(m_pianoRoll, &PianoRollWidget::junctionClicked, this, [this](int noteId) { selectJunction(noteId, noteId >= 0); });
    connect(m_balloon, &JunctionBalloon::loopToggled, this, [this](bool on) { on ? startLoop() : stopAudition(); });
    connect(m_balloon, &JunctionBalloon::sideChosen, this, [this]() { if (m_looping) startLoop(); });
    connect(m_junctionPanel, &JunctionPanel::itemClicked, this, [this](int noteId) {
        chooseMode(2);
        selectJunction(noteId, true);
    });
    connect(m_junctionPanel, &JunctionPanel::applyClicked, this, &MainWindow::applyJunctionFix);
    connect(m_junctionPanel, &JunctionPanel::ignoreClicked, this, &MainWindow::ignoreJunction);
    connect(m_junctionPanel, &JunctionPanel::listenClicked, this, &MainWindow::listenToJunctions);

    // The summary stays in the status bar; a message covers it for a while.
    m_statusLabel = new QLabel(this);
    m_statusLabel->setContentsMargins(10, 0, 0, 0);
    statusBar()->addWidget(m_statusLabel, 1);
    m_statusTimer = new QTimer(this);
    m_statusTimer->setSingleShot(true);
    m_statusTimer->setInterval(5000);
    connect(m_statusTimer, &QTimer::timeout, this, [this]() { if (!m_playing) statusBar()->clearMessage(); });
    connect(statusBar(), &QStatusBar::messageChanged, this, [this](const QString& text) {
        text.isEmpty() ? m_statusTimer->stop() : m_statusTimer->start();
        m_statusLabel->setVisible(text.isEmpty()); // the status bar misses it before the window is shown
    });
    m_statusLabel->setVisible(statusBar()->currentMessage().isEmpty());
}

/// Where the sound of each note begins and ends, relative to the note. Each one goes up to the middle
/// of the crossfade into the next, so that the waves of the song follow each other.
static std::unordered_map<int, PianoRollWidget::WaveReach> waveReach(const std::vector<audio::NoteTiming>& timings,
                                                                     const std::vector<core::Note>& notes, const core::TempoMap& tempo) {
    struct Sound { double begin, end; };
    std::unordered_map<int, Sound> sounds;
    for (const auto& t : timings) {
        // A note can have several samples: a transition, the note itself, an ending.
        const Sound s{t.actualStartSec + (t.prevNoteId == t.noteId ? 0.0 : t.crossfadeInSec / 2.0), t.actualEndSec};
        auto [at, added] = sounds.try_emplace(t.noteId, s);
        if (added) continue;
        at->second.begin = std::min(at->second.begin, s.begin);
        at->second.end = std::max(at->second.end, s.end);
    }
    for (const auto& t : timings) {
        for (int id : t.tiedNoteIds) { // the same sample goes on through these
            const auto note = std::find_if(notes.begin(), notes.end(), [id](const core::Note& n) { return n.id == id; });
            if (note != notes.end()) sounds[id] = {tempo.secondsAt(note->startTick), sounds[t.noteId].end};
        }
    }
    std::vector<const core::Note*> order;
    for (const auto& n : notes) if (sounds.count(n.id)) order.push_back(&n);
    std::stable_sort(order.begin(), order.end(), [](const core::Note* a, const core::Note* b) { return a->startTick < b->startTick; });
    std::unordered_map<int, PianoRollWidget::WaveReach> out;
    for (size_t i = 0; i < order.size(); ++i) {
        const core::Note& n = *order[i];
        Sound s = sounds[n.id];
        if (i + 1 < order.size()) {
            const double next = sounds[order[i + 1]->id].begin;
            if (next > s.begin) s.end = std::min(s.end, next);
        }
        const double startSec = tempo.secondsAt(n.startTick);
        const double endSec = tempo.secondsAt(n.startTick + n.lengthTicks);
        out[n.id] = {startSec - s.begin, s.end - endSec};
    }
    return out;
}

// ---------------------------------------------------------------------------
// Background work: the analysis, then the suggestion for the selected junction. One at a time, and
// never while playing, since not every resampler can do two things at once.
// ---------------------------------------------------------------------------

void MainWindow::stopWork() {
    m_workCancel.store(true);
    audio::cancelWineStart();
    if (m_workThread.joinable()) m_workThread.join();
    ++m_workId; // what it may have posted is ignored
}

void MainWindow::scheduleAnalysis() {
    m_analysisStale = true;
    m_workCancel.store(true);
    if (m_analysisTimer && !m_playing) m_analysisTimer->start();
}

void MainWindow::resumeWork() {
    if (!m_analysisTimer) return;
    if (m_analysisStale) m_analysisTimer->start();
    else if (m_selectedJunction >= 0 && !m_fix) startFix();
}

void MainWindow::startAnalysis() {
    if (m_playing || m_exporting) return; // resumeWork() comes back to it
    stopWork();
    core::Project project = m_project;
    project.activeTrack().notes = m_pianoRoll->notes();
    core::Track track = project.activeTrack();
    track.muted = track.solo = false;
    track.volume = 1.0;
    track.pan = 0.0;
    project.tracks = {std::move(track)};
    project.activeTrackIndex = 0;
    audio::VoicebankCache* cache = &activeCache();
    const bool hasVoice = !cache->isEmpty();

    m_workCancel.store(false);
    m_workThread = std::thread([this, project = std::move(project), hasVoice, cache, id = m_workId]() {
        auto result = std::make_shared<Analysis>();
        const auto& notes = project.activeTrack().notes;
        result->timings = m_synth.computeNoteTimings(project, core::withLayerPhonemizer(notes, project.activeTrack()), *cache, true);
        constexpr int kRate = audio::SynthEngine::kDefaultSampleRate;
        // The waveform is shown as it is rendered, a few times a second: with a slow resampler the
        // whole layer takes a while, and the notes near the change are what one looks at.
        const auto timings = std::make_shared<const std::vector<audio::NoteTiming>>(result->timings);
        auto lastPost = std::chrono::steady_clock::now();
        m_synth.renderProjectStreaming(project, *cache, 0, m_workCancel, [&](std::vector<float>&& stereo) {
            for (size_t i = 0; i + 1 < stereo.size(); i += 2) {
                const float v = (stereo[i] + stereo[i + 1]) * 0.5f;
                const size_t bin = static_cast<size_t>(static_cast<double>(result->audio.size()) * kPeaksPerSec / kRate);
                if (bin >= result->peaks.size()) result->peaks.resize(bin + 1, 0.0f);
                result->peaks[bin] = std::max(result->peaks[bin], std::abs(v));
                result->audio.push_back(v);
            }
            const auto now = std::chrono::steady_clock::now();
            if (now - lastPost < std::chrono::milliseconds(150)) return;
            lastPost = now;
            QMetaObject::invokeMethod(this, [this, peaks = result->peaks, timings, id]() mutable {
                if (id != m_workId || m_workCancel.load()) return;
                showWaveform(std::move(peaks), *timings, true);
            }, Qt::QueuedConnection);
        });
        if (m_workCancel.load()) return;
        // Shown now: the junctions below take a moment more.
        QMetaObject::invokeMethod(this, [this, peaks = result->peaks, timings, id]() mutable {
            if (id != m_workId || m_workCancel.load()) return;
            showWaveform(std::move(peaks), *timings, false);
        }, Qt::QueuedConnection);
        if (hasVoice) {
            const auto inputs = audio::junctionInputs(result->timings, notes, core::tempoMapOf(project), project.mode2);
            result->reports = audio::analyzeJunctions(result->audio, kRate, 0.0, inputs);
            std::map<std::string, QString> known; // of each lyric
            for (const auto& r : result->reports) {
                if (m_workCancel.load()) return;
                if (r.kind != audio::JunctionKind::Missing) continue;
                const auto note = std::find_if(notes.begin(), notes.end(), [&](const core::Note& n) { return n.id == r.input.noteId; });
                if (note == notes.end()) continue;
                auto [entry, added] = known.try_emplace(note->lyric);
                if (added) {
                    const auto close = cache->suggestAliases(note->lyric, note->noteNum, {}, true, 1, note->voiceColor);
                    if (!close.empty()) entry->second = QString::fromStdString(close.front().alias);
                }
                result->nearest[r.input.noteId] = entry->second;
            }
        }
        QMetaObject::invokeMethod(this, [this, result, id]() {
            if (id != m_workId || m_workCancel.load()) return;
            m_analysis = result;
            m_analysisStale = false;
            m_phonemesReady = true;
            showPhonemes(result->timings);
            m_fix.reset();
            showJunctions();
        }, Qt::QueuedConnection);
    });
}

void MainWindow::showWaveform(std::vector<float> peaks, const std::vector<audio::NoteTiming>& timings, bool partial) {
    // While it is rendered, the old wave stays past the part that is ready, so nothing blinks.
    if (partial && m_wavePeaks.size() > peaks.size()) peaks.insert(peaks.end(), m_wavePeaks.begin() + static_cast<std::ptrdiff_t>(peaks.size()), m_wavePeaks.end());
    if (!partial) m_wavePeaks = peaks;
    m_pianoRoll->setWaveform(std::move(peaks), kPeaksPerSec, waveReach(timings, m_pianoRoll->notes(), core::tempoMapOf(m_project)));
}

void MainWindow::startFix() {
    const auto* report = junctionReport(m_selectedJunction);
    if (!report || m_analysisStale || m_playing || m_exporting) return;
    if (report->kind == audio::JunctionKind::Missing) {
        showFix();
        return;
    }
    stopWork();
    core::Project project = m_project;
    project.activeTrack().notes = activeNotesForEngine();
    m_junctionPanel->setSuggestion({}, T("Calculating..."));
    m_workCancel.store(false);
    audio::VoicebankCache* cache = &activeCache();
    m_workThread = std::thread([this, project = std::move(project), cache, noteId = m_selectedJunction, id = m_workId]() {
        auto fix = std::make_shared<audio::JunctionFix>(audio::findJunctionFix(m_synth, *cache, project, noteId, m_workCancel));
        if (m_workCancel.load()) return;
        QMetaObject::invokeMethod(this, [this, fix, id]() {
            if (id != m_workId) return;
            m_fix = fix;
            showFix();
        }, Qt::QueuedConnection);
    });
}

// ---------------------------------------------------------------------------
// Showing them
// ---------------------------------------------------------------------------

const audio::JunctionReport* MainWindow::junctionReport(int noteId) const {
    if (!m_analysis) return nullptr;
    const auto it = std::find_if(m_analysis->reports.begin(), m_analysis->reports.end(),
                                 [noteId](const audio::JunctionReport& r) { return r.input.noteId == noteId; });
    return it == m_analysis->reports.end() ? nullptr : &*it;
}

QString MainWindow::junctionTitle(const audio::JunctionReport& r) const {
    const QString alias = QString::fromStdString(r.input.alias);
    if (r.kind == audio::JunctionKind::Missing || r.input.prevAlias.empty()) return alias;
    return QStringLiteral("%1 → %2").arg(QString::fromStdString(r.input.prevAlias), alias);
}

audio::JunctionKind MainWindow::shownKind(const audio::JunctionReport& r) const {
    return m_ignoredJunctions.contains(QStringLiteral("%1 %2").arg(r.input.noteId).arg(junctionTitle(r))) ? audio::JunctionKind::Good : r.kind;
}

void MainWindow::showJunctions() {
    using Kind = audio::JunctionKind;
    std::vector<PianoRollWidget::Junction> marks;
    std::vector<JunctionPanel::Item> items;
    int review = 0, missing = 0, good = 0;
    if (m_analysis) {
        for (const auto& r : m_analysis->reports) {
            const Kind kind = shownKind(r);
            marks.push_back({r.input.noteId, r.input.prevNoteId, kind});
            ++(kind == Kind::Good ? good : kind == Kind::Missing ? missing : review);
            if (kind == Kind::Good) continue;
            const auto* note = m_pianoRoll->findNoteById(r.input.noteId);
            const QString lyric = note ? QString::fromStdString(note->lyric) : QString();
            QString reason;
            switch (kind) {
            case Kind::Timbre: reason = T("Timbre jump"); break;
            case Kind::Pitch: reason = T("Pitch jump"); break;
            case Kind::Volume: reason = (r.volumeDb < 0.0 ? T("Volume drops at the start of %1") : T("Volume rises at the start of %1")).arg(lyric); break;
            default: {
                const QString near = m_analysis->nearest.value(r.input.noteId);
                reason = near.isEmpty() ? T("Missing alias") : T("Missing alias. Closest: %1").arg(near);
            }
            }
            const int sec = static_cast<int>(r.input.noteSec);
            items.push_back({r.input.noteId, kind, junctionTitle(r), reason,
                             QStringLiteral("%1:%2").arg(sec / 60).arg(sec % 60, 2, 10, QLatin1Char('0'))});
        }
    }
    m_sidePanel->setBadge(m_junctionPage, static_cast<int>(items.size()));
    m_junctionPanel->setMessage(m_vbCache.isEmpty() ? T("Load a voicebank to check the junctions.") : T("Nothing to review."));
    const int total = review + missing + good;
    m_statusLabel->setText(total == 0 ? QString()
        : T("%1 junctions: %2 to review, %3 without a sample, %4 good").arg(total).arg(review).arg(missing).arg(good));
    const int first = items.empty() ? -1 : items.front().noteId;
    m_junctionPanel->setItems(std::move(items));
    m_pianoRoll->setJunctions(m_editMode == 2 ? std::move(marks) : std::vector<PianoRollWidget::Junction>{});

    int selected = junctionReport(m_selectedJunction) ? m_selectedJunction : -1;
    const bool pick = m_pickJunction && selected < 0 && first >= 0 && m_editMode == 2;
    if (m_analysis && m_editMode == 2) m_pickJunction = false;
    if (pick) selected = first;
    selectJunction(selected, pick);
}

void MainWindow::selectJunction(int noteId, bool selectNotes) {
    const auto* r = junctionReport(noteId);
    if (!r) noteId = -1;
    if (noteId != m_selectedJunction) {
        if (m_looping) stopAudition();
        m_fix.reset();
    }
    m_selectedJunction = noteId;
    m_pianoRoll->selectJunction(m_editMode == 2 ? noteId : -1, selectNotes);
    m_junctionPanel->setSelected(noteId);
    if (!r) {
        m_junctionPanel->setDetails({});
        placeBalloon();
        return;
    }
    if (selectNotes) m_sidePanel->setCurrent(m_junctionPage);
    const auto* note = m_pianoRoll->findNoteById(noteId);
    const int tick = note ? note->startTick : 0;
    JunctionPanel::Details d;
    d.title = junctionTitle(*r);
    d.place = T("bar %1, beat %2").arg(tick / (core::kTicksPerBeat * 4)).arg(tick / core::kTicksPerBeat % 4 + 1);
    d.leftName = QString::fromStdString(r->input.prevAlias);
    d.rightName = QString::fromStdString(r->input.alias);
    d.report = *r;
    m_junctionPanel->setDetails(d);

    const auto kind = shownKind(*r);
    const QString problem = kind == audio::JunctionKind::Timbre ? T("timbre jump") : kind == audio::JunctionKind::Volume ? T("volume jump")
        : kind == audio::JunctionKind::Pitch ? T("pitch jump") : kind == audio::JunctionKind::Missing ? T("no sample") : T("good");
    m_balloon->setContent(d.title, problem, kind);
    if (m_fix) showFix();
    else {
        m_balloon->setAfterAvailable(false);
        m_junctionPanel->setSuggestion({}, T("Calculating..."));
        startFix();
    }
    placeBalloon();
}

void MainWindow::showFix() {
    const auto* r = junctionReport(m_selectedJunction);
    if (!r) return;
    std::vector<JunctionPanel::Change> changes;
    QString why;
    if (r->kind == audio::JunctionKind::Missing) {
        const QString near = m_analysis->nearest.value(m_selectedJunction);
        if (near.isEmpty()) why = T("The voicebank has nothing close to this lyric.");
        else changes.push_back({T("Lyric"), QString::fromStdString(r->input.alias), near});
    } else if (m_fix && m_fix->found) {
        const core::Note &a = m_fix->before, &b = m_fix->after;
        if (a.intensity != b.intensity) changes.push_back({T("Intensity"), QString::number(a.intensity), QString::number(b.intensity)});
        else if (a.portamentoMs != b.portamentoMs) changes.push_back({T("Portamento"), ms(a.portamentoMs), ms(b.portamentoMs)});
        else {
            changes.push_back({T("Overlap"), ms(m_fix->fromOverlapMs), ms(m_fix->toOverlapMs)});
            changes.push_back({T("Preutterance"), ms(m_fix->fromPreutterMs), ms(m_fix->toPreutterMs)});
        }
    } else {
        why = r->kind == audio::JunctionKind::Good ? T("Nothing to adjust.") : T("No change to this note makes the junction better.");
    }
    m_balloon->setAfterAvailable(m_fix && m_fix->found);
    m_junctionPanel->setSuggestion(std::move(changes), why);
}

void MainWindow::placeBalloon() {
    if (!m_balloon) return;
    QPoint anchor;
    const bool show = m_editMode == 2 && m_selectedJunction >= 0 && m_pianoRoll->junctionAnchor(m_selectedJunction, anchor);
    const QPoint pos(std::clamp(anchor.x() - JunctionBalloon::kWidth / 2, 72, std::max(72, m_pianoRoll->width() - JunctionBalloon::kWidth - 4)),
                     std::max(30, anchor.y() - 2 - JunctionBalloon::kBodyHeight - JunctionBalloon::kTail));
    if (show == m_balloon->isVisible() && (!show || pos == m_balloon->pos())) return;
    // Not now: this is also called in the middle of a repaint.
    QTimer::singleShot(0, m_balloon, [this, show, pos, x = anchor.x()]() {
        m_balloon->setTailX(x - pos.x());
        m_balloon->move(pos);
        m_balloon->setVisible(show);
    });
}

void MainWindow::stepJunction(int dir) {
    chooseMode(2);
    if (!m_analysis) return;
    // Through the ones to review, or through all of them when none is left.
    std::vector<const audio::JunctionReport*> list;
    for (const auto& r : m_analysis->reports) if (shownKind(r) != audio::JunctionKind::Good) list.push_back(&r);
    if (list.empty()) for (const auto& r : m_analysis->reports) list.push_back(&r);
    if (list.empty()) return;
    const auto* from = m_pianoRoll->findNoteById(m_selectedJunction >= 0 ? m_selectedJunction : m_pianoRoll->selectedNoteId());
    const double sec = from ? core::tempoMapOf(m_project).secondsAt(from->startTick) : -1.0;
    const audio::JunctionReport* to = dir > 0 ? list.front() : list.back(); // around the ends
    if (dir > 0) {
        for (const auto* r : list) if (r->input.noteSec > sec + 1e-6) { to = r; break; }
    } else {
        for (auto it = list.rbegin(); it != list.rend(); ++it) if ((*it)->input.noteSec < sec - 1e-6) { to = *it; break; }
    }
    selectJunction(to->input.noteId, true);
}

void MainWindow::applyJunctionFix() {
    const auto* r = junctionReport(m_selectedJunction);
    if (!r) return;
    auto notes = m_pianoRoll->notes();
    const auto it = std::find_if(notes.begin(), notes.end(), [this](const core::Note& n) { return n.id == m_selectedJunction; });
    if (it == notes.end()) return;
    if (r->kind == audio::JunctionKind::Missing) {
        const QString near = m_analysis->nearest.value(m_selectedJunction);
        if (near.isEmpty()) return;
        it->lyric = near.toStdString();
    } else {
        if (!m_fix || !m_fix->found || !(*it == m_fix->before)) return; // the note changed: a new one is on its way
        *it = m_fix->after;
    }
    stopAudition();
    m_fix.reset();
    m_pianoRoll->replaceNotes(std::move(notes));
    onNotesChanged();
    statusBar()->showMessage(T("Junction adjusted."));
}

void MainWindow::ignoreJunction() {
    const auto* r = junctionReport(m_selectedJunction);
    if (!r) return;
    const double sec = r->input.noteSec;
    m_ignoredJunctions.insert(QStringLiteral("%1 %2").arg(r->input.noteId).arg(junctionTitle(*r)));
    int next = -1;
    for (const auto& other : m_analysis->reports) {
        if (other.input.noteSec > sec && shownKind(other) != audio::JunctionKind::Good) {
            next = other.input.noteId;
            break;
        }
    }
    m_selectedJunction = -1;
    m_fix.reset();
    showJunctions();
    if (next >= 0) selectJunction(next, true);
}

// ---------------------------------------------------------------------------
// Listening to them
// ---------------------------------------------------------------------------

std::span<const float> MainWindow::junctionClip(const audio::JunctionReport& r) const {
    const auto& audio = m_analysis->audio;
    const double center = r.input.startSec + r.input.crossfadeSec / 2.0;
    const auto at = [&](double sec) {
        return static_cast<size_t>(std::clamp(sec * audio::SynthEngine::kDefaultSampleRate, 0.0, static_cast<double>(audio.size())));
    };
    return std::span(audio).subspan(at(center - kBeforeSec), at(center + kAfterSec) - at(center - kBeforeSec));
}

void MainWindow::startLoop() {
    const auto* r = junctionReport(m_selectedJunction);
    if (!r) return;
    if (m_playing) onPause();
    const bool after = m_balloon->after() && m_fix && !m_fix->audioAfter.empty();
    std::vector<float> round;
    appendFaded(round, after ? std::span<const float>(m_fix->audioAfter) : junctionClip(*r));
    round.resize(round.size() + audio::SynthEngine::kDefaultSampleRate / 8);
    std::vector<float> loop;
    for (int i = 0; i < 90; ++i) loop.insert(loop.end(), round.begin(), round.end());
    stopAudition();
    m_looping = m_player.playBuffer(std::move(loop), audio::SynthEngine::kDefaultSampleRate);
    m_balloon->setLooping(m_looping);
    if (m_looping) m_auditionTimer->start();
}

void MainWindow::listenToJunctions() {
    if (m_listening) return stopAudition();
    if (!m_analysis) return;
    if (m_playing) onPause();
    stopAudition();
    std::vector<float> all;
    m_listenStarts.clear();
    for (const auto& r : m_analysis->reports) {
        if (shownKind(r) == audio::JunctionKind::Good) continue;
        m_listenStarts.emplace_back(all.size(), r.input.noteId);
        appendFaded(all, junctionClip(r));
        all.resize(all.size() + audio::SynthEngine::kDefaultSampleRate * 35 / 100);
    }
    if (all.empty()) return;
    m_listening = m_player.playBuffer(std::move(all), audio::SynthEngine::kDefaultSampleRate);
    m_junctionPanel->setListening(m_listening);
    if (m_listening) m_auditionTimer->start();
}

void MainWindow::onAuditionTick() {
    if (!m_player.isPlaying()) return stopAudition();
    if (!m_listening) return;
    int noteId = -1;
    for (const auto& [start, id] : m_listenStarts) if (m_player.currentFrame() >= static_cast<double>(start)) noteId = id;
    if (noteId >= 0 && noteId != m_selectedJunction) selectJunction(noteId, true);
}

void MainWindow::stopAudition() {
    if (!m_auditionTimer || (!m_looping && !m_listening)) return;
    m_auditionTimer->stop();
    m_player.stop();
    m_looping = m_listening = false;
    m_balloon->setLooping(false);
    m_junctionPanel->setListening(false);
}

void MainWindow::chooseMode(int mode) {
    if (auto* button = m_modeGroup->button(mode)) button->setChecked(true);
    setEditMode(mode);
}

} // namespace utau::ui

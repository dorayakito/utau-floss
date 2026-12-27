// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// MainWindow: the loop, the metronome and the count-in.
#include "ui/mainwindow/MainWindow.hpp"
#include "ui/app/Translator.hpp"
#include "ui/widgets/PhoneMenu.hpp"
#include "ui/pianoroll/PianoRollWidget.hpp"
#include "ui/widgets/ToolBarControls.hpp"
#include "core/model/TempoMap.hpp"

#include <QAction>
#include <QBoxLayout>
#include <QMenu>
#include <QStatusBar>

#include <algorithm>
#include <cmath>

namespace utau::ui {

namespace {
constexpr int kBar = core::kTicksPerBeat * 4; // the ruler counts in 4/4
constexpr int kRate = audio::SynthEngine::kDefaultSampleRate;
} // namespace

void MainWindow::addTransportActions(QMenu* playMenu) {
    playMenu->addSeparator();
    m_loopAct = playMenu->addAction(T("Loop a Stretch"));
    m_loopAct->setCheckable(true);
    m_loopAct->setToolTip(T("Repeats the marked stretch (Shift-drag on the ruler)"));
    connect(m_loopAct, &QAction::toggled, this, &MainWindow::setLoopOn);
    m_metroAct = playMenu->addAction(T("Metronome"));
    m_metroAct->setCheckable(true);
    m_metroAct->setChecked(m_settings.metronome);
    followSetting(m_metroAct, &AppSettings::metronome);
    connect(m_metroAct, &QAction::toggled, this, [this](bool on) {
        m_settings.metronome = on;
        m_settings.save();
        pushClicksToPlayer(); // heard at once, also while playing
    });
    auto* countIn = playMenu->addAction(T("Count-in Before Playing"));
    countIn->setCheckable(true);
    countIn->setChecked(m_settings.countIn);
    followSetting(countIn, &AppSettings::countIn);
    connect(countIn, &QAction::toggled, this, [this](bool on) {
        m_settings.countIn = on;
        m_settings.save();
    });
    playMenu->addSeparator();
}

void MainWindow::addTransportKeys(QWidget* parent, QBoxLayout* row) {
    // The keys show and toggle the actions of the Playback menu.
    const auto key = [&](IconKey::Icon icon, const QString& tip) {
        auto* button = new IconKey(icon, false, parent);
        button->setToolTip(tip);
        row->addWidget(button);
        row->addSpacing(4);
        return button;
    };
    auto* loop = key(IconKey::Icon::Loop, T("Repeats the marked stretch (Shift-drag on the ruler)"));
    loop->setCheckable(true);
    connect(loop, &QAbstractButton::clicked, m_loopAct, &QAction::setChecked);
    auto* metronome = key(IconKey::Icon::Metronome, T("Metronome"));
    metronome->setCheckable(true);
    metronome->setChecked(m_settings.metronome);
    connect(metronome, &QAbstractButton::clicked, m_metroAct, &QAction::setChecked);
    auto* follow = key(IconKey::Icon::Follow, T("Follow options"));
    connect(follow, &QAbstractButton::clicked, this, [this, follow]() {
        QMenu menu(this);
        menu.addActions(m_followActs);
        execMenu(menu, follow->mapToGlobal(QPoint(0, follow->height())), this, T("Follow options"));
    });
    // Both ways: the menu and the command search move the keys too. The actions are made first.
    connect(m_loopAct, &QAction::toggled, loop, &QAbstractButton::setChecked);
    connect(m_metroAct, &QAction::toggled, metronome, &QAbstractButton::setChecked);
}

void MainWindow::showLoop() {
    if (m_pianoRoll) m_pianoRoll->setLoopRegion(m_loopFrom, m_loopTo, m_loopOn);
}

void MainWindow::setLoopOn(bool on) {
    if (on && m_loopTo <= m_loopFrom) {
        // Nothing marked yet: the bars of the selected notes, else the whole song.
        int from = std::numeric_limits<int>::max(), to = 0;
        const auto& selected = m_pianoRoll->selectedNoteIds();
        for (const auto& n : m_pianoRoll->notes()) {
            if (!selected.empty() && !selected.count(n.id)) continue;
            from = std::min(from, n.startTick);
            to = std::max(to, n.startTick + n.lengthTicks);
        }
        if (to <= 0) from = to = m_pianoRoll->playheadTick();
        if (selected.empty()) from = 0;
        m_loopFrom = from / kBar * kBar;
        m_loopTo = std::max(m_loopFrom + kBar, (to + kBar - 1) / kBar * kBar);
    }
    m_loopOn = on;
    showLoop();
    statusBar()->showMessage(on ? T("Loop: bars %1 to %2").arg(m_loopFrom / kBar).arg((m_loopTo - 1) / kBar) : T("Loop: off"));
    restartPlayback();
}

void MainWindow::setLoopRegion(int fromTick, int toTick) {
    m_loopFrom = fromTick;
    m_loopTo = toTick;
    if (!m_loopOn) {
        m_loopAct->setChecked(true); // marking it turns it on (and restarts)
        return;
    }
    showLoop();
    restartPlayback();
}

void MainWindow::clearLoop() {
    m_loopFrom = m_loopTo = 0;
    if (m_loopAct && m_loopAct->isChecked()) m_loopAct->setChecked(false);
    m_loopOn = false;
    showLoop();
}

void MainWindow::restartPlayback() {
    if (!m_playing) return;
    onPause();
    onPlayToggle();
}

void MainWindow::onPlayPressed() {
    m_countInNext = !m_playing;
    onPlayToggle();
    m_countInNext = false; // nothing was played (no notes, no device): not for a later restart
}

audio::StreamSetup MainWindow::playbackSetup(int fromTick, int loopFrom, int loopTo, bool countIn) const {
    const core::TempoMap tempo = core::tempoMapOf(m_project);
    const double origin = tempo.secondsAt(m_playStartTick);
    const auto frame = [&](int tick) { return static_cast<size_t>(std::llround(std::max(0.0, tempo.secondsAt(tick) - origin) * kRate)); };
    audio::StreamSetup setup;
    setup.cursor = frame(fromTick);
    if (loopTo > loopFrom) {
        setup.loopStart = frame(loopFrom);
        setup.loopEnd = frame(loopTo);
    }
    if (countIn) {
        const double beat = tempo.secondsAt(fromTick + core::kTicksPerBeat) - tempo.secondsAt(fromTick);
        setup.countInBeat = static_cast<size_t>(std::llround(beat * kRate));
        setup.countInBeats = 4;
    }
    return setup;
}

void MainWindow::pushClicksToPlayer() {
    std::vector<audio::AudioPlayer::Click> clicks;
    if (m_settings.metronome) {
        const core::TempoMap tempo = core::tempoMapOf(m_project);
        const double origin = tempo.secondsAt(m_playStartTick);
        // To the end of what can sound: notes, instrumentals or the loop, and a few bars more.
        int end = std::max(m_loopTo, m_playStartTick);
        for (const core::Track& track : m_project.tracks) {
            for (const core::Note& n : track.notes) end = std::max(end, n.startTick + n.lengthTicks);
        }
        for (const core::BackingTrack& b : m_project.backings) {
            if (const auto decoded = m_backings.find(b.path)) {
                end = std::max(end, static_cast<int>(tempo.ticksAt(b.offsetMs / 1000.0 + decoded->durationSec())));
            }
        }
        const int first = (m_playStartTick + core::kTicksPerBeat - 1) / core::kTicksPerBeat * core::kTicksPerBeat;
        for (int tick = first; tick <= end + 4 * kBar; tick += core::kTicksPerBeat) {
            const auto frame = static_cast<size_t>(std::llround((tempo.secondsAt(tick) - origin) * kRate));
            clicks.push_back({frame, tick % kBar == 0});
        }
    }
    m_player.setClicks(std::move(clicks));
}

} // namespace utau::ui

// SPDX-License-Identifier: GPL-3.0-or-later
// The MIDI keyboard: a key sings its pitch with the layer's voicebank for as long as it is held, and
// with Edit > Step Input on it also writes a note at the playhead, which moves on to the note's end.
#include "ui/mainwindow/MainWindow.hpp"

#include "ui/app/MidiKeyboard.hpp"
#include "ui/app/Translator.hpp"
#include "ui/pianoroll/PianoRollWidget.hpp"

#include <QAction>
#include <QStatusBar>
#include <utility>
#include <vector>

#include <algorithm>

namespace utau::ui {

void MainWindow::applyMidiKeyboard() {
    if (!m_midi) {
        if (m_settings.midiKeyboard.isEmpty()) return; // no keyboard chosen: MIDI is never started
        m_midi = new MidiKeyboard(this);
        connect(m_midi, &MidiKeyboard::keyPressed, this, &MainWindow::onMidiKeyPressed);
        connect(m_midi, &MidiKeyboard::keyReleased, this, &MainWindow::onMidiKeyReleased);
    }
    m_midi->use(m_settings.midiKeyboard);
}

void MainWindow::onMidiKeyPressed(int key, int) {
    if (!m_pianoRoll) return;
    if (m_stepInputAct && m_stepInputAct->isChecked() && !m_playing) stepInputNote(key);
    if (m_playing) return;
    core::Note n;
    n.noteNum = key;
    n.lyric = "a";
    n.lengthTicks = 240;
    n.phonemizer = m_project.activeTrack().phonemizer;
    stopAudition();
    ++m_auditionGeneration;
    m_auditionClock.start();
    m_holdingAudition = true;
    m_midiHeldKey = key;
    requestAudition({n, {}, &activeCache(), kHeldAuditionMs, kHeldAuditionMs, true, m_auditionGeneration});
}

void MainWindow::onMidiKeyReleased(int key) {
    // Only the key that sounds ends it: letting go of an earlier one while a later one is held does not.
    if (key != m_midiHeldKey) return;
    m_midiHeldKey = -1;
    releaseHeldAudition();
}

void MainWindow::stepInputNote(int key) {
    std::vector<core::Note> notes = m_pianoRoll->notes();
    const int start = m_pianoRoll->playheadTick();
    const int length = std::max(m_pianoRoll->snapTicks(), m_pianoRoll->defaultNoteLengthTicks());
    const int end = start + length;
    int nextId = 1;
    for (const auto& n : notes) nextId = std::max(nextId, n.id + 1);

    // Written over: a note that starts inside the new one goes, one that runs into it ends where it starts.
    notes.erase(std::remove_if(notes.begin(), notes.end(), [&](const core::Note& n) { return n.startTick >= start && n.startTick < end; }),
                notes.end());
    for (auto& n : notes) {
        if (n.startTick < start && n.startTick + n.lengthTicks > start) n.lengthTicks = start - n.startTick;
    }

    core::Note note;
    note.id = nextId;
    note.startTick = start;
    note.lengthTicks = length;
    note.noteNum = std::clamp(key, 0, 127);
    note.lyric = "a";
    notes.push_back(note);
    m_pianoRoll->replaceNotes(std::move(notes));
    m_pianoRoll->selectNotes({note.id});
    m_pianoRoll->setPlayheadTick(end);
    m_playStartTick = end;
    m_pianoRoll->followPlayhead(true);
    onNotesChanged();
}

} // namespace utau::ui

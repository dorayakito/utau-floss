// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// MainWindow: the menu of a right click on notes. The piano roll says which notes it is about; this
// decides what they get. Each item is one undo step.
#include "ui/mainwindow/MainWindow.hpp"
#include "ui/widgets/OtoEditorWidget.hpp"
#include "ui/pianoroll/PianoRollWidget.hpp"
#include "ui/app/Translator.hpp"
#include "ui/app/PhoneSupport.hpp"
#include "ui/widgets/PhoneMenu.hpp"

#include "audio/engine/SynthEngine.hpp"
#include "core/lyrics/JapanesePhonemizer.hpp"
#include "core/lyrics/LyricText.hpp"
#include "core/model/Models.hpp"
#include "core/model/Vibrato.hpp"

#include <QFile>
#include <QLineEdit>
#include <QMenu>
#include <QStatusBar>

#include <algorithm>
#include <cmath>
#include <set>

namespace utau::ui {
namespace {

/// The pinyin dictionary of the phonemizers, read once.
const core::PinyinDictionary& pinyinDictionary() {
    static const core::PinyinDictionary dict = [] {
        QFile file(QStringLiteral(":/phonemizers/dictionaries/pinyin.txt"));
        if (!file.open(QIODevice::ReadOnly)) return core::PinyinDictionary{};
        return core::parsePinyinDictionary(file.readAll().toStdString());
    }();
    return dict;
}

bool isRest(const std::string& lyric) { return lyric == "R" || lyric == "r"; }

constexpr int kMinMidiNote = 0, kMaxMidiNote = 127;

} // namespace

int MainWindow::editNotes(const QList<int>& ids, const std::function<void(core::Note&)>& edit) {
    const std::set<int> wanted(ids.begin(), ids.end());
    std::vector<core::Note> notes = m_pianoRoll->notes();
    int changed = 0;
    for (auto& n : notes) {
        if (!wanted.count(n.id)) continue;
        const core::Note before = n;
        edit(n);
        if (!(n == before)) ++changed;
    }
    if (changed == 0) {
        statusBar()->showMessage(T("Nothing to change in these notes."), 4000);
        return 0;
    }
    m_pianoRoll->replaceNotes(std::move(notes)); // keeps the selection
    onNotesChanged();
    return changed;
}

void MainWindow::convertLyrics(const QList<int>& ids, const std::function<std::string(const std::string&)>& convert) {
    // The lyric of each note, through `convert`; rests are not touched, and a conversion that gives
    // nothing (a lyric with no kana to keep) leaves the lyric as it was.
    const int changed = editNotes(ids, [&](core::Note& n) {
        if (isRest(n.lyric) || n.lyric.empty()) return;
        const std::string converted = convert(n.lyric);
        if (!converted.empty()) n.lyric = converted;
    });
    statusBar()->showMessage(changed > 0 ? T("%1 lyric(s) changed.").arg(changed) : T("No lyric changed."));
}

void MainWindow::editOtoOfNote(int noteId) {
    const auto* note = m_pianoRoll->findNoteById(noteId);
    if (!note) return;
    // The entry the note sings: the phonemizer and the prefix map may turn the lyric into another
    // alias. A note with a VC transition gets two timings, the transition first; endings come after.
    std::string alias = note->lyric, wavFile;
    for (const auto& t : m_synth.computeNoteTimings(m_project, activeNotesForEngine(), activeCache(), false)) {
        if (t.noteId != noteId || !t.sampled || t.ending) continue;
        alias = t.alias;
        wavFile = t.wavFile;
    }
    const core::OtoEntry* found = nullptr;
    for (const auto& entry : m_voicebank.entries) {
        if (entry.alias != alias) continue;
        if (!found || entry.wavFile == wavFile) found = &entry;
        if (entry.wavFile == wavFile) break;
    }
    if (!found) {
        statusBar()->showMessage(T("No oto.ini entry has the alias %1.").arg(QString::fromStdString(alias)));
        return;
    }
    showPage(m_bankPageIndex);
    openOtoEntry(static_cast<int>(found - m_voicebank.entries.data()));
}

void MainWindow::showNoteContextMenu(const QList<int>& ids, const QPoint& globalPos, const QPoint& pos) {
    if (ids.isEmpty()) return;
    const core::Note d; // the defaults of a new note
    const bool single = ids.size() == 1;
    const core::Note* first = m_pianoRoll->findNoteById(ids.first());
    const QString count = T("%1 note(s)").arg(ids.size());

    QMenu menu(this);
    // ids.first() is the note under the pointer.
    if (first) {
        menu.addAction(T("Edit oto.ini of this alias..."), this, [this, id = ids.first()]() { editOtoOfNote(id); });
        menu.addAction(T("Add Pitch Control Point Here"), this, [this, id = ids.first(), pos]() {
            m_pianoRoll->addPitchControlPointAt(id, pos);
        });
        menu.addSeparator();
    }

    addNoteMenuExtras(menu, ids);
    menu.addSeparator();

    QMenu* reset = menu.addMenu(T("Reset"));
    reset->addAction(T("Reset the notes to the default"), this, [this, ids, d]() {
        editNotes(ids, [&d](core::Note& n) {
            const int id = n.id, start = n.startTick, length = n.lengthTicks, num = n.noteNum;
            const std::string lyric = n.lyric;
            n = d;
            n.id = id;
            n.startTick = start;
            n.lengthTicks = length;
            n.noteNum = num;
            n.lyric = lyric;
        });
    });
    reset->addAction(T("Reset Pitch Curves"), this, [this, ids, d]() {
        editNotes(ids, [&d](core::Note& n) {
            n.pitchPoints = d.pitchPoints;
            n.pbsTimeMs = d.pbsTimeMs;
            n.pbsPitchSemis = d.pbsPitchSemis;
        });
    });
    reset->addAction(T("Reset All Expressions"), this, [this, ids, d]() {
        editNotes(ids, [&d](core::Note& n) {
            n.intensity = d.intensity;
            n.velocity = d.velocity;
            n.modulation = d.modulation;
            n.intensityCurve.clear();
            n.modulationCurve.clear();
            n.vibratoCurve.clear();
            n.tensionCurve.clear();
            n.nasalityCurve.clear();
            n.growlCurve.clear();
        });
    });
    reset->addAction(T("Reset phoneme timings and envelopes"), this, [this, ids, d]() {
        editNotes(ids, [&d](core::Note& n) {
            n.consonantStretch = d.consonantStretch;
            n.vowelStretch = d.vowelStretch;
            n.partStretch.clear();
            n.preUtteranceOverrideMs = d.preUtteranceOverrideMs;
            n.voiceOverlapOverrideMs = d.voiceOverlapOverrideMs;
            n.stpMs = d.stpMs;
            n.envelope = d.envelope;
        });
    });
    reset->addAction(T("Reset transition alias (automatic)"), this, [this, ids]() {
        editNotes(ids, [](core::Note& n) { n.transitionAlias.clear(); });
    });
    reset->addAction(T("Reset flags and voice color"), this, [this, ids]() {
        editNotes(ids, [](core::Note& n) {
            n.flags.clear();
            n.voiceColor.clear();
        });
    });

    QMenu* vib = menu.addMenu(T("Vibrato"));
    vib->addAction(T("Clear Vibrato"), this, [this, ids]() {
        editNotes(ids, [](core::Note& n) { core::setVibrato(n, false); });
    });
    vib->addAction(T("Add Vibrato"), this, [this, ids]() {
        editNotes(ids, [](core::Note& n) { core::setVibrato(n, true); });
    });
    vib->addAction(T("Reset Vibratos"), this, [this, ids, d]() {
        editNotes(ids, [&d](core::Note& n) {
            n.vibratoPeriodMs = d.vibratoPeriodMs;
            n.vibratoDepthCents = d.vibratoDepthCents;
            n.vbrFadeInPct = d.vbrFadeInPct;
            n.vbrFadeOutPct = d.vbrFadeOutPct;
            n.vbrPhasePct = d.vbrPhasePct;
            n.vbrPitchOffsetPct = d.vbrPitchOffsetPct;
            n.vibratoVolLinkPct = d.vibratoVolLinkPct;
        });
    });

    QMenu* pitch = menu.addMenu(T("Pitch bend"));
    pitch->addAction(T("Clear All PitchBends (Mode1 and Mode2)"), this, [this, ids, d]() {
        editNotes(ids, [&d](core::Note& n) {
            n.pitchBend.clear();
            n.pbStartMs = d.pbStartMs;
            n.pitchPoints = d.pitchPoints;
            n.pbsTimeMs = d.pbsTimeMs;
            n.pbsPitchSemis = d.pbsPitchSemis;
        });
    });
    pitch->addAction(T("Clear PitchBend (Mode1)"), this, [this, ids, d]() {
        editNotes(ids, [&d](core::Note& n) {
            n.pitchBend.clear();
            n.pbStartMs = d.pbStartMs;
        });
    });

    QMenu* note = menu.addMenu(T("Note"));
    note->addAction(T("Octave Up"), this, [this, ids]() {
        editNotes(ids, [](core::Note& n) { n.noteNum = std::clamp(n.noteNum + 12, kMinMidiNote, kMaxMidiNote); });
    });
    note->addAction(T("Octave Down"), this, [this, ids]() {
        editNotes(ids, [](core::Note& n) { n.noteNum = std::clamp(n.noteNum - 12, kMinMidiNote, kMaxMidiNote); });
    });
    note->addAction(T("Transpose +1 Semitone"), this, [this, ids]() {
        editNotes(ids, [](core::Note& n) { n.noteNum = std::clamp(n.noteNum + 1, kMinMidiNote, kMaxMidiNote); });
    });
    note->addAction(T("Transpose -1 Semitone"), this, [this, ids]() {
        editNotes(ids, [](core::Note& n) { n.noteNum = std::clamp(n.noteNum - 1, kMinMidiNote, kMaxMidiNote); });
    });
    note->addSeparator();
    note->addAction(T("Fix Length and Start to the Snap"), this, [this, ids]() {
        const int snap = std::max(1, m_pianoRoll->snapTicks());
        const int changed = editNotes(ids, [snap](core::Note& n) {
            const long start = std::lround(static_cast<double>(n.startTick) / snap) * snap;
            const long end = std::lround(static_cast<double>(n.startTick + n.lengthTicks) / snap) * snap;
            n.startTick = static_cast<int>(start);
            n.lengthTicks = static_cast<int>(std::max<long>(snap, end - start));
        });
        statusBar()->showMessage(changed > 0 ? T("%1 note(s) fixed to the snap.").arg(changed) : T("Already on the snap."));
    });
    note->addAction(T("Select the Notes with This Lyric"), this, [this, first]() {
        if (!first) return;
        QList<int> same;
        for (const auto& n : m_pianoRoll->notes()) {
            if (n.lyric == first->lyric) same << n.id;
        }
        m_pianoRoll->selectNotes(same);
    });

    QMenu* lyric = menu.addMenu(T("Lyric"));
    lyric->addAction(T("Remove Non-Hiragana Characters"), this, [this, ids]() {
        convertLyrics(ids, [](const std::string& s) { return core::keepHiragana(s); });
    });
    lyric->addAction(T("Hiragana to Romaji"), this, [this, ids]() {
        convertLyrics(ids, [](const std::string& s) { return core::hiraganaToRomaji(s); });
    });
    lyric->addAction(T("Romaji to Hiragana"), this, [this, ids]() {
        convertLyrics(ids, [](const std::string& s) { return core::romajiToHiragana(s); });
    });
    lyric->addAction(T("Pinyin to Hanzi"), this, [this, ids]() {
        convertLyrics(ids, [](const std::string& s) { return core::pinyinToHanzi(s, pinyinDictionary()); });
    });
    lyric->addAction(T("Hanzi to Pinyin"), this, [this, ids]() {
        convertLyrics(ids, [](const std::string& s) { return core::hanziToPinyin(s, pinyinDictionary()); });
    });
    lyric->addSeparator();
    addLyricStyleActions(lyric, ids);
    if (!single && first) {
        lyric->addSeparator();
        lyric->addAction(T("Copy This Lyric to the Selection"), this, [this, ids, lyricText = first->lyric]() {
            editNotes(ids, [&lyricText](core::Note& n) {
                if (!isRest(n.lyric)) n.lyric = lyricText;
            });
        });
    }
    lyric->addSeparator();
    lyric->addAction(T("Batch Lyrics..."), this, [this]() {
        if (phoneUi()) { // the field is on the toolbar, which a phone does not have
            askBatchLyrics();
            return;
        }
        m_batchLyricEdit->setFocus();
        m_batchLyricEdit->selectAll();
        statusBar()->showMessage(T("Type the lyrics in the Lyrics field, separated by spaces."));
    });

    menu.addSeparator();
    menu.addAction(T("Clear Render Cache"), this, [this]() {
        m_synth.clearCache();
        statusBar()->showMessage(T("Render cache cleared."));
    });
    menu.addAction(T("Delete %1").arg(count), this, [this, ids]() {
        m_pianoRoll->selectNotes(ids);
        m_pianoRoll->deleteSelectedNote();
    });
    execMenu(menu, globalPos, this, single && first ? QString::fromStdString(first->lyric) : count);
}

} // namespace utau::ui

// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// MainWindow: envelopes, crossfades and what the piano roll shows of the note timings.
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
#include "ui/pianoroll/ArrangementWidget.hpp"
#include "ui/pianoroll/MinimapWidget.hpp"
#include "ui/pianoroll/PianoRollWidget.hpp"
#include "ui/pianoroll/RenderProgressOverlay.hpp"
#include "ui/widgets/MetalToolBar.hpp"
#include "ui/widgets/ToolBarControls.hpp"

#include <QInputDialog>
#include <QMenu>

#include <unordered_map>
#include <unordered_set>
#include <algorithm>
#include <cmath>
#include <vector>
#include <QStatusBar>

namespace utau::ui {

void MainWindow::applyEnvelopeTool(EnvelopeTool tool) {
    auto notes = m_pianoRoll->notes();
    if (notes.empty()) return;
    // One note is always selected (the first one, after opening a file), so a single note does not
    // say the user wants to limit the edit: that takes two or more.
    std::unordered_set<int> selected(m_pianoRoll->selectedNoteIds().begin(), m_pianoRoll->selectedNoteIds().end());
    if (selected.size() < 2) selected.clear();
    const auto timings = [&]() { return m_synth.computeNoteTimings(m_project, core::withLayerPhonemizer(notes, m_project.activeTrack()), activeCache()); };

    QString message;
    switch (tool) {
    case EnvelopeTool::Acpt:
        message = T("ACPT: preutterance, overlap and STP written to %1 note(s).")
                      .arg(audio::applyAutoParameters(notes, timings(), selected));
        break;
    case EnvelopeTool::P2P3:
        message = T("P2P3: %1 crossfade(s) shaped.")
                      .arg(audio::shapeCrossfades(notes, timings(), audio::CrossfadePoints::P2P3, selected));
        break;
    case EnvelopeTool::P1P4:
        message = T("P1P4: %1 crossfade(s) shaped.")
                      .arg(audio::shapeCrossfades(notes, timings(), audio::CrossfadePoints::P1P4, selected));
        break;
    case EnvelopeTool::Opt: {
        audio::clearTimingParameters(notes, selected);
        // Worked out from the oto.ini lengths, not from ones the automatic option already optimized.
        const auto plain = m_synth.computeNoteTimings(m_project, core::withLayerPhonemizer(notes, m_project.activeTrack()),
                                                      activeCache(), false, false);
        audio::setCrossfadeLengths(notes, plain, audio::CrossfadeLength::Balanced, 0.0, selected);
        audio::shapeCrossfades(notes, timings(), audio::CrossfadePoints::P2P3, selected);
        message = crossfadeSummary(notes, selected);
        break;
    }
    case EnvelopeTool::Reset:
        for (auto& n : notes) {
            if (selected.empty() || selected.count(n.id)) n.envelope = core::Envelope{};
        }
        audio::clearTimingParameters(notes, selected);
        message = T("Envelopes and crossfades reset to default.");
        break;
    }
    m_pianoRoll->replaceNotes(std::move(notes)); // keeps the selection, for the next button
    onNotesChanged();
    statusBar()->showMessage(message);
}

QString MainWindow::crossfadeSummary(const std::vector<core::Note>& notes, const std::unordered_set<int>& selected) {
    int count = 0;
    double low = 1e9, high = 0.0;
    for (const auto& t : m_synth.computeNoteTimings(m_project, core::withLayerPhonemizer(notes, m_project.activeTrack()), activeCache())) {
        if (t.prevNoteId < 0 || t.prevNoteId == t.noteId || t.crossfadeInSec <= 0.0) continue;
        if (!selected.empty() && !selected.count(t.noteId)) continue;
        ++count;
        low = std::min(low, t.crossfadeInSec * 1000.0);
        high = std::max(high, t.crossfadeInSec * 1000.0);
    }
    if (count == 0) return T("No crossfade here: the notes must touch each other.");
    return T("%1 crossfade(s), from %2 to %3 ms.").arg(count).arg(std::lround(low)).arg(std::lround(high));
}

void MainWindow::changeCrossfades(audio::CrossfadeLength mode, double value, int onlyNoteId) {
    auto notes = m_pianoRoll->notes();
    if (notes.empty()) return;
    std::unordered_set<int> selected(m_pianoRoll->selectedNoteIds().begin(), m_pianoRoll->selectedNoteIds().end());
    if (onlyNoteId >= 0 && (selected.size() < 2 || !selected.count(onlyNoteId))) selected = {onlyNoteId};
    else if (selected.size() < 2) selected.clear();
    const auto timings = [&]() { return m_synth.computeNoteTimings(m_project, core::withLayerPhonemizer(notes, m_project.activeTrack()), activeCache()); };
    audio::setCrossfadeLengths(notes, timings(), mode, value, selected);
    if (m_settings.envelopeLink) {
        // The envelopes follow the new lengths, as when dragging one.
        auto changed = timings();
        std::erase_if(changed, [&](const audio::NoteTiming& t) { return !selected.empty() && !selected.count(t.noteId); });
        audio::shapeCrossfades(notes, changed, audio::CrossfadePoints::P2P3);
    }
    const QString message = crossfadeSummary(notes, selected);
    m_pianoRoll->replaceNotes(std::move(notes));
    onNotesChanged();
    statusBar()->showMessage(message);
}

void MainWindow::applyEnvelopePreset(audio::EnvelopePreset preset) {
    auto notes = m_pianoRoll->notes();
    const std::unordered_set<int> selected(m_pianoRoll->selectedNoteIds().begin(), m_pianoRoll->selectedNoteIds().end());
    const int count = audio::applyEnvelopePreset(notes, preset, core::tempoMapOf(m_project), selected);
    if (count == 0) {
        statusBar()->showMessage(T("Select the notes first."));
        return;
    }
    m_pianoRoll->replaceNotes(std::move(notes));
    onNotesChanged();
    statusBar()->showMessage(T("Envelope shape applied to %1 note(s).").arg(count));
}

void MainWindow::fillCrossfadeMenu(QMenu* menu, int onlyNoteId) {
    using Length = audio::CrossfadeLength;
    const auto add = [&](QMenu* to, const QString& text, Length mode, double value = 0.0) {
        to->addAction(text, this, [this, mode, value, onlyNoteId]() { changeCrossfades(mode, value, onlyNoteId); });
    };
    menu->addAction(m_optimizeAct); // on or off for the whole song
    add(menu, T("Automatic (no set length)"), Length::Automatic);
    menu->addSeparator();
    add(menu, T("Longer (+10 ms)"), Length::Change, 10.0);
    add(menu, T("Shorter (-10 ms)"), Length::Change, -10.0);
    add(menu, T("Hard Cut (5 ms)"), Length::Fixed, 5.0);
    auto* fixed = menu->addMenu(T("Fixed Length"));
    for (int ms : {15, 30, 50, 80, 120}) add(fixed, T("%1 ms").arg(ms), Length::Fixed, ms);
    fixed->addSeparator();
    fixed->addAction(T("Other..."), this, [this, onlyNoteId]() {
        bool ok = false;
        const double ms = QInputDialog::getDouble(this, T("Fixed Length"), T("Crossfade length (ms):"), 60.0, 5.0, 500.0, 0, &ok);
        if (ok) changeCrossfades(audio::CrossfadeLength::Fixed, ms, onlyNoteId);
    });
    auto* percent = menu->addMenu(T("Part of the Shorter Note"));
    for (int pct : {10, 20, 30, 40, 50}) add(percent, QStringLiteral("%1%").arg(pct), Length::Percent, pct);

    menu->addSeparator();
    auto* shape = menu->addMenu(T("Envelope of the Selected Notes"));
    using Preset = audio::EnvelopePreset;
    const std::pair<QString, Preset> presets[] = {
        {T("Flat"), Preset::Flat},           {T("Soft Attack"), Preset::SoftAttack},
        {T("Soft Ending"), Preset::SoftEnding}, {T("Crescendo"), Preset::Crescendo},
        {T("Decrescendo"), Preset::Decrescendo}, {T("Accent"), Preset::Accent}};
    for (const auto& [name, preset] : presets) {
        shape->addAction(name, this, [this, p = preset]() { applyEnvelopePreset(p); });
    }
}

void MainWindow::refreshCrossfades() {
    if (!m_pianoRoll) return;
    std::unordered_map<int, PianoRollWidget::NoteAlias> aliases;
    const bool hasVoice = !activeCache().isEmpty();
    m_noteTimings.clear();
    // Locating the sounds of a whole song takes a while the first time: the analysis does that.
    const bool phonemes = m_phonemesReady && (m_pianoRoll->hasLane(PianoRollWidget::ParamMode::Phonemes) ||
                                              m_pianoRoll->hasLane(PianoRollWidget::ParamMode::PhonemesVc));
    if (!hasVoice) m_pianoRoll->setPhonemes({}, {});
    const auto timings = m_synth.computeNoteTimings(m_project, activeNotesForEngine(), activeCache(), phonemes);
    if (phonemes) showPhonemes(timings);
    m_sungAliases.clear();
    // A note with a transition comes twice: its own sound is the last one.
    if (hasVoice) {
        for (const auto& t : timings) m_sungAliases[t.noteId] = {t.alias, t.wavFile};
    }
    for (const auto& t : timings) {
        if (hasVoice) {
            // A note with a VC transition comes twice: the transition, then the note itself.
            auto& a = aliases[t.noteId];
            const auto* note = t.sampled ? nullptr : m_pianoRoll->findNoteById(t.noteId);
            const QString name = QString::fromStdString(note ? note->lyric : t.alias);
            // The folder prefix of multi-pitch banks ("F4_か" in F4/) would fill short notes.
            QString shortName = name;
            const QString prefix = QString::fromStdString(t.wavFile).section('/', 0, 0) + '_';
            if (name.startsWith(prefix) && name.size() > prefix.size()) shortName = name.mid(prefix.size());
            a.label = shortName; // under the note only its own; the transition is in the details
            a.detail += (a.detail.isEmpty() ? QString() : QStringLiteral("\n")) +
                (t.sampled ? QStringLiteral("%1  (%2)").arg(name, QString::fromStdString(t.wavFile))
                           : T("Not in the voicebank: the built-in vowel sings it"));
            a.missing = a.missing || !t.sampled;
            for (int id : t.tiedNoteIds) aliases[id] = {QStringLiteral("…"), T("Holds %1").arg(name), false};
        }
        auto [timing, added] = m_noteTimings.try_emplace(t.noteId);
        if (added) timing->second.overlapMs = (t.crossfadeInSec > 0.0 ? t.crossfadeInSec : t.overlapSec) * 1000.0;
        if (!t.ending) timing->second.preutterMs = t.preutterSec * 1000.0;
    }
    showCrossfades(timings);
    showEnvelopes(timings);
    showGhosts(timings);
    m_pianoRoll->setNoteAliases(std::move(aliases));
    syncAliasLabel();
    syncTimingFields();
    scheduleAnalysis();
    updateSingerLook(); // a lyric or a color may have changed
}

void MainWindow::showCrossfades(const std::vector<audio::NoteTiming>& timings) {
    const core::TempoMap tempo = core::tempoMapOf(m_project);
    std::vector<PianoRollWidget::Crossfade> out;
    for (const auto& t : timings) {
        // Between a transition and its own syllable there is nothing to edit.
        if (t.prevNoteId < 0 || t.prevNoteId == t.noteId || t.crossfadeInSec <= 0.0) continue;
        PianoRollWidget::Crossfade xf;
        xf.prevNoteId = t.prevNoteId;
        xf.nextNoteId = t.noteId;
        xf.startTick = tempo.ticksAt(t.actualStartSec);
        xf.endTick = tempo.ticksAt((t.actualStartSec + t.crossfadeInSec));
        xf.explicitLength = t.explicitOverlap;
        out.push_back(xf);
    }
    m_pianoRoll->setCrossfades(std::move(out));
}

void MainWindow::showEnvelopes(const std::vector<audio::NoteTiming>& timings) {
    const core::TempoMap tempo = core::tempoMapOf(m_project);
    std::vector<PianoRollWidget::EnvelopeLine> lines;
    for (const auto& t : timings) {
        std::vector<int> ids{t.noteId};
        ids.insert(ids.end(), t.tiedNoteIds.begin(), t.tiedNoteIds.end());
        double from = tempo.ticksAt(t.actualStartSec);
        for (size_t i = 0; i < ids.size(); ++i) {
            const core::Note* note = m_pianoRoll->findNoteById(ids[i]);
            const core::Note* next = i + 1 < ids.size() ? m_pianoRoll->findNoteById(ids[i + 1]) : nullptr;
            if (!note) continue;
            const double start = note->startTick;
            const double to = next ? next->startTick : tempo.ticksAt(t.actualEndSec);
            PianoRollWidget::EnvelopeLine line{note->id, {}, from - start, to - start};
            for (const auto& pt : t.envelope) {
                line.points.emplace_back(tempo.ticksAt((t.actualStartSec + pt.timeMs / 1000.0)) - start, pt.value);
            }
            lines.push_back(std::move(line));
            from = to;
        }
    }
    m_pianoRoll->setEnvelopeLines(std::move(lines));
}

void MainWindow::showGhosts(const std::vector<audio::NoteTiming>& timings) {
    const core::TempoMap tempo = core::tempoMapOf(m_project);
    std::vector<PianoRollWidget::Ghost> ghosts;
    for (size_t k = 0; k + 1 < timings.size(); ++k) {
        const auto& t = timings[k];
        // Two items for one note: the first is the transition that comes into it.
        if (timings[k + 1].noteId != t.noteId) continue;
        const core::Note* note = m_pianoRoll->findNoteById(t.noteId);
        if (!note) continue;
        const double start = note->startTick;
        ghosts.push_back({t.noteId, QString::fromStdString(t.alias), tempo.ticksAt(t.actualStartSec) - start,
                          tempo.ticksAt(t.actualEndSec) - start, !t.sampled});
    }
    m_pianoRoll->setGhosts(std::move(ghosts));
    syncNoteExtras(); // the automatic transition shown in the Note page
}

void MainWindow::showPhonemes(const std::vector<audio::NoteTiming>& timings) {
    const core::TempoMap tempo = core::tempoMapOf(m_project);
    std::vector<PianoRollWidget::Phoneme> sounds;
    std::vector<PianoRollWidget::PhonemeHandle> handles;
    for (const auto& t : timings) {
        // A sample before the note's own (a VC transition) goes to the Phonemes (VC) lane, as the engine
        // lays it out: from its end, towards the note.
        const bool vc = !t.ending && t.part % 100 != 0;
        for (const auto& s : t.phonemes) {
            sounds.push_back({t.noteId, s.kind, QString::fromStdString(s.label), s.lead,
                              tempo.ticksAt(s.startSec), tempo.ticksAt(s.endSec), vc});
        }
        for (const auto& h : t.handles) {
            handles.push_back({t.noteId, h.kind, tempo.ticksAt(h.timeSec), tempo.ticksAt(h.edgeSec), h.naturalMs, h.part, vc});
        }
    }
    m_pianoRoll->setPhonemes(std::move(sounds), std::move(handles));
}

} // namespace utau::ui

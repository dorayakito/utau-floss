// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// MainWindow: editing the entries of oto.ini and the .frq files.
#include "ui/mainwindow/MainWindow.hpp"
#include "core/model/TempoMap.hpp"
#include "ui/widgets/ToolBarControls.hpp"
#include "ui/app/AppStyle.hpp"
#include "ui/dialogs/SettingsDialog.hpp"
#include <set>
#include <filesystem>
#include "ui/app/Translator.hpp"
#include "ui/widgets/PhoneMenu.hpp"
#include "core/formats/OtoParser.hpp"
#include "ui/widgets/OtoEditorWidget.hpp"
#include "ui/widgets/OtoSheet.hpp"
#include "ui/pianoroll/PianoRollWidget.hpp"
#include "ui/dialogs/VoicebankDialogs.hpp"
#include "ui/pianoroll/SidePreviews.hpp"

#include "ui/app/FileDialogs.hpp"
#include <functional>
#include <cmath>
#include "core/tools/BankCheck.hpp"
#include "audio/engine/VoicebankCache.hpp"
#include "audio/analysis/FrqAnalysis.hpp"
#include <QMessageBox>
#include <QPointer>
#include <QProgressDialog>
#include <QTimer>
#include <atomic>
#include <mutex>
#include <thread>
#include "ui/widgets/StartPage.hpp"
#include <QMessageBox>

#include <algorithm>
#include <filesystem>
#include <QStatusBar>
#include <QPushButton>

namespace utau::ui {

void MainWindow::openOtoEntry(int entry) {
    if (entry < 0 || entry >= static_cast<int>(m_voicebank.entries.size())) return;
    m_otoEditorEntry = entry;
    const auto& oto = m_voicebank.entries[static_cast<size_t>(entry)];
    const auto wav = m_vbCache.getWav(oto.wavFile);
    const bool onDisk = std::filesystem::exists(core::frqPathForWav(m_vbCache.resolveWavPath(oto.wavFile)));
    m_otoEditor->setEntry(oto, wav, wav ? m_vbCache.getFrq(oto.wavFile, *wav) : nullptr, onDisk);
}

void MainWindow::onOtoFrqEdited(const core::OtoEntry& entry, const core::FrqData& frq, bool save) {
    // The renders use the table being drawn at once; the file is written only when asked.
    stopAudioWork();
    m_vbCache.setFrq(entry.wavFile, std::make_shared<core::FrqData>(frq));
    m_synth.clearCache();
    if (!save) return;
    const std::string path = core::frqPathForWav(m_vbCache.resolveWavPath(entry.wavFile));
    if (core::saveFrqFile(path, frq)) statusBar()->showMessage(T("Saved %1").arg(QString::fromStdString(path)));
    else QMessageBox::warning(this, T("Save Error"), T("Could not write %1.").arg(QString::fromStdString(path)));
}

void MainWindow::generateAllFrq(int method, const std::vector<std::string>& only) {
    if (m_voicebank.entries.empty()) return;
    std::vector<std::string> wavs = only;
    if (wavs.empty()) {
        std::set<std::string> seen;
        for (const auto& e : m_voicebank.entries) {
            if (!e.wavFile.empty() && seen.insert(e.wavFile).second) wavs.push_back(e.wavFile);
        }
    }
    int existing = 0;
    for (const auto& w : wavs) existing += std::filesystem::exists(core::frqPathForWav(m_vbCache.resolveWavPath(w))) ? 1 : 0;
    const auto chosen = static_cast<audio::FrqMethod>(method);
    const QString name = chosen == audio::FrqMethod::Pyin      ? QStringLiteral("pYIN")
                         : chosen == audio::FrqMethod::Harvest ? QStringLiteral("Harvest")
                         : chosen == audio::FrqMethod::Dio     ? QStringLiteral("DIO + StoneMask")
                                                               : T("Autocorrelation");
    bool replace = true;
    if (existing > 0) {
        QMessageBox box(QMessageBox::Question, T("Generate FRQ"),
                        T("%1 of the %2 WAVs already have a .frq file. Replace them with the %3 analysis?")
                            .arg(existing).arg(wavs.size()).arg(name),
                        QMessageBox::NoButton, this);
        auto* all = box.addButton(T("Replace All"), QMessageBox::AcceptRole);
        auto* missing = box.addButton(T("Only the Missing Ones"), QMessageBox::AcceptRole);
        box.addButton(QMessageBox::Cancel);
        box.exec();
        if (box.clickedButton() == missing) replace = false;
        else if (box.clickedButton() != all) return;
        if (!replace && existing == static_cast<int>(wavs.size())) return;
    }

    struct Job {
        std::vector<std::string> rel, full;
        std::atomic<size_t> next{0};
        std::atomic<int> done{0}, failed{0}, running{0};
        std::atomic<bool> cancel{false};
        std::mutex mutex;
        std::vector<std::pair<std::string, std::shared_ptr<core::FrqData>>> made;
    };
    auto job = std::make_shared<Job>();
    for (const auto& w : wavs) {
        const std::string full = m_vbCache.resolveWavPath(w);
        if (!replace && std::filesystem::exists(core::frqPathForWav(full))) continue;
        job->rel.push_back(w);
        job->full.push_back(full);
    }
    const int total = static_cast<int>(job->rel.size());
    if (total == 0) return;
    const std::string bankRoot = m_vbCache.rootDir();

    QPointer<QProgressDialog> progress = new QProgressDialog(T("Analysing the pitch with %1...").arg(name), T("Cancel"), 0, total, this);
    progress->setWindowModality(Qt::WindowModal);
    progress->setMinimumDuration(0);
    progress->setAttribute(Qt::WA_DeleteOnClose);
    connect(progress, &QProgressDialog::canceled, this, [job]() { job->cancel = true; });

    const int workers = std::clamp(static_cast<int>(std::thread::hardware_concurrency()), 1, 8);
    job->running = workers;
    for (int t = 0; t < workers; ++t) {
        m_background.run([job, chosen](const std::atomic<bool>& stop) {
            for (size_t i; !stop && !job->cancel && (i = job->next++) < job->rel.size();) {
                core::WavData wav;
                if (!core::loadWavFile(job->full[i], wav) || wav.samples.empty()) {
                    ++job->failed;
                } else {
                    auto frq = std::make_shared<core::FrqData>(audio::analyzeFrq(wav, chosen));
                    if (core::saveFrqFile(core::frqPathForWav(job->full[i]), *frq)) {
                        std::lock_guard<std::mutex> lock(job->mutex);
                        job->made.emplace_back(job->rel[i], std::move(frq));
                    } else {
                        ++job->failed;
                    }
                }
                ++job->done;
            }
            --job->running;
        });
    }
    // The workers only count; a timer shows the count and, at the end, hands the tables to the renders.
    auto* poll = new QTimer(this);
    connect(poll, &QTimer::timeout, this, [this, poll, progress, job, total, name, bankRoot]() {
        if (progress) progress->setValue(std::min(job->done.load(), total - 1));
        if (job->running > 0) return;
        poll->stop();
        poll->deleteLater();
        if (progress) progress->close();
        // The files are written either way; the tables go to the renders only if the bank is still open.
        if (m_vbCache.rootDir() == bankRoot) {
            stopAudioWork();
            std::lock_guard<std::mutex> lock(job->mutex);
            for (auto& [rel, frq] : job->made) m_vbCache.setFrq(rel, frq);
            m_synth.clearCache();
            if (m_otoEditorEntry >= 0) openOtoEntry(m_otoEditorEntry);
        }
        const int written = static_cast<int>(job->made.size());
        QString msg = T("%1: %2 .frq file(s) written").arg(name).arg(written);
        if (job->failed > 0) msg += T(", %1 failed").arg(job->failed.load());
        if (job->cancel) msg += T(" (cancelled)");
        statusBar()->showMessage(msg);
    });
    poll->start(100);
}

void MainWindow::applyOtoChange() {
    stopAudioWork();
    m_vbCache.setVoicebank(m_voicebank);
    m_synth.clearCache();
    refreshVoiceColors();
    refreshCrossfades();
    if (m_bankModel) m_bankModel->touch();
    if (m_sideBankModel) m_sideBankModel->touch();
}

QList<int> MainWindow::selectedBankEntries() const {
    QList<int> out;
    if (!m_bankTable || !m_bankModel) return out;
    std::set<int> rows;
    for (const QModelIndex& i : m_bankTable->selectionModel()->selectedIndexes()) rows.insert(i.row());
    if (rows.empty() && m_bankTable->currentIndex().isValid()) rows.insert(m_bankTable->currentIndex().row());
    for (int r : rows) {
        const int e = m_bankModel->entryAt(r);
        if (e >= 0) out << e;
    }
    return out;
}

void MainWindow::onBankCellEdited(int entry) {
    m_otoUnsaved = true;
    applyOtoChange();
    if (entry == m_otoEditorEntry) openOtoEntry(entry);
    if (entry == m_sideBankEntry) showSideBankEntry(entry);
    statusBar()->showMessage(T("Changed values are used at once; save to keep them in oto.ini."), 4000);
}

void MainWindow::renameCurrentBankEntry() {
    const QModelIndex cur = m_bankTable->currentIndex();
    if (!cur.isValid()) return;
    const QModelIndex alias = m_bankModel->index(cur.row(), 0);
    m_bankTable->setCurrentIndex(alias);
    m_bankTable->edit(alias);
}

void MainWindow::bankEntriesChanged(int select) {
    // Indices moved: what pointed at an entry by number starts over.
    m_problemEntries.clear();
    m_sideBankEntry = -1;
    m_otoEditorEntry = -1;
    m_otoUnsaved = true;
    applyBankFilter();
    applySideBankFilter();
    applyOtoChange();
    if (select >= 0) {
        const int row = m_bankModel->rowOf(select);
        if (row >= 0) {
            m_bankTable->setCurrentIndex(m_bankModel->index(row, 0));
            m_bankTable->scrollTo(m_bankModel->index(row, 0));
        }
        openOtoEntry(select);
    }
}

void MainWindow::duplicateBankEntries(const QList<int>& entries) {
    if (entries.isEmpty()) return;
    std::set<std::string> taken;
    for (const auto& e : m_voicebank.entries) taken.insert(e.alias);
    std::vector<int> sorted(entries.begin(), entries.end());
    std::sort(sorted.begin(), sorted.end());
    // Each copy goes right after its alias, with a name of its own ("か_2").
    int lastInserted = -1, shift = 0;
    for (int e : sorted) {
        const int at = e + shift;
        core::OtoEntry copy = m_voicebank.entries[static_cast<size_t>(at)];
        std::string name;
        for (int n = 2;; ++n) {
            name = copy.alias + "_" + std::to_string(n);
            if (!taken.count(name)) break;
        }
        taken.insert(name);
        copy.alias = name;
        m_voicebank.entries.insert(m_voicebank.entries.begin() + at + 1, std::move(copy));
        lastInserted = at + 1;
        ++shift;
    }
    bankEntriesChanged(lastInserted);
    statusBar()->showMessage(T("%1 alias(es) duplicated. Save oto.ini to keep them.").arg(entries.size()));
    if (entries.size() == 1) renameCurrentBankEntry();
}

void MainWindow::deleteBankEntries(const QList<int>& entries) {
    if (entries.isEmpty()) return;
    const QString question = entries.size() == 1
        ? T("Delete the alias %1 from oto.ini? (The WAV file stays.)")
              .arg(QString::fromStdString(m_voicebank.entries[static_cast<size_t>(entries.first())].alias))
        : T("Delete %1 aliases from oto.ini? (The WAV files stay.)").arg(entries.size());
    if (QMessageBox::question(this, T("Delete Aliases"), question, QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
        != QMessageBox::Yes) {
        return;
    }
    std::vector<int> sorted(entries.begin(), entries.end());
    std::sort(sorted.rbegin(), sorted.rend());
    for (int e : sorted) {
        if (e >= 0 && static_cast<size_t>(e) < m_voicebank.entries.size()) m_voicebank.entries.erase(m_voicebank.entries.begin() + e);
    }
    const int next = std::min(sorted.back(), static_cast<int>(m_voicebank.entries.size()) - 1);
    bankEntriesChanged(next);
    statusBar()->showMessage(T("%1 alias(es) deleted. Save oto.ini to make it final.").arg(entries.size()));
}

void MainWindow::onOtoEntryEdited(const core::OtoEntry& updated) {
    if (m_otoEditorEntry < 0 || static_cast<size_t>(m_otoEditorEntry) >= m_voicebank.entries.size()) return;
    core::OtoEntry& entry = m_voicebank.entries[static_cast<size_t>(m_otoEditorEntry)];
    // The alias field reports when it loses the focus, changed or not.
    const auto differs = [](double a, double b) { return std::abs(a - b) > 0.005; };
    if (entry.alias != updated.alias || differs(entry.offsetMs, updated.offsetMs) || differs(entry.consonantMs, updated.consonantMs) ||
        differs(entry.cutoffMs, updated.cutoffMs) || differs(entry.preutteranceMs, updated.preutteranceMs) ||
        differs(entry.overlapMs, updated.overlapMs)) {
        m_otoUnsaved = true;
    }
    entry = updated;
    applyOtoChange();
    if (m_sideBankEntry == m_otoEditorEntry) showSideBankEntry(m_sideBankEntry);
}

void MainWindow::onOtoAuditionRequested(const core::OtoEntry& entry, int playMode, int noteNum) {
    auto wav = m_vbCache.getWav(entry.wavFile);
    if (!wav || wav->samples.empty() || wav->sampleRate <= 0) return;
    if (m_playing) onPause(); // the song would keep playing over it
    if (playMode == OtoEditorWidget::PlayRaw) {
        // The slice as recorded: from the offset to the cutoff, with short fades at both ends.
        const double sr = wav->sampleRate;
        const double totalMs = wav->samples.size() * 1000.0 / sr;
        const double endMs = entry.cutoffMs < 0.0 ? entry.offsetMs - entry.cutoffMs : totalMs - entry.cutoffMs;
        const size_t from = static_cast<size_t>(std::clamp(entry.offsetMs, 0.0, totalMs) * sr / 1000.0);
        const size_t to = static_cast<size_t>(std::clamp(endMs, entry.offsetMs, totalMs) * sr / 1000.0);
        if (to <= from + 2) return;
        std::vector<float> slice(wav->samples.begin() + static_cast<long>(from), wav->samples.begin() + static_cast<long>(to));
        const size_t fade = std::min(slice.size() / 2, static_cast<size_t>(sr * 0.005));
        for (size_t i = 0; i < fade; ++i) {
            const float g = static_cast<float>(i) / static_cast<float>(fade);
            slice[i] *= g;
            slice[slice.size() - 1 - i] *= g;
        }
        m_player.playBuffer(std::move(slice), wav->sampleRate);
        return;
    }
    std::shared_ptr<audio::IResampler> chosen;
    switch (playMode) {
    case OtoEditorWidget::PlayCurrent: chosen = m_synth.resampler(); break;
    case OtoEditorWidget::PlayBuiltin: chosen = std::make_shared<audio::BuiltinResampler>(); break;
    case OtoEditorWidget::PlayWorld4utau: chosen = std::make_shared<audio::W4uResampler>(); break;
    case OtoEditorWidget::PlayMacres: chosen = std::make_shared<audio::MacresResampler>(); break;
    default: break; // Tainah
    }
    // Not here: an external resampler may take long.
    AuditionJob job;
    job.cache = &m_vbCache;
    job.generation = ++m_auditionGeneration;
    job.render = [this, entry, wav, noteNum, chosen, frq = m_vbCache.getFrq(entry.wavFile, *wav), path = m_vbCache.resolveWavPath(entry.wavFile)]() {
        return m_synth.renderOtoPreview(entry, *wav, noteNum, 650.0, chosen.get(), frq, path, &m_auditionCancel);
    };
    requestAudition(std::move(job));
}

bool MainWindow::maybeSaveOto() {
    if (!m_otoUnsaved) return true;
    const auto res = QMessageBox::question(
        this, T("Unsaved Changes"),
        T("The voicebank's oto.ini has unsaved changes. Save before continuing?"),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
    if (res == QMessageBox::Cancel) return false;
    if (res == QMessageBox::Save) {
        onOtoSaveRequested();
        return !m_otoUnsaved;
    }
    m_otoUnsaved = false;
    return true;
}

void MainWindow::onOtoSaveRequested() {
    if (m_otoFilePath.empty() && m_voicebank.rootDir.empty()) return;

    const int row = m_otoEditorEntry;
    if (row >= 0 && static_cast<size_t>(row) < m_voicebank.entries.size()) {
        m_voicebank.entries[static_cast<size_t>(row)] = m_otoEditor->entry();
    }

    namespace fs = std::filesystem;
    bool allSaved = true;
    if (!m_voicebank.rootDir.empty()) {
        std::map<fs::path, std::vector<core::OtoEntry>> grouped;
        // Every oto.ini the aliases came from is written again, an emptied one too: else the aliases
        // deleted from it would come back with the next load.
        // Each goes back to the file it was read from, whatever the case of its name (OTO.INI).
        std::map<fs::path, fs::path> fileOf;
        for (const auto& file : m_voicebank.otoFiles) {
            std::error_code ec;
            const fs::path relDir = fs::relative(fs::path(file).parent_path(), m_voicebank.rootDir, ec);
            if (ec) continue;
            const fs::path key = relDir == "." ? fs::path() : relDir;
            grouped[key];
            fileOf[key] = file;
        }
        for (const auto& e : m_voicebank.entries) {
            const fs::path rel(e.wavFile);
            const fs::path parent = rel.parent_path();
            core::OtoEntry local = e;
            local.wavFile = rel.filename().string();
            grouped[parent].push_back(std::move(local));
        }
        for (const auto& [subDir, entries] : grouped) {
            const auto known = fileOf.find(subDir);
            const fs::path target = known != fileOf.end() ? known->second
                : subDir.empty() ? (fs::path(m_voicebank.rootDir) / "oto.ini")
                                 : (fs::path(m_voicebank.rootDir) / subDir / "oto.ini");
            if (!core::saveOtoIniFile(target.string(), entries)) {
                allSaved = false;
            } else if (known == fileOf.end()) {
                m_voicebank.otoFiles.push_back(target.string()); // a new one: written again next time
            }
        }
    } else {
        allSaved = core::saveOtoIniFile(m_otoFilePath, m_voicebank.entries);
    }

    stopAudioWork();
    m_vbCache.setVoicebank(m_voicebank);
    m_synth.clearCache();
    refreshVoiceColors();
    if (m_bankModel) m_bankModel->touch();
    if (m_sideBankModel) m_sideBankModel->touch();
    m_otoUnsaved = !allSaved;
    if (m_sideBankEntry >= 0) showSideBankEntry(m_sideBankEntry);
    m_pianoRoll->update();

    if (allSaved) {
        statusBar()->showMessage(T("Saved oto.ini and applied changes to voicebank and Piano Roll."));
    } else {
        QMessageBox::warning(this, T("Save Error"), T("Could not write one or more oto.ini files."));
    }
}

} // namespace utau::ui

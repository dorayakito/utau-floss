// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/system/CrashLog.hpp"
#include "ui/mainwindow/MainWindow.hpp"
#include "ui/app/Translator.hpp"
#include "core/formats/ReaperProject.hpp"
#include "core/system/AtomicFile.hpp"
#include "core/model/LayerColors.hpp"
#include "core/system/TempFiles.hpp"

#include "core/formats/UstxParser.hpp"
#include "core/formats/ProjectImport.hpp"
#include "core/formats/ProjectExport.hpp"
#include <QLabel>
#include <QDir>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QDir>
#include <limits>
#include <set>
#include <cmath>
#include "core/formats/Mp3.hpp"
#include "core/formats/Ffmpeg.hpp"
#include "core/system/TempFiles.hpp"
#include "ui/dialogs/ExportDialog.hpp"
#include "ui/dialogs/ExportNames.hpp"
#include "ui/dialogs/ReportDialog.hpp"
#include "ui/app/FeatureManager.hpp"
#include "ui/dialogs/ExportProgressDialog.hpp"
#include <algorithm>
#include "core/formats/UflossFile.hpp"
#include "core/formats/UstParser.hpp"
#include "ui/showcase/ShowcaseFile.hpp"
#include "UtauVersion.hpp"
#include "core/formats/UstWriter.hpp"
#include "core/formats/WavFile.hpp"
#include "ui/pianoroll/PianoRollWidget.hpp"
#include "tainah.h"

#include <QCheckBox>
#include <QCoreApplication>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include "ui/app/FileDialogs.hpp"
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QClipboard>
#include <QComboBox>
#include <QSignalBlocker>
#include <QGuiApplication>
#include <QLocale>
#include <QPushButton>
#include <QStatusBar>
#include <QThread>

#include <atomic>
#include <filesystem>
#include <thread>

namespace utau::ui {

void MainWindow::loadDemoProject() {
    m_projectPath.clear();
    forgetShowcase();
    m_project = core::Project{};
    m_project.name = "Demo UTAU FLOSS";
    m_project.tempo = m_settings.defaultTempo;
    m_project.globalFlags = m_settings.defaultFlags.toStdString();

    const std::vector<std::pair<std::string, int>> demo = {
        {"a", 60}, {"i", 62}, {"u", 64}, {"e", 65}, {"o", 67}
    };
    int tick = 0, id = 1;
    for (const auto& [lyric, pitch] : demo) {
        core::Note n;
        n.id = id++;
        n.startTick = tick;
        n.lengthTicks = core::kTicksPerBeat;
        n.noteNum = pitch;
        n.lyric = lyric;
        n.intensity = 100 + (id % 3) * 15;
        m_project.activeTrack().notes.push_back(n);
        tick += core::kTicksPerBeat;
    }

    m_bpmSpin->blockSignals(true);
    m_bpmSpin->setValue(m_project.tempo);
    m_bpmSpin->blockSignals(false);
    m_globalFlagsEdit->blockSignals(true);
    m_globalFlagsEdit->setText(m_settings.defaultFlags);
    m_globalFlagsEdit->blockSignals(false);

    applyProjectToUi();
    resetHistory();
    setDirty(false);
}

void MainWindow::setDirty(bool dirty) {
    m_isDirty = dirty;
    if (!dirty) m_recovery.clear(); // saved, or another project was opened
    updateWindowTitle();
}

void MainWindow::updateWindowTitle() {
    const QString fileLabel = m_projectPath.isEmpty()
        ? "Untitled"
        : QFileInfo(m_projectPath).fileName();
    setWindowTitle(T("%1%2 - UTAU FLOSS").arg(m_isDirty ? "*" : "").arg(fileLabel));
    m_fileLabel->setText((m_isDirty ? QStringLiteral("*") : QString()) + fileLabel);
    placeFileLabel();
    updateDiscord();
}

void MainWindow::refreshRecentMenu() {
    if (!m_recentMenu) return;
    m_recentMenu->clear();
    if (m_settings.recentProjects.isEmpty()) {
        auto* emptyAct = m_recentMenu->addAction(T("(No recent projects)"));
        emptyAct->setEnabled(false);
        return;
    }
    for (const QString& path : m_settings.recentProjects) {
        m_recentMenu->addAction(path, this, [this, path]() {
            if (maybeSaveChanges()) {
                openProjectPath(path);
            }
        });
    }
    m_recentMenu->addSeparator();
    m_recentMenu->addAction(T("Clear Recent Projects"), this, [this]() {
        m_settings.recentProjects.clear();
        m_settings.save();
        refreshRecentMenu();
    });
}

bool MainWindow::maybeSaveChanges() {
    if (!m_isDirty) return true;
    const auto res = QMessageBox::question(
        this, T("Unsaved Changes"),
        T("The current project has unsaved changes. Save before continuing?"),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
    if (res == QMessageBox::Cancel) return false;
    if (res == QMessageBox::Save) {
        onSaveProject();
        return !m_isDirty;
    }
    return true;
}

void MainWindow::pushUndoSnapshot() {
    if (m_applyingHistory) return;
    syncActiveTrackFromRoll();
    if (m_history.record(m_project, static_cast<size_t>(std::max(16, m_settings.undoSteps)))) setDirty(true);
}

void MainWindow::resetHistory() {
    // Called when another project is opened.
    clearLoop();
    m_ignoredJunctions.clear();
    m_analysis.reset();
    m_fix.reset();
    m_selectedJunction = -1;
    m_pickJunction = true;
    m_wavePeaks.clear();
    m_pianoRoll->setWaveform({}, 1.0);
    m_pianoRoll->setPhonemes({}, {});
    showJunctions();
    m_pickJunction = true;
    m_pianoRoll->showNotesFromTop();
    syncActiveTrackFromRoll();
    m_history.reset(m_project);
}

void MainWindow::applyProjectToUi() {
    const bool prevApplying = m_applyingHistory;
    m_applyingHistory = true;
    m_project.normalizeTracks();

    m_bpmSpin->blockSignals(true);
    m_bpmSpin->setValue(m_project.tempo);
    m_bpmSpin->blockSignals(false);
    m_mode2Check->blockSignals(true);
    m_mode2Check->setChecked(m_project.mode2);
    m_mode2Check->blockSignals(false);
    m_globalFlagsEdit->blockSignals(true);
    m_globalFlagsEdit->setText(QString::fromStdString(m_project.globalFlags));
    m_globalFlagsEdit->blockSignals(false);

    m_pianoRoll->setTempoMap(core::tempoMapOf(m_project));
    m_pianoRoll->setMode2(m_project.mode2);
    refreshLayersList();
    const auto& active = m_project.activeTrack();
    m_pianoRoll->setNotes(active.notes);
    updateGhostTracks();
    loadPhonemizer();
    syncSingerDisplay();
    refreshCrossfades();
    effectsFollowProject();
    m_applyingHistory = prevApplying;
}

void MainWindow::showEditor() {
    m_pages->setCurrentWidget(m_editorPage);
    updateDiscord();
}

void MainWindow::showStart() {
    m_startPage->setRecent(m_settings.recentProjects);
    refreshStartBanks();
    m_pages->setCurrentIndex(0); // the start page, in its scroll area
    updateDiscord();
}

void MainWindow::onNewProject() {
    if (!maybeSaveChanges()) return;
    showEditor();
    onStop();
    m_projectPath.clear();
    forgetShowcase();
    m_project = core::Project{};
    m_project.tempo = m_settings.defaultTempo;
    m_project.globalFlags = m_settings.defaultFlags.toStdString();
    applyProjectToUi();
    resetHistory();
    setDirty(false);
    statusBar()->showMessage(T("New project created."));
}

// Old projects stored automation by track, tick and pitch in a JSON sidecar.
// New saves (including recovery copies) carry the curves in the UST itself.
namespace {

std::vector<core::ValuePoint> curvePointsFrom(const QJsonValue& v) {
    std::vector<core::ValuePoint> pts;
    for (const auto& item : v.toArray()) {
        const QJsonArray pair = item.toArray();
        if (pair.size() == 2) pts.push_back(core::ValuePoint{pair[0].toDouble(), pair[1].toDouble()});
    }
    return pts;
}

bool readLegacyCurves(const QString& path, core::Project& project) {
    QFile file(path);
    if (!file.exists()) return true;
    if (!file.open(QIODevice::ReadOnly)) return false;
    const auto bytes = file.read(core::kMaxUstBytes + 1);
    if (bytes.size() > static_cast<qsizetype>(core::kMaxUstBytes) || file.error() != QFile::NoError) return false;
    const QJsonValue entries = QJsonDocument::fromJson(bytes).object().value("notes");
    if (!entries.isArray()) return false;
    for (const auto& entry : entries.toArray()) {
        const auto o = entry.toObject();
        const int t = o["track"].toInt(-1);
        if (t < 0 || t >= static_cast<int>(project.tracks.size())) continue;
        auto& notes = project.tracks[t].notes;
        const int tick = o["startTick"].toInt(-1);
        auto it = std::lower_bound(notes.begin(), notes.end(), tick,
                                   [](const auto& n, int pos) { return n.startTick < pos; });
        for (; it != notes.end() && it->startTick == tick; ++it) {
            if (it->noteNum != o["noteNum"].toInt(-1)) continue;
            it->intensityCurve = curvePointsFrom(o["intensity"]);
            it->modulationCurve = curvePointsFrom(o["modulation"]);
            break;
        }
    }
    return true;
}

} // namespace

namespace {

/// The file dialog filter: every format the project import reads, then each one on its own.
QString projectFileFilter() {
    const std::pair<const char*, const char*> kinds[] = {
        {"UTAU FLOSS Project", "*.ufloss"}, {"UTAU Sequence", "*.ust"},        {"OpenUtau Project", "*.ustx"},  {"MIDI", "*.mid *.midi"},
        {"VOCALOID2", "*.vsq"},            {"VOCALOID3 / 4", "*.vsqx"},      {"VOCALOID5 / 6", "*.vpr"},
        {"CeVIO", "*.ccs"},                {"Synthesizer V Studio", "*.svp"}, {"UtaFormatix Data", "*.ufdata"},
        {"TuneLab", "*.tlp"},              {"DiffSinger", "*.ds"},           {"DiffScope", "*.dspx"},
        {"MusicXML", "*.musicxml *.xml"},  {"LRC lyrics", "*.lrc"},         {"SRT subtitles", "*.srt"},
    };
    QStringList all;
    QStringList each;
    for (const auto& [name, glob] : kinds) {
        all << QString::fromLatin1(glob);
        each << QStringLiteral("%1 (%2)").arg(T(name), QString::fromLatin1(glob));
    }
    each.prepend(T("Projects") + QStringLiteral(" (") + all.join(QLatin1Char(' ')) + QLatin1Char(')'));
    each << T("All Files") + QStringLiteral(" (*)");
    return each.join(QStringLiteral(";;"));
}

} // namespace

void MainWindow::onOpenProject() {
    if (!maybeSaveChanges()) return;
    const QString path = utau::ui::getOpenFileName(this, T("Open Project"), QString(), projectFileFilter());
    if (!path.isEmpty()) {
        openProjectPath(path);
    }
}

void MainWindow::onImportUstx() {
    if (!maybeSaveChanges()) return;
    const QString path = utau::ui::getOpenFileName(this, T("Import Project"), QString(), projectFileFilter());
    if (path.isEmpty()) return;
    showEditor();
    openImportedPath(path);
}

void MainWindow::openImportedPath(const QString& path) {
    // "Import Project" offers our own format too: that one is opened, the importer does not read it.
    if (QFileInfo(path).suffix().compare(QLatin1String("ufloss"), Qt::CaseInsensitive) == 0) {
        openProjectPath(path);
        return;
    }
    core::ProjectImport imported;
    std::string error;
    if (!core::importProjectFile(path.toStdString(), imported, error)) {
        QMessageBox::warning(this, T("Import Failed"), TCore(error));
        return;
    }

    onStop();
    m_recovery.clear(); // the copy was of the project being left
    m_project = std::move(imported.project);
    // An imported project has no file of its own yet, so the next save asks for a location.
    m_projectPath.clear();
    forgetShowcase();
    applyProjectToUi();
    resetHistory();
    setDirty(true);

    if (!imported.warnings.empty()) {
        QStringList lines;
        for (const auto& w : imported.warnings) lines << TCore(w);
        QMessageBox::information(this, T("Imported with notes"),
                                 T("Some features were not imported:\n\n- ") + lines.join("\n- "));
    }
    size_t totalNotes = 0;
    for (const auto& t : m_project.tracks) totalNotes += t.notes.size();
    statusBar()->showMessage(T("Imported %1 (%2 notes, %3 layers)")
                                 .arg(path).arg(totalNotes).arg(m_project.tracks.size()));
}

void MainWindow::openProjectPath(const QString& path) {
    if (!QFileInfo::exists(path)) {
        QMessageBox::warning(this, T("File Not Found"), T("Could not find '%1'.").arg(path));
        m_settings.recentProjects.removeAll(path);
        m_settings.save();
        refreshRecentMenu();
        return;
    }
    showEditor();
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix != "ust" && suffix != "ufloss") {
        openImportedPath(path);
        return;
    }

    core::UflossDocument opened;
    if (suffix == "ufloss") {
        std::string error;
        if (!core::loadUflossFile(QFileInfo(path).absoluteFilePath().toStdString(), opened, error)) {
            QMessageBox::warning(this, T("Import Failed"), TCore(error));
            return;
        }
    } else {
        bool embeddedCurves;
        if (!core::loadUstFile(path.toStdString(), opened.project, embeddedCurves)) {
            QMessageBox::warning(this, T("Import Failed"),
                                 T("Cannot open %1. Check the file format, size and permissions.").arg(path));
            return;
        }
        const auto sidecar = path + ".curves.json";
        if (!embeddedCurves && !readLegacyCurves(sidecar, opened.project)) {
            QMessageBox::warning(this, T("Import Failed"),
                                 T("Could not load the automation curves from %1.").arg(sidecar));
        }
        // Imported before the layers had colors of their own: every one was left with the default.
        auto& tracks = opened.project.tracks;
        if (std::all_of(tracks.begin(), tracks.end(), [](const core::Track& t) { return t.color == core::Track{}.color; })) {
            core::giveLayersOwnColors(tracks);
        }
    }
    showDocument(std::move(opened), path);

    m_settings.addRecentProject(path);
    m_settings.save();
    refreshRecentMenu();
    setDirty(false);
    size_t totalNotes = 0;
    for (const auto& t : m_project.tracks) totalNotes += t.notes.size();
    QString message = T("Loaded %1 (%2 notes, %3 layers)").arg(path).arg(totalNotes).arg(m_project.tracks.size());
    if (!m_missingSinger.empty()) {
        message += QStringLiteral(" ") + T("The project's singer is not on this computer: %1")
                                             .arg(QString::fromStdString(m_missingSingerName));
    }
    statusBar()->showMessage(message);
}

void MainWindow::forgetShowcase() {
    m_showcase.reset();
    m_showcaseOwn = m_ustNoticeShown = false;
    m_missingSinger.clear();
    m_missingSingerName.clear();
}

void MainWindow::showDocument(core::UflossDocument doc, const QString& path) {
    onStop();
    forgetShowcase();
    m_projectPath = path;
    m_project = std::move(doc.project);
    // It follows the file's name: saved under another one, it changes too.
    if (m_project.name == QFileInfo(path).completeBaseName().toStdString()) m_project.name = core::Project{}.name;
    if (doc.showcase.isObject()) {
        const QString folder = path.isEmpty() ? QString() : QFileInfo(path).absolutePath();
        m_showcase = showcaseFromJson(doc.showcase, folder.toStdString());
        m_showcaseOwn = true;
    } else if (ShowcaseLyricEdits edits = loadLyricEdits(path.isEmpty() ? QString() : QFileInfo(path).absoluteFilePath(), m_project);
               !edits.isEmpty()) {
        m_showcase = ShowcaseStyle::load();
        m_showcase->lyricEdits = std::move(edits);
    }
    applyProjectToUi();
    resetHistory();

    if (path.endsWith(QLatin1String(".ufloss"), Qt::CaseInsensitive) && !m_project.voiceDir.empty() &&
        m_project.voiceDir != m_vbCache.rootDir()) {
        const QString dir = QString::fromStdString(m_project.voiceDir);
        if (audio::isUtauVoicebank(m_project.voiceDir)) {
            loadVoicebankDirectory(dir);
            const QSignalBlocker blocker(m_singerCombo);
            m_singerCombo->setCurrentIndex(std::max(0, m_singerCombo->findData(m_settings.lastVoicebankDir)));
        } else {
            const auto name = doc.singerNames.find(m_project.voiceDir);
            m_missingSinger = m_project.voiceDir;
            m_missingSingerName = name != doc.singerNames.end() ? name->second : QFileInfo(dir).fileName().toStdString();
        }
    }
    if (!doc.warnings.empty()) {
        QStringList lines;
        for (const auto& w : doc.warnings) lines << TCore(w);
        QMessageBox::warning(this, T("Open Project"), lines.join(QLatin1Char('\n')));
    }
}

core::UflossDocument MainWindow::projectDocument(const QString& path) const {
    core::UflossDocument doc;
    doc.project = m_project;
    doc.generator = std::string("UTAU FLOSS ") + UTAU_VERSION;
    // A project never named takes the name of its file, for the programs that show one.
    if (doc.project.name == core::Project{}.name && !path.isEmpty()) {
        doc.project.name = QFileInfo(path).completeBaseName().toStdString();
    }
    // The singer is chosen in the window, not in the project. One that is not here is still asked for.
    if (!m_missingSinger.empty()) {
        doc.project.voiceDir = m_missingSinger;
        doc.singerNames[m_missingSinger] = m_missingSingerName;
    } else if (!m_vbCache.rootDir().empty()) {
        doc.project.voiceDir = m_vbCache.rootDir();
        doc.singerNames[m_vbCache.rootDir()] = m_voicebank.name;
    }
    for (const auto& [dir, voice] : m_layerVoices) {
        if (voice) doc.singerNames[dir] = voice->voicebank.name;
    }
    if (m_showcase) {
        doc.showcase = showcaseToJson(*m_showcase, path.isEmpty() ? std::string() : QFileInfo(path).absolutePath().toStdString());
    }
    return doc;
}

void MainWindow::onSaveProject() {
    if (m_projectPath.isEmpty()) {
        onSaveProjectAs();
        return;
    }
    saveProjectTo(m_projectPath);
}

void MainWindow::onAutosave() {
    // Recovery copy only: the project path, undo history and dirty flag are left untouched.
    if (!m_isDirty) return;
    syncActiveTrackFromRoll();
    if (m_recovery.write(projectDocument({}), m_projectPath)) {
        statusBar()->showMessage(T("Recovery copy saved: %1").arg(m_recovery.file()), 3000);
    } else {
        statusBar()->showMessage(T("Could not write the project file.") + " " + m_recovery.file(), 6000);
    }
}

namespace {
QString logFolder() {
    return QDir::toNativeSeparators(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/logs"));
}
} // namespace

void MainWindow::offerCrashReport() {
    if (core::takeCrashLog(logFolder().toStdString()).empty()) return;
    QMessageBox box(QMessageBox::Warning, T("The program closed unexpectedly"),
                    T("The last run ended with an error. You can report it to whoever looks after the program. "
                      "Nothing is sent by itself."),
                    QMessageBox::NoButton, this);
    QPushButton* reportIt = box.addButton(T("Report a Bug..."), QMessageBox::AcceptRole);
    box.addButton(T("Close"), QMessageBox::RejectRole);
    box.exec();
    if (box.clickedButton() == reportIt) reportBug();
}

namespace {
std::string problemReport() {
    return core::problemReport(logFolder().toStdString(), QDir::toNativeSeparators(QDir::homePath()).toStdString());
}
} // namespace

void MainWindow::reportBug() {
    ReportDialog(QString::fromStdString(problemReport()), ReportDialog::defaultService(), this).exec();
}

void MainWindow::copyProblemReport() {
    const std::string report = problemReport();
    if (report.empty()) return;
    QGuiApplication::clipboard()->setText(QString::fromStdString(report));
    statusBar()->showMessage(T("Report copied to the clipboard."), 5000);
}

void MainWindow::offerRecovery() {
    for (const RecoveryStore::Copy& copy : m_recovery.orphans()) {
        const QString name = copy.originalPath.isEmpty() ? T("Untitled") : QFileInfo(copy.originalPath).fileName();
        QMessageBox box(QMessageBox::Question, T("Recover project"),
                        T("The program was closed with unsaved changes to %1 (copy of %2). Recover them?")
                            .arg(name, QLocale().toString(copy.saved, QLocale::ShortFormat)),
                        QMessageBox::NoButton, this);
        QPushButton* recover = box.addButton(T("Recover"), QMessageBox::AcceptRole);
        QPushButton* discard = box.addButton(T("Discard"), QMessageBox::DestructiveRole);
        box.addButton(T("Later"), QMessageBox::RejectRole);
        box.setDefaultButton(recover);
        box.exec();
        if (box.clickedButton() == discard) {
            m_recovery.discard(copy.file);
            continue;
        }
        if (box.clickedButton() != recover) continue;

        core::UflossDocument loaded;
        bool embeddedCurves = false;
        std::string error;
        // Copies of versions up to rc.4 are .ust files.
        const bool read = copy.file.endsWith(QLatin1String(".ust")) ? core::loadUstFile(copy.file.toStdString(), loaded.project, embeddedCurves)
                                                                   : core::loadUflossFile(copy.file.toStdString(), loaded, error);
        if (!read) {
            QMessageBox::warning(this, T("Import Failed"),
                                 T("Cannot open %1. Check the file format, size and permissions.").arg(copy.file));
            continue;
        }
        showEditor();
        showDocument(std::move(loaded), copy.originalPath);
        setDirty(true); // not saved yet: the project file is as it was
        // The old copy goes only once this program holds one.
        if (m_recovery.write(projectDocument({}), m_projectPath)) m_recovery.discard(copy.file);
        return;
    }
}

void MainWindow::onSaveProjectAs() { saveProjectAs(false); }

void MainWindow::saveProjectAs(bool asUfloss) {
    // Every format a project can be written in: .ufloss and .ust are projects, the others copies.
    QStringList filters;
    for (const auto& f : core::exportFormats()) {
        filters << QStringLiteral("%1 (*.%2)").arg(T(f.name.c_str()), QString::fromStdString(f.extension));
    }
    const QString base = m_projectPath.isEmpty() ? QStringLiteral("project") : QFileInfo(m_projectPath).completeBaseName();
    const QString startDir = m_projectPath.isEmpty() ? QString() : QFileInfo(m_projectPath).absolutePath() + "/";
    // A .ust stays one unless another format is chosen; anything else starts as a .ufloss.
    const bool ust = !asUfloss && m_projectPath.endsWith(QLatin1String(".ust"), Qt::CaseInsensitive);
    QString chosen = filters[ust ? 1 : 0];
    QString path = utau::ui::getSaveFileName(this, T("Save As"), startDir + base + (ust ? ".ust" : ".ufloss"), filters.join(";;"), &chosen);
    if (path.isEmpty()) return;
    const int which = std::max(0, static_cast<int>(filters.indexOf(chosen)));
    const core::ExportFormat* format = core::exportFormatForExtension(QFileInfo(path).suffix().toStdString());
    if (!format) { // no extension, or one of no format: the filter chosen decides
        format = &core::exportFormats()[static_cast<size_t>(which)];
        path += "." + QString::fromStdString(format->extension);
    }
    if (format->id == "ufloss" || format->id == "ust") {
        saveProjectTo(path);
        return;
    }
    syncActiveTrackFromRoll();
    core::ExportReport report;
    std::string error;
    if (!core::exportProject(m_project, format->id, path.toStdString(), report, error)) {
        QMessageBox::warning(this, T("Save Error"), TCore(error));
        return;
    }
    statusBar()->showMessage(T("Saved as %1: %2").arg(T(format->name.c_str()), path));
    if (!report.notes.empty()) {
        QStringList lines;
        for (const auto& n : report.notes) lines << QStringLiteral("• ") + T(n.c_str());
        QMessageBox box(QMessageBox::Information, T("Saved as %1").arg(T(format->name.c_str())),
                        T("The project was written to %1. The open project is still the one you had. What this format keeps differently:")
                            .arg(QFileInfo(path).fileName()),
                        QMessageBox::Ok, this);
        box.setInformativeText(lines.join("\n"));
        box.exec();
    }
}

bool MainWindow::saveProjectTo(const QString& path) {
    syncActiveTrackFromRoll();
    const bool ust = path.endsWith(QLatin1String(".ust"), Qt::CaseInsensitive);
    const bool backingFx = std::any_of(m_project.backings.begin(), m_project.backings.end(),
                                       [](const core::BackingTrack& b) { return !b.effects.empty(); });
    if (ust && (m_showcaseOwn || backingFx) && !m_ustNoticeShown) {
        QStringList lost;
        if (m_showcaseOwn) lost << T("A .ust file does not keep the showcase of this project: title, range, pictures and look.");
        if (backingFx) lost << T("A .ust file does not keep the effects of the instrumentals.");
        QMessageBox box(QMessageBox::Information, T("Save as .ust"), lost.join(QLatin1Char('\n')),
                        QMessageBox::NoButton, this);
        box.setInformativeText(T("The .ufloss format keeps the whole project. A .ust opens in UTAU and other programs."));
        QPushButton* whole = box.addButton(T("Save as .ufloss..."), QMessageBox::AcceptRole);
        QPushButton* keep = box.addButton(T("Continue in .ust"), QMessageBox::DestructiveRole);
        box.addButton(QMessageBox::Cancel);
        box.setDefaultButton(whole);
        box.exec();
        if (box.clickedButton() == whole) {
            saveProjectAs(true);
            return !m_isDirty;
        }
        if (box.clickedButton() != keep) return false;
        m_ustNoticeShown = true;
    }
    const std::string file = QFileInfo(path).absoluteFilePath().toStdString();
    if (!(ust ? core::saveUstFile(file, m_project) : core::saveUflossFile(file, projectDocument(path)))) {
        QMessageBox::warning(this, T("Save Error"), T("Could not write the project file."));
        return false;
    }
    // The edited lyrics of a .ust are kept on this computer.
    if (ust && m_showcase) saveLyricEdits(QFileInfo(path).absoluteFilePath(), m_showcase->lyricEdits);
    m_projectPath = path;
    m_settings.addRecentProject(path);
    m_settings.save();
    refreshRecentMenu();
    setDirty(false);
    statusBar()->showMessage(T("Project saved to %1").arg(path));
    return true;
}

namespace {

/// An instrumental that goes into the mix.
struct ExportBacking {
    std::shared_ptr<const std::vector<float>> stereo; ///< With its effects
    double offsetSec = 0.0;
    float gain = 1.0f;
};

/// The samples as the file gets them: the channels asked for, the range plus its tail, the instrumentals
/// added where they play, normalized.
std::vector<float> finishExport(const audio::RenderResult& rendered, double startSec, double endSec, const ExportRequest& req,
                                const std::vector<ExportBacking>& backings) {
    const int rate = rendered.sampleRate;
    const size_t srcCh = static_cast<size_t>(std::max(1, rendered.channels));
    const size_t outCh = req.stereo ? 2 : 1;
    const size_t frames = rendered.samples.size() / srcCh;
    const auto want = static_cast<size_t>(std::llround((endSec - startSec + req.tailMs / 1000.0) * rate));
    std::vector<float> out(want * 2, 0.0f);
    for (size_t f = 0; f < std::min(frames, want); ++f) {
        const float* in = &rendered.samples[f * srcCh];
        out[f * 2] = in[0];
        out[f * 2 + 1] = srcCh >= 2 ? in[1] : in[0];
    }
    if (!backings.empty() && rate == audio::BackingAudio::kRate) {
        for (const ExportBacking& b : backings) {
            audio::mixBacking(out.data(), want, *b.stereo, std::llround((startSec - b.offsetSec) * rate), b.gain);
        }
        // A safety limit, not a normalizer: the sum of voices and instrumental can pass full scale.
        float peak = 0.0f;
        for (float v : out) peak = std::max(peak, std::abs(v));
        if (peak > 0.99f) {
            for (float& v : out) v *= 0.99f / peak;
        }
    }
    if (outCh == 1) {
        for (size_t f = 0; f < want; ++f) out[f] = 0.5f * (out[f * 2] + out[f * 2 + 1]);
        out.resize(want);
    }
    if (req.normalize) {
        float peak = 0.0f;
        for (float v : out) peak = std::max(peak, std::abs(v));
        if (peak > 1e-9f) {
            const auto gain = static_cast<float>(std::pow(10.0, req.normalizeDb / 20.0) / peak);
            for (float& v : out) v *= gain;
        }
    }
    return out;
}

} // namespace

void MainWindow::onExportWav() {
    onStop();
    syncActiveTrackFromRoll();

    ExportInfo info;
    info.projectName = m_projectPath.isEmpty() ? T("Untitled") : QFileInfo(m_projectPath).completeBaseName();
    info.tempo = core::tempoMapOf(m_project);
    int lastEnd = 0;
    for (const auto& t : m_project.tracks) {
        info.layers.push_back({QString::fromStdString(t.name), QColor(QString::fromStdString(t.color)), t.volume, t.pan, t.muted, t.solo});
        if (std::any_of(t.effects.begin(), t.effects.end(), [](const core::EffectSlot& e) { return !e.bypass; })) ++info.layersWithEffects;
        for (const auto& n : t.notes) lastEnd = std::max(lastEnd, n.startTick + n.lengthTicks);
    }
    info.wholeSec = info.tempo.secondsAt(lastEnd);
    // An instrumental that goes on after the last note makes the song that long.
    for (const core::BackingTrack& b : m_project.backings) {
        const auto decoded = m_backings.find(b.path);
        if (!b.muted && decoded) info.wholeSec = std::max(info.wholeSec, b.offsetMs / 1000.0 + decoded->durationSec());
    }
    const auto& selected = m_pianoRoll->selectedNoteIds();
    if (!selected.empty()) {
        int from = std::numeric_limits<int>::max(), to = 0;
        for (const auto& n : m_pianoRoll->notes()) {
            if (!selected.count(n.id)) continue;
            from = std::min(from, n.startTick);
            to = std::max(to, n.startTick + n.lengthTicks);
        }
        info.hasSelection = to > from;
        info.selectionStartSec = info.tempo.secondsAt(from);
        info.selectionEndSec = info.tempo.secondsAt(to);
    }
    info.cursorSec = info.tempo.secondsAt(m_pianoRoll->playheadTick());
    info.folder = QStandardPaths::writableLocation(QStandardPaths::MusicLocation) + QLatin1Char('/') + info.projectName;
    info.mp3Available = core::mp3Available();
    info.ffmpegAvailable = !m_features->executablePath(QStringLiteral("ffmpeg")).isEmpty();

    ExportDialog dlg(info, this);
    if (dlg.exec() != QDialog::Accepted) return;
    runExport(dlg.request(), info);
}

void MainWindow::runExport(const ExportRequest& req, const ExportInfo& info) {
    if (req.layers.empty()) {
        statusBar()->showMessage(T("Nothing to export: no layer is checked."));
        return;
    }
    double startSec = 0.0, endSec = info.wholeSec;
    if (req.range == ExportRequest::Range::Selection) { startSec = info.selectionStartSec; endSec = info.selectionEndSec; }
    if (req.range == ExportRequest::Range::FromCursor) { startSec = info.cursorSec; endSec = std::max(info.wholeSec, info.cursorSec); }
    const int startTick = static_cast<int>(std::llround(info.tempo.ticksAt(startSec)));
    const bool mp3 = req.format == ExportRequest::Format::Mp3;
    const bool viaFfmpeg = needsFfmpeg(req.format);
    const std::string ffmpeg = viaFfmpeg ? m_features->executablePath(QStringLiteral("ffmpeg")).toStdString() : std::string();
    if (viaFfmpeg && ffmpeg.empty()) {
        statusBar()->showMessage(T("This format needs FFmpeg. Install it in the Features menu."));
        return;
    }
    const core::FfmpegCodec codec = req.format == ExportRequest::Format::Ogg   ? core::FfmpegCodec::Ogg
                                    : req.format == ExportRequest::Format::M4a ? core::FfmpegCodec::M4a
                                                                               : core::FfmpegCodec::Flac;
    const int outCh = req.stereo ? 2 : 1;
    const std::set<int> checked(req.layers.begin(), req.layers.end());

    // One job per file. Each renders a copy of the song where only the layers it needs are heard.
    struct Job {
        QString path;
        core::Project project;
        int layer = -1;   ///< The layer of a stem
        size_t frames = 0; ///< Written by the worker: the length of the file
        int rate = 0;
    };
    std::vector<Job> jobs;
    const auto applyChoice = [&](core::Project& project) {
        if (!req.respectMuteSolo) {
            for (auto& t : project.tracks) { t.muted = false; t.solo = false; }
        }
    };
    const QString folder = req.folder;
    QDir().mkpath(folder);
    const QString ext = exportExtension(req.format);
    if (req.scope == ExportRequest::Scope::Mix) {
        Job job;
        job.project = m_project;
        applyChoice(job.project);
        for (int i = 0; i < static_cast<int>(job.project.tracks.size()); ++i) {
            if (!checked.count(i)) job.project.tracks[static_cast<size_t>(i)].muted = true;
        }
        job.path = folder + QLatin1Char('/') + info.projectName + ext;
        jobs.push_back(std::move(job));
    } else {
        QStringList layerNames;
        for (int i : req.layers) {
            if (i >= 0 && i < static_cast<int>(info.layers.size())) layerNames << info.layers[static_cast<size_t>(i)].name;
        }
        const QStringList fileNames = stemFileNames(req.nameTemplate, info.projectName, layerNames, ext);
        for (int i : req.layers) {
            if (i < 0 || i >= static_cast<int>(m_project.tracks.size())) continue;
            Job job;
            job.project = m_project;
            applyChoice(job.project);
            for (int j = 0; j < static_cast<int>(job.project.tracks.size()); ++j) {
                auto& t = job.project.tracks[static_cast<size_t>(j)];
                t.muted = j != i;
                t.solo = false;
                // REAPER gets the volume and pan on its track, so the stem is left at unity.
                if (req.reaperProject && j == i) {
                    t.volume = 1.0;
                    t.pan = 0.0;
                }
            }
            job.layer = i;
            job.path = folder + QLatin1Char('/') + fileNames.at(static_cast<qsizetype>(jobs.size()));
            jobs.push_back(std::move(job));
        }
    }

    QStringList existing;
    for (const Job& job : jobs) {
        if (QFileInfo::exists(job.path)) existing << QFileInfo(job.path).fileName();
    }
    const QString rppName = info.projectName + QStringLiteral(".rpp");
    if (req.reaperProject && QFileInfo::exists(folder + QLatin1Char('/') + rppName)) existing << rppName;
    if (!existing.isEmpty() &&
        QMessageBox::question(this, T("Export"),
                              T("These files already exist in the folder:\n\n%1\n\nReplace them?").arg(existing.join(QLatin1Char('\n'))),
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
        return;
    }

    // Rendered off the UI thread. The dialog shows how far it got and can cancel it; it is modal, so the
    // rest of the window waits until the export ends.
    onStop();
    stopWork();
    syncLayerVoices();
    syncTrackEffects(true); // playback was stopped above: no render holds a chain
    // Off in the export window: the dry voices, each layer without its effects.
    const audio::fx::EffectsForTrack effects = req.layerEffects ? effectsForRender() : audio::fx::EffectsForTrack{};
    // The instrumentals belong to the mix; a stem is one layer alone.
    std::vector<ExportBacking> backings;
    int missingBackings = 0;
    if (req.scope == ExportRequest::Scope::Mix) {
        for (size_t i = 0; i < m_project.backings.size(); ++i) {
            const core::BackingTrack& b = m_project.backings[i];
            if (req.respectMuteSolo && (b.muted || m_project.anySolo())) continue;
            auto decoded = m_backings.find(b.path);
            if (!decoded || !decoded->stereo) {
                ++missingBackings;
                continue;
            }
            auto stereo = decoded->stereo;
            if (const auto chain = backingChain(static_cast<int>(i))) {
                stereo = std::make_shared<const std::vector<float>>(audio::withEffects(*stereo, *chain));
            }
            backings.push_back({std::move(stereo), b.offsetMs / 1000.0, static_cast<float>(std::pow(10.0, b.gainDb / 20.0))});
        }
    }
    if (missingBackings > 0 &&
        QMessageBox::warning(this, T("Export"),
                             T("%1 instrumental(s) are missing or still loading and will be left out of the mix. Export anyway?")
                                 .arg(missingBackings),
                             QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
        return;
    }
    m_exporting = true;
    audio::retryWine();
    updateDiscord();
    ExportProgress progress;
    QStringList names;
    for (const Job& job : jobs) names << job.path;
    ExportProgressDialog dialog(progress, names, this);
    dialog.show();
    std::string error;
    int written = 0;
    const core::WavFormat wavFormat = req.wavFormat;
    const double kbps = req.mp3Kbps;
    std::thread worker([&]() {
        for (size_t i = 0; i < jobs.size() && !progress.cancel.load(); ++i) {
            const Job& job = jobs[i]; // frames and rate are filled in below, by this thread only
            progress.job.store(static_cast<int>(i));
            progress.render.reset();
            progress.stage.store(static_cast<int>(ExportProgress::Stage::Rendering));
            const audio::RenderResult rendered =
                m_synth.renderProject(job.project, m_vbCache, startTick, &progress.render, &progress.cancel,
                                      [this](const core::Track& track) -> audio::VoicebankCache& { return cacheForTrack(track); }, effects);
            if (progress.cancel.load() || audio::wineProblem() != audio::WineProblem::None) break; // no silent file
            progress.stage.store(static_cast<int>(ExportProgress::Stage::Finishing));
            const std::vector<float> samples = finishExport(rendered, startSec, endSec, req, backings);
            jobs[i].frames = samples.size() / static_cast<size_t>(outCh);
            jobs[i].rate = rendered.sampleRate;
            progress.stage.store(static_cast<int>(mp3 || viaFfmpeg ? ExportProgress::Stage::Encoding : ExportProgress::Stage::Writing));
            std::string err;
            // Each file is made next to its place and takes it only when whole: a full disk or a
            // failed encoder leaves the previous export as it was.
            const bool ok = core::replaceFileAtomically(job.path.toStdString(), [&](const std::string& out) {
                if (viaFfmpeg) {
                    // FFmpeg reads a WAV of the song and writes the chosen format; 32-bit float is not a FLAC depth.
                    const std::filesystem::path wav = core::uniqueTempPath("export-", ".wav");
                    const core::WavFormat pcm = wavFormat == core::WavFormat::Float32 ? core::WavFormat::Pcm24 : wavFormat;
                    const bool done = !wav.empty() && core::saveWav(wav.string(), rendered.sampleRate, samples, pcm, &err, outCh) &&
                                      core::encodeWithFfmpeg(ffmpeg, wav.string(), out, codec, &err);
                    std::error_code ec;
                    if (!wav.empty()) std::filesystem::remove(wav, ec);
                    return done;
                }
                if (mp3) return core::saveMp3(out, rendered.sampleRate, samples, outCh, static_cast<int>(kbps), &err);
                return core::saveWav(out, rendered.sampleRate, samples, wavFormat, &err, outCh);
            });
            if (!ok && err.empty()) err = "Could not write the file.";
            if (!ok) {
                error = err;
                break;
            }
            ++written;
        }
        progress.finished.store(true, std::memory_order_release);
    });
    statusBar()->showMessage(T("Exporting..."));
    while (!progress.finished.load(std::memory_order_acquire)) {
        dialog.refresh();
        QCoreApplication::processEvents(QEventLoop::AllEvents, 16);
        QThread::msleep(8);
    }
    worker.join();
    // hide(), not close(): a close of a dialog that is still open is taken as a cancel.
    dialog.hide();
    m_exporting = false;
    updateDiscord();
    resumeWork();
    updateRenderProgress();

    if (audio::wineProblem() != audio::WineProblem::None) {
        statusBar()->showMessage(T("Export cancelled."));
        showWineProblem();
        return;
    }
    if (!error.empty()) {
        QMessageBox::warning(this, T("WAV Export Error"), TCore(error));
        return;
    }
    if (progress.cancel.load()) {
        statusBar()->showMessage(written > 0 ? T("Export cancelled. %1 file(s) were written before that.").arg(written)
                                             : T("Export cancelled."));
        return;
    }
    if (req.reaperProject && written == static_cast<int>(jobs.size())) {
        // The stems on their tracks, with the layers' volume, pan, mute and solo, then the instrumentals,
        // which stay where they are and are found by a path relative to the project.
        const QDir base(folder);
        core::ReaperProject rpp;
        rpp.tempos = core::reaperTempos(m_project, startSec);
        for (const Job& job : jobs) {
            const core::Track& t = m_project.tracks[static_cast<size_t>(job.layer)];
            core::ReaperTrack track;
            track.name = t.name;
            const QColor color(QString::fromStdString(t.color));
            if (color.isValid()) track.color = static_cast<uint32_t>(color.rgb() & 0xFFFFFF);
            track.volume = t.volume;
            track.pan = t.pan;
            track.muted = req.respectMuteSolo && t.muted;
            track.solo = req.respectMuteSolo && t.solo;
            if (job.rate > 0) {
                rpp.sampleRate = job.rate;
                const QString file = QFileInfo(job.path).fileName();
                track.items.push_back({file.toStdString(), t.name, 0.0, static_cast<double>(job.frames) / job.rate, 0.0, 1.0});
            }
            rpp.tracks.push_back(std::move(track));
        }
        int skipped = 0;
        for (const core::BackingTrack& b : m_project.backings) {
            const auto decoded = m_backings.find(b.path);
            if (b.path.empty() || !decoded || core::reaperSourceType(b.path).empty()) {
                skipped += b.path.empty() ? 0 : 1;
                continue;
            }
            core::ReaperItem item;
            item.file = QDir::toNativeSeparators(base.relativeFilePath(QString::fromStdString(b.path))).toStdString();
            item.name = QFileInfo(QString::fromStdString(b.path)).fileName().toStdString();
            item.length = decoded->durationSec();
            item.position = b.offsetMs / 1000.0 - startSec;
            if (item.position < 0.0) { // the export starts after the instrumental does
                item.sourceOffset = -item.position;
                item.length -= item.sourceOffset;
                item.position = 0.0;
            }
            item.gain = std::pow(10.0, b.gainDb / 20.0);
            if (item.length <= 0.0) continue;
            core::ReaperTrack track;
            track.name = item.name;
            track.muted = b.muted;
            track.items.push_back(std::move(item));
            rpp.tracks.push_back(std::move(track));
        }
        const QString rppPath = folder + QLatin1Char('/') + info.projectName + QStringLiteral(".rpp");
        if (!core::writeFileAtomically(rppPath.toStdString(), core::writeReaperProject(rpp))) {
            QMessageBox::warning(this, T("Export"), T("Could not write the REAPER project %1.").arg(rppPath));
            return;
        }
        statusBar()->showMessage(skipped > 0 ? T("%1 files and a REAPER project exported to %2 (%3 instrumental(s) left out: "
                                                 "missing, or a format REAPER is not given here).")
                                                   .arg(written).arg(folder).arg(skipped)
                                             : T("%1 files and a REAPER project exported to %2").arg(written).arg(folder));
        return;
    }
    if (written == 1) statusBar()->showMessage(T("Audio exported to %1").arg(jobs.front().path));
    else statusBar()->showMessage(T("%1 files exported to %2").arg(written).arg(folder));
}

void MainWindow::restoreHistoryState(core::Project state) {
    m_project = std::move(state);
    applyProjectToUi();
    // The piano roll may normalize notes (auto Mode2 links); commit what it actually shows.
    syncActiveTrackFromRoll();
    m_history.settle(m_project);
    syncInspectorFromNote(m_pianoRoll->selectedNoteId());
    setDirty(true);
}

void MainWindow::onUndo() {
    pushUndoSnapshot(); // capture any pending uncommitted edit first
    auto prev = m_history.undo(m_project);
    if (!prev) return;
    restoreHistoryState(std::move(*prev));
    statusBar()->showMessage(T("Undo."));
}

void MainWindow::onRedo() {
    pushUndoSnapshot();
    auto next = m_history.redo(m_project);
    if (!next) return;
    restoreHistoryState(std::move(*next));
    statusBar()->showMessage(T("Redo."));
}

namespace {
std::filesystem::path pluginCacheDir() { return core::userCacheDir() / "plugin-cache"; }

std::uint64_t directorySize(const std::filesystem::path& dir) {
    std::uint64_t total = 0;
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) return 0;
    for (const auto& e : std::filesystem::recursive_directory_iterator(dir, ec)) {
        std::error_code fec;
        if (e.is_regular_file(fec)) total += e.file_size(fec);
    }
    return total;
}
} // namespace

std::uint64_t MainWindow::cacheUsageBytes() const {
    return lt_cache_disk_usage() + directorySize(pluginCacheDir()) + directorySize(audio::HifisamplerResampler::cacheDir()) +
           m_synth.cacheMemoryBytes();
}

void MainWindow::clearAllCaches() {
    stopAudioWork();
    const double mb = cacheUsageBytes() / (1024.0 * 1024.0);
    m_synth.clearCache();
    lt_cache_clear_disk();
    std::error_code ec;
    std::filesystem::remove_all(pluginCacheDir(), ec);
    std::filesystem::remove_all(audio::HifisamplerResampler::cacheDir(), ec);
    statusBar()->showMessage(T("Cache cleared (%1 MB freed). Notes will be re-analyzed on the next render.")
                                 .arg(mb, 0, 'f', 1), 6000);
}

} // namespace utau::ui

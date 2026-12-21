// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// MainWindow: voicebank loading, oto list and Oto Editor actions.
#include "ui/MainWindow.hpp"
#include "core/ReferenceNotes.hpp"
#include "ui/ReferencePanel.hpp"
#include "ui/ToolBarControls.hpp"
#include "ui/AppStyle.hpp"
#include "ui/SettingsDialog.hpp"
#include <set>
#include <filesystem>
#include <QFileInfo>
#include <QColor>
#include "ui/Translator.hpp"
#include "core/OtoParser.hpp"
#include "ui/OtoEditorWidget.hpp"
#include "ui/PianoRollWidget.hpp"
#include "ui/VoicebankDialogs.hpp"

#include <QComboBox>
#include <QPushButton>
#include <QFileDialog>
#include <QMap>
#include <QTableView>
#include <QLineEdit>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QAbstractTableModel>
#include <QLocale>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include "core/BankCheck.hpp"
#include "audio/VoicebankCache.hpp"
#include "ui/StartPage.hpp"
#include <QCoreApplication>
#include <QDir>
#include <QFileDialog>
#include <QLabel>
#include <QListWidgetItem>
#include <QMessageBox>
#include <QPixmap>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QStatusBar>

#include <algorithm>
#include <filesystem>


namespace utau::ui {
namespace {

/// The entries of a voicebank folder, as the bank loader reads them: every oto.ini below it, with the
/// WAV names relative to the folder that holds the oto.ini.
std::vector<core::OtoEntry> readBankEntries(const std::string& dirPath) {
    namespace fs = std::filesystem;
    std::vector<core::OtoEntry> out;
    std::error_code ec;
    fs::recursive_directory_iterator it(dirPath, fs::directory_options::skip_permission_denied, ec);
    for (const fs::recursive_directory_iterator end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file() || it->path().filename() != "oto.ini") continue;
        const fs::path relDir = fs::relative(it->path().parent_path(), dirPath);
        for (auto& e : core::loadOtoIniFile(it->path().string())) {
            if (relDir != ".") e.wavFile = (relDir / e.wavFile).generic_string();
            out.push_back(std::move(e));
        }
    }
    return out;
}

/// The alias table of the voice bank: one row per entry that passes the filter, so a bank of
/// thousands of entries costs only the rows on screen.
class BankTableModel : public QAbstractTableModel {
public:
    explicit BankTableModel(QObject* parent) : QAbstractTableModel(parent) {}

    void setEntries(const std::vector<core::OtoEntry>* entries) {
        beginResetModel();
        m_entries = entries;
        m_rows.clear();
        endResetModel();
    }
    void setRows(std::vector<int> rows) {
        beginResetModel();
        m_rows = std::move(rows);
        endResetModel();
    }
    /// Index into the entries of a row, or -1.
    int entryAt(int row) const {
        return row >= 0 && row < static_cast<int>(m_rows.size()) ? m_rows[static_cast<size_t>(row)] : -1;
    }

    int rowCount(const QModelIndex& parent = {}) const override {
        return parent.isValid() ? 0 : static_cast<int>(m_rows.size());
    }
    int columnCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : 7; }

    QVariant data(const QModelIndex& index, int role) const override {
        if (!index.isValid() || role != Qt::DisplayRole) return {};
        const int entry = entryAt(index.row());
        if (entry < 0 || !m_entries) return {};
        const core::OtoEntry& e = (*m_entries)[static_cast<size_t>(entry)];
        const QLocale& locale = m_locale;
        switch (index.column()) {
        case 0: return QString::fromStdString(e.alias.empty() ? e.wavFile : e.alias);
        case 1: return QString::fromStdString(e.wavFile);
        case 2: return locale.toString(e.offsetMs, 'f', 0);
        case 3: return locale.toString(e.consonantMs, 'f', 0);
        case 4: return locale.toString(e.cutoffMs, 'f', 0);
        case 5: return locale.toString(e.preutteranceMs, 'f', 0);
        case 6: return locale.toString(e.overlapMs, 'f', 0);
        default: return {};
        }
    }
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override {
        if (orientation != Qt::Horizontal || role != Qt::DisplayRole) return {};
        static const char* const names[] = {"Alias", "File", "Offset", "Cons.", "Cutoff", "Pre", "Over"};
        return section >= 0 && section < 7 ? QVariant(QString::fromLatin1(names[section])) : QVariant();
    }

private:
    const std::vector<core::OtoEntry>* m_entries = nullptr;
    std::vector<int> m_rows;
    const QLocale m_locale; ///< Asked for every cell drawn: made once
};

} // namespace

void MainWindow::showVoicebankProfile() {
    showVoicebankProfileDialog(this, m_voicebank, m_vbIconLabel ? m_vbIconLabel->pixmap() : QPixmap());
}

void MainWindow::refreshOtoList() {
    m_otoList->clear();
    for (size_t i = 0; i < m_voicebank.entries.size(); ++i) {
        const auto& entry = m_voicebank.entries[i];
        auto* item = new QListWidgetItem(
            QString("%1  [%2]")
                .arg(QString::fromStdString(entry.alias))
                .arg(QString::fromStdString(entry.wavFile)));
        item->setData(Qt::UserRole, static_cast<int>(i));
        m_otoList->addItem(item);
    }
}

void MainWindow::refreshVoiceColors() {
    for (QComboBox* combo : {m_voiceColorCombo, m_inspectorColorCombo}) {
        if (!combo) continue;
        const QSignalBlocker blocker(combo);
        const QString prev = combo->currentData().toString();
        combo->clear();
        combo->addItem(T("Default"), QString());
        for (const auto& color : m_vbCache.voiceColors()) {
            const QString qcolor = QString::fromStdString(color);
            combo->addItem(qcolor, qcolor);
        }
        const int idx = combo->findData(prev);
        combo->setCurrentIndex(idx >= 0 ? idx : 0);
    }
}

void MainWindow::onLoadOtoIni() {
    const QString path = QFileDialog::getOpenFileName(this, T("Load oto.ini"), QString(), T("oto.ini (oto.ini);;INI (*.ini);;All Files (*)"));
    if (path.isEmpty()) return;
    stopAudioWork();

    m_otoFilePath = path.toStdString();
    m_voicebank.rootDir = std::filesystem::path(m_otoFilePath).parent_path().string();
    m_voicebank.entries = core::loadOtoIniFile(m_otoFilePath);
    m_vbCache.setVoicebank(m_voicebank);
    m_synth.clearCache();
    refreshOtoList();
    refreshVoiceColors();
    refreshCrossfades();
    syncInspectorFromNote(m_pianoRoll->selectedNoteId());
    statusBar()->showMessage(T("Loaded %1 oto.ini entries").arg(m_voicebank.entries.size()));
}

void MainWindow::onLoadVoicebankDir() {
    const QString dir = QFileDialog::getExistingDirectory(this, T("Select Voicebank Folder"));
    if (dir.isEmpty()) return;
    loadVoicebankDirectory(dir);
}

QString MainWindow::scanSingersFolder() {
    if (!m_singerCombo) return {};
    namespace fs = std::filesystem;

    // The chosen folder first. The others serve when it has no UTAU voicebank.
    std::vector<fs::path> candidates;
    if (!m_settings.singersDir.isEmpty()) {
        candidates.emplace_back(m_settings.singersDir.toStdString());
    }
    std::error_code ec;
    candidates.push_back(fs::current_path(ec) / "cantores");
    candidates.push_back(fs::path(QCoreApplication::applicationDirPath().toStdString()).parent_path() / "cantores");
    candidates.push_back(fs::path(QCoreApplication::applicationDirPath().toStdString()) / "cantores");
#ifdef Q_OS_MACOS
    candidates.push_back(fs::path(QDir::homePath().toStdString()) / "Library/OpenUtau/Singers");
#else
    candidates.push_back(fs::path(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation).toStdString())
                         / "OpenUtau/Singers");
#endif

    fs::path singersDir;
    std::vector<std::string> singers;
    for (const auto& c : candidates) {
        const fs::path root = fs::canonical(c, ec);
        if (ec) continue;
        singers = audio::findUtauSingers(root.string());
        if (!singers.empty()) {
            singersDir = root;
            break;
        }
    }

    {
        const QSignalBlocker blocker(m_singerCombo);
        m_singerCombo->clear();
        m_singerCombo->addItem(T("(Select Singer)"), QString());
        for (const auto& d : singers) {
            m_singerCombo->addItem(QString::fromStdString(fs::path(d).filename().string()), QString::fromStdString(d));
        }
        m_singerCombo->setCurrentIndex(std::max(0, m_singerCombo->findData(m_settings.lastVoicebankDir)));
    }

    if (m_settings.singersDir.isEmpty()) return {};
    QString warning;
    if (singers.empty()) {
        warning = T("No UTAU voicebank (oto.ini) in %1.").arg(m_settings.singersDir);
    } else if (singersDir != fs::canonical(m_settings.singersDir.toStdString(), ec)) {
        warning = T("No UTAU voicebank (oto.ini) in %1. Showing the ones in %2.")
                      .arg(m_settings.singersDir, QString::fromStdString(singersDir.string()));
    }
    if (!warning.isEmpty()) statusBar()->showMessage(warning);
    return warning;
}

void MainWindow::loadVoicebankDirectory(const QString& dir) {
    if (dir.isEmpty()) return;
    if (!audio::isUtauVoicebank(dir.toStdString())) {
        statusBar()->showMessage(T("No UTAU voicebank (oto.ini) in %1.").arg(dir));
        return;
    }
    stopAudioWork();
    m_otoFilePath = (std::filesystem::path(dir.toStdString()) / "oto.ini").string();
    m_vbCache.loadDirectory(dir.toStdString(), m_voicebank);
    m_problemEntries.clear();
    applyBankFilter();
    // Until "Validate bank" checks the files, the page says what was loaded (not "no voice bank").
    m_bankIssues->clear();
    m_bankSummary->setText(T("%1: %2 aliases, not validated yet")
                               .arg(QString::fromStdString(m_voicebank.name))
                               .arg(m_voicebank.entries.size()));
    m_synth.clearCache();
    m_pianoRoll->setVoicebankName(QString::fromStdString(m_voicebank.name));
    m_phonemesReady = false;

    if (!m_voicebank.imagePath.empty()) {
        const auto imgFull = std::filesystem::path(dir.toStdString()) / m_voicebank.imagePath;
        QPixmap pm(QString::fromStdString(imgFull.string()));
        if (!pm.isNull()) {
            m_vbIconLabel->setPixmap(pm.scaled(56 * 2, 56 * 2, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation));
        }
    }

    m_settings.lastVoicebankDir = dir;
    m_settings.save();
    refreshOtoList();
    refreshVoiceColors();
    loadPhonemizer(); // the voicebank may bring one
    refreshCrossfades();
    syncInspectorFromNote(m_pianoRoll->selectedNoteId());
    statusBar()->showMessage(T("Voicebank '%1' loaded (%2 entries)")
                                 .arg(QString::fromStdString(m_voicebank.name))
                                 .arg(m_voicebank.entries.size()));
}

void MainWindow::onOtoItemClicked(QListWidgetItem* item) {
    if (!item) return;
    const int idx = item->data(Qt::UserRole).toInt();
    if (idx < 0 || static_cast<size_t>(idx) >= m_voicebank.entries.size()) return;

    const auto& entry = m_voicebank.entries[static_cast<size_t>(idx)];
    m_otoEditor->setEntry(entry, m_vbCache.getWav(entry.wavFile));
}

void MainWindow::onOtoItemActivated(QListWidgetItem* item) {
    if (!item) return;
    const int idx = item->data(Qt::UserRole).toInt();
    if (idx < 0 || static_cast<size_t>(idx) >= m_voicebank.entries.size()) return;

    const int id = m_pianoRoll->selectedNoteId();
    auto* existing = m_pianoRoll->findNoteById(id);
    if (!existing) return;

    core::Note updated = *existing;
    updated.lyric = m_voicebank.entries[static_cast<size_t>(idx)].alias;
    m_pianoRoll->updateNote(updated);
    syncInspectorFromNote(id);
}

void MainWindow::onOtoEntryEdited(const core::OtoEntry& updated) {
    const int row = m_otoList->currentRow();
    if (row >= 0 && static_cast<size_t>(row) < m_voicebank.entries.size()) {
        m_voicebank.entries[static_cast<size_t>(row)] = updated;
        if (auto* item = m_otoList->item(row)) {
            item->setText(QString("%1  [%2]")
                              .arg(QString::fromStdString(updated.alias))
                              .arg(QString::fromStdString(updated.wavFile)));
        }
        stopAudioWork();
        m_vbCache.setVoicebank(m_voicebank);
        m_synth.clearCache();
        refreshVoiceColors();
        refreshCrossfades();
    }
}

void MainWindow::onOtoAuditionRequested(const core::OtoEntry& entry) {
    auto wav = m_vbCache.getWav(entry.wavFile);
    if (!wav) return;
    if (m_playing) onPause(); // the song would keep playing over it
    const auto rendered = m_synth.renderOtoPreview(entry, *wav, 60, 650.0);
    m_player.playBuffer(rendered.samples, rendered.sampleRate);
}

void MainWindow::onOtoSaveRequested() {
    if (m_otoFilePath.empty() && m_voicebank.rootDir.empty()) return;

    const int row = m_otoList->currentRow();
    if (row >= 0 && static_cast<size_t>(row) < m_voicebank.entries.size()) {
        m_voicebank.entries[static_cast<size_t>(row)] = m_otoEditor->entry();
    }

    namespace fs = std::filesystem;
    bool allSaved = true;
    if (!m_voicebank.rootDir.empty()) {
        std::map<fs::path, std::vector<core::OtoEntry>> grouped;
        for (const auto& e : m_voicebank.entries) {
            const fs::path rel(e.wavFile);
            const fs::path parent = rel.parent_path();
            core::OtoEntry local = e;
            local.wavFile = rel.filename().string();
            grouped[parent].push_back(std::move(local));
        }
        for (const auto& [subDir, entries] : grouped) {
            const fs::path target = subDir.empty()
                ? (fs::path(m_voicebank.rootDir) / "oto.ini")
                : (fs::path(m_voicebank.rootDir) / subDir / "oto.ini");
            if (!core::saveOtoIniFile(target.string(), entries)) {
                allSaved = false;
            }
        }
    } else {
        allSaved = core::saveOtoIniFile(m_otoFilePath, m_voicebank.entries);
    }

    stopAudioWork();
    m_vbCache.setVoicebank(m_voicebank);
    m_synth.clearCache();
    refreshOtoList();
    refreshVoiceColors();
    if (row >= 0 && row < m_otoList->count()) {
        m_otoList->setCurrentRow(row);
    }
    m_pianoRoll->update();

    if (allSaved) {
        statusBar()->showMessage(T("Saved oto.ini and applied changes to voicebank and Piano Roll."));
    } else {
        QMessageBox::warning(this, T("Save Error"), T("Could not write one or more oto.ini files."));
    }
}

void MainWindow::openPrefixMapDialog() {
    stopAudioWork();
    if (showPrefixMapDialog(this, m_voicebank, m_vbCache)) {
        m_synth.clearCache();
        refreshVoiceColors();
        refreshCrossfades();
        syncInspectorFromNote(m_pianoRoll->selectedNoteId());
        statusBar()->showMessage(T("Prefix map saved and applied."));
    }
}

QWidget* MainWindow::buildBankPage() {
    auto* page = new QWidget(this);
    auto* col = new QVBoxLayout(page);
    col->setContentsMargins(12, 12, 12, 12);
    auto* top = new QHBoxLayout();
    m_bankSummary = new QLabel(T("No voice bank loaded"), page);
    m_bankSummary->setObjectName("dim");
    auto* validateBtn = new QPushButton(T("Validate bank"), page);
    connect(validateBtn, &QPushButton::clicked, this, &MainWindow::validateBank);
    top->addWidget(m_bankSummary, 1);
    top->addWidget(validateBtn);
    col->addLayout(top);

    auto* body = new QHBoxLayout();
    col->addLayout(body, 1);

    // Left: the aliases, with the filters and the search.
    auto* left = new QVBoxLayout();
    m_bankSearch = new QLineEdit(page);
    m_bankSearch->setPlaceholderText(T("Filter by alias or file"));
    connect(m_bankSearch, &QLineEdit::textChanged, this, [this](const QString&) { applyBankFilter(); });
    left->addWidget(m_bankSearch);
    auto* filters = new QHBoxLayout();
    filters->setSpacing(0);
    const QString filterNames[] = {T("All"), T("With problems"), T("Used in the song")};
    for (int i = 0; i < 3; ++i) {
        auto* b = new QPushButton(filterNames[i], page);
        b->setCheckable(true);
        b->setFocusPolicy(Qt::NoFocus);
        b->setCursor(Qt::PointingHandCursor);
        b->setObjectName(i == 0 ? "segmentLeft" : i == 2 ? "segmentRight" : "segment");
        connect(b, &QPushButton::clicked, this, [this, i]() {
            m_bankFilter = i;
            applyBankFilter();
        });
        b->setMinimumWidth(b->sizeHint().width());
        m_bankFilterBtns[i] = b;
        filters->addWidget(b);
    }
    m_bankFilterBtns[0]->setChecked(true);
    filters->addStretch(1);
    left->addLayout(filters);

    m_bankTable = new QTableView(page);
    m_bankModel = new BankTableModel(m_bankTable);
    static_cast<BankTableModel*>(m_bankModel)->setEntries(&m_voicebank.entries);
    m_bankTable->setModel(m_bankModel);
    m_bankTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_bankTable->setSelectionMode(QAbstractItemView::SingleSelection);
    m_bankTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_bankTable->verticalHeader()->setVisible(false);
    m_bankTable->setAlternatingRowColors(true);
    m_bankTable->setWordWrap(false);
    m_bankTable->setTextElideMode(Qt::ElideMiddle);
    m_bankTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Interactive);
    // The file name takes the spare width; the numbers keep their size.
    m_bankTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    // Fixed widths, measured once: fitting them to the contents would read thousands of rows at every
    // layout (a bank can have more than 17 000 aliases).
    {
        const QFontMetrics fm(m_bankTable->font());
        const QFontMetrics headerFm(m_bankTable->horizontalHeader()->font());
        const int number = fm.horizontalAdvance(QLocale().toString(-99999.0, 'f', 0)) + 14;
        for (int c : {2, 3, 4, 5, 6}) {
            const QString title = m_bankModel->headerData(c, Qt::Horizontal, Qt::DisplayRole).toString();
            m_bankTable->horizontalHeader()->setSectionResizeMode(c, QHeaderView::Fixed);
            m_bankTable->setColumnWidth(c, std::max(number, headerFm.horizontalAdvance(title) + 18));
        }
    }
    m_bankTable->setColumnWidth(0, 120);
    m_bankTable->setMinimumWidth(420);
    connect(m_bankTable->selectionModel(), &QItemSelectionModel::currentRowChanged, this,
            [this](const QModelIndex& current, const QModelIndex&) {
                const int entry = static_cast<BankTableModel*>(m_bankModel)->entryAt(current.row());
                if (entry < 0) return;
                const auto& oto = m_voicebank.entries[static_cast<size_t>(entry)];
                m_otoEditor->setEntry(oto, m_vbCache.getWav(oto.wavFile));
            });
    left->addWidget(m_bankTable, 1);
    body->addLayout(left, 3);

    // Right: the entry being edited, and what the check found.
    auto* right = new QVBoxLayout();
    right->addWidget(m_otoEditor, 1);
    m_bankIssues = new QListWidget(page);
    m_bankIssues->setMaximumHeight(170);
    m_bankIssues->setToolTip(T("Double-click a problem to open its entry in the editor"));
    connect(m_bankIssues, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* item) {
        const int entry = item->data(Qt::UserRole).toInt();
        if (entry < 0 || entry >= static_cast<int>(m_voicebank.entries.size())) return;
        const auto& oto = m_voicebank.entries[static_cast<size_t>(entry)];
        m_otoEditor->setEntry(oto, m_vbCache.getWav(oto.wavFile));
    });
    right->addWidget(m_bankIssues);
    body->addLayout(right, 2);
    applyBankFilter();
    return page;
}

void MainWindow::applyBankFilter() {
    if (!m_bankModel) return;
    const auto& entries = m_voicebank.entries;
    // Used in the song: the aliases that are the lyric of a note.
    std::set<std::string> used;
    for (const auto& track : m_project.tracks) {
        for (const auto& note : track.notes) used.insert(note.lyric);
    }
    const QString query = m_bankSearch ? m_bankSearch->text().trimmed().toLower() : QString();
    std::vector<int> rows;
    rows.reserve(entries.size());
    int problems = 0, usedCount = 0;
    for (int i = 0; i < static_cast<int>(entries.size()); ++i) {
        const core::OtoEntry& e = entries[static_cast<size_t>(i)];
        const std::string alias = e.alias.empty() ? e.wavFile : e.alias;
        const bool isProblem = m_problemEntries.count(i) > 0;
        const bool isUsed = used.count(alias) > 0;
        problems += isProblem ? 1 : 0;
        usedCount += isUsed ? 1 : 0;
        if (m_bankFilter == 1 && !isProblem) continue;
        if (m_bankFilter == 2 && !isUsed) continue;
        if (!query.isEmpty()) {
            const QString a = QString::fromStdString(alias).toLower();
            const QString w = QString::fromStdString(e.wavFile).toLower();
            if (!a.contains(query) && !w.contains(query)) continue;
        }
        rows.push_back(i);
    }
    static_cast<BankTableModel*>(m_bankModel)->setRows(std::move(rows));
    if (m_bankFilterBtns[0]) {
        m_bankFilterBtns[0]->setText(T("All") + QStringLiteral(" %1").arg(entries.size()));
        m_bankFilterBtns[1]->setText(T("With problems") + QStringLiteral(" %1").arg(problems));
        m_bankFilterBtns[2]->setText(T("Used in the song") + QStringLiteral(" %1").arg(usedCount));
        // The width follows the text, so a longer count is not cut.
        for (int i = 0; i < 3; ++i) {
            auto* b = m_bankFilterBtns[i];
            b->setMinimumWidth(b->fontMetrics().horizontalAdvance(b->text()) + 22);
            b->setChecked(i == m_bankFilter);
        }
        for (int i = 0; i < 3; ++i) m_bankFilterBtns[i]->setChecked(i == m_bankFilter);
    }
}

void MainWindow::showPage(int index) {
    m_tabs->setCurrentIndex(index);
}

void MainWindow::stopAudioWork() {
    if (m_playing) onStop(); else stopRenderThread();
}

void MainWindow::validateBank() {
    m_bankIssues->clear();
    if (m_voicebank.entries.empty()) {
        m_bankSummary->setText(T("No voice bank loaded"));
        return;
    }
    core::BankFiles files;
    files.wavExists = [this](const std::string& wav) {
        return QFileInfo::exists(QString::fromStdString(m_vbCache.resolveWavPath(wav)));
    };
    files.frqExists = [this](const std::string& wav) {
        std::string frq = wav;
        const auto dot = frq.rfind('.');
        frq = (dot == std::string::npos ? frq : frq.substr(0, dot)) + ".frq";
        return QFileInfo::exists(QString::fromStdString(m_vbCache.resolveWavPath(frq)));
    };
    files.sampleRate = [this](const std::string& wav) {
        return core::wavSampleRateFromHeader(m_vbCache.resolveWavPath(wav));
    };
    const auto issues = core::checkBank(m_voicebank.entries, files);

    // Errors and warnings are the problems; the information ones (no .frq, another rate) are counted
    // in one line each, as they touch most of a bank.
    std::set<int> withProblems;
    std::set<std::string> files0;
    for (const auto& oto : m_voicebank.entries) files0.insert(oto.wavFile);
    int noFrq = 0, convert = 0;
    std::set<std::string> convertFiles;
    for (const auto& issue : issues) {
        if (issue.problem == core::BankProblem::MissingFrq) {
            ++noFrq;
            continue;
        }
        if (issue.problem == core::BankProblem::SampleRate) {
            convertFiles.insert(issue.wavFile);
            continue;
        }
        withProblems.insert(issue.entry);
        QString title, detail;
        const QString alias = QString::fromStdString(issue.alias);
        const QString wav = QString::fromStdString(issue.wavFile);
        switch (issue.problem) {
        case core::BankProblem::MissingWav:
            title = T("Missing WAV file");
            detail = T("%1 is not in the bank folder").arg(wav);
            break;
        case core::BankProblem::DuplicateAlias:
            title = T("Duplicate alias");
            detail = issue.otherWav.empty()
                ? T("%1 is used by %2 entries").arg(alias).arg(issue.owners)
                : T("%1 is also in %2").arg(alias, QString::fromStdString(issue.otherWav));
            break;
        case core::BankProblem::OverlapAbovePreutterance:
            title = T("Overlap above preutterance");
            detail = T("%1: overlap of %2 ms and preutterance of %3 ms")
                         .arg(alias).arg(std::lround(issue.overlapMs)).arg(std::lround(issue.preutteranceMs));
            break;
        case core::BankProblem::MissingFrq:
            title = T("No .frq file");
            detail = T("%1: the analysis is made when rendering").arg(wav);
            break;
        case core::BankProblem::SampleRate:
            title = T("Sample rate");
            detail = T("%1 is %2 Hz; it is converted to 44.1 kHz").arg(wav).arg(issue.sampleRate);
            break;
        }
        auto* item = new QListWidgetItem(title + QStringLiteral(": ") + detail, m_bankIssues);
        item->setData(Qt::UserRole, issue.entry);
        item->setForeground(issue.severity == core::BankSeverity::Error ? QColor(200, 40, 40) : QColor(190, 110, 20));
    }
    convert = static_cast<int>(convertFiles.size());
    if (noFrq > 0) {
        auto* item = new QListWidgetItem(T("No .frq file: %1 files, the analysis is made when rendering").arg(noFrq), m_bankIssues);
        item->setData(Qt::UserRole, -1);
    }
    if (convert > 0) {
        auto* item = new QListWidgetItem(T("Sample rate: %1 files will be converted to 44.1 kHz").arg(convert), m_bankIssues);
        item->setData(Qt::UserRole, -1);
    }
    if (m_bankIssues->count() == 0) m_bankIssues->addItem(T("No problems found."));
    m_problemEntries = withProblems;
    applyBankFilter();
    m_bankSummary->setText(T("%1 aliases in %2 files, %3 with problems")
                               .arg(m_voicebank.entries.size()).arg(files0.size()).arg(withProblems.size()));
}

void MainWindow::refreshStartBanks() {
    if (!m_startPage) return;
    const QString root = m_settings.singersDir;
    QList<StartPage::BankCard> cards;
    if (!root.isEmpty()) {
        for (const std::string& dir : audio::findUtauSingers(root.toStdString())) {
            StartPage::BankCard card;
            card.dir = QString::fromStdString(dir);
            card.name = QFileInfo(card.dir).fileName();
            card.aliases = static_cast<int>(readBankEntries(dir).size());
            card.validated = m_bankChecks.contains(card.dir);
            card.problems = m_bankChecks.value(card.dir, 0);
            cards.push_back(card);
        }
    }
    m_startPage->setBanks(cards, root);
}

void MainWindow::validateStartBank(const QString& dir) {
    const std::string bankDir = dir.toStdString();
    const auto entries = readBankEntries(bankDir);
    core::BankFiles files;
    files.wavExists = [&bankDir](const std::string& wav) {
        return QFileInfo::exists(QString::fromStdString(bankDir + "/" + wav));
    };
    files.frqExists = [&bankDir](const std::string& wav) {
        std::string frq = wav;
        const auto dot = frq.rfind('.');
        frq = (dot == std::string::npos ? frq : frq.substr(0, dot)) + ".frq";
        return QFileInfo::exists(QString::fromStdString(bankDir + "/" + frq));
    };
    files.sampleRate = [&bankDir](const std::string& wav) {
        return core::wavSampleRateFromHeader(bankDir + "/" + wav);
    };
    // Errors and warnings count once per entry; the information ones do not make a problem.
    std::set<int> problemEntries;
    for (const auto& issue : core::checkBank(entries, files)) {
        if (issue.severity != core::BankSeverity::Info) problemEntries.insert(issue.entry);
    }
    m_bankChecks.insert(dir, static_cast<int>(problemEntries.size()));
    refreshStartBanks();
    statusBar()->showMessage(T("%1: %2 problems found").arg(QFileInfo(dir).fileName()).arg(problemEntries.size()));
}

void MainWindow::openStartBank(const QString& dir) {
    loadVoicebankDirectory(dir);
    showEditor();
    showPage(1);
}

void MainWindow::chooseBankFolder() {
    const QString dir = QFileDialog::getExistingDirectory(this, T("Voicebank folder"), m_settings.singersDir);
    if (dir.isEmpty()) return;
    m_settings.singersDir = dir;
    m_settings.save();
    m_bankChecks.clear();
    refreshStartBanks();
}

void MainWindow::showReferencePanel() {
    if (!m_referencePanel || !m_sidePanel) return;
    m_referencePanel->setTempo(m_project.tempo);
    m_sidePanel->setCurrent(m_referencePage);
}

void MainWindow::createReferenceLayer() {
    const core::ReferenceResult& result = m_referencePanel->result();
    if (result.notes.empty()) return;
    // The lyric goes to the notes in order; the notes without a syllable keep "a".
    const auto syllables = core::splitLyricSyllables(m_referencePanel->lyrics().toStdString());
    core::Track t;
    t.id = static_cast<int>(m_project.tracks.size()) + 1;
    t.name = T("Reference").toStdString();
    t.color = "#8E5CE6";
    t.notes = result.notes;
    for (size_t i = 0; i < t.notes.size() && i < syllables.size(); ++i) t.notes[i].lyric = syllables[i];
    syncActiveTrackFromRoll();
    m_project.tracks.push_back(std::move(t));
    refreshLayersList();
    switchActiveTrack(static_cast<int>(m_project.tracks.size()) - 1);
    pushUndoSnapshot();
    statusBar()->showMessage(T("Layer created with %1 notes from the reference.").arg(result.notes.size()));
}

} // namespace utau::ui

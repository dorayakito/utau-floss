// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// MainWindow: voicebank loading, oto list and Oto Editor actions.
#include "ui/mainwindow/MainWindow.hpp"
#include "core/model/TempoMap.hpp"
#include "ui/widgets/ToolBarControls.hpp"
#include "ui/app/AppStyle.hpp"
#include "ui/dialogs/SettingsDialog.hpp"
#include <set>
#include <filesystem>
#include <QFileInfo>
#include <QColor>
#include "ui/app/Translator.hpp"
#include "core/formats/OtoParser.hpp"
#include "ui/widgets/OtoEditorWidget.hpp"
#include "ui/pianoroll/PianoRollWidget.hpp"
#include "ui/dialogs/VoicebankDialogs.hpp"
#include "ui/pianoroll/SidePreviews.hpp"

#include <QComboBox>
#include <QPushButton>
#include <QFileDialog>
#include <QMap>
#include <QTableView>
#include <QStyledItemDelegate>
#include <QKeyEvent>
#include <QMenu>
#include <QAction>
#include <functional>
#include <cmath>
#include <QLineEdit>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QAbstractTableModel>
#include <QLocale>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include "core/tools/BankCheck.hpp"
#include "audio/engine/VoicebankCache.hpp"
#include "ui/widgets/StartPage.hpp"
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

    /// Cells that can be typed into (the alias and the five numbers); `edited` hears of each change.
    void setEditable(std::vector<core::OtoEntry>* entries, std::function<void(int entry)> edited) {
        m_editable = entries;
        m_edited = std::move(edited);
    }
    Qt::ItemFlags flags(const QModelIndex& index) const override {
        Qt::ItemFlags f = QAbstractTableModel::flags(index);
        if (m_editable && index.isValid() && index.column() != 1) f |= Qt::ItemIsEditable;
        return f;
    }
    bool setData(const QModelIndex& index, const QVariant& value, int role) override {
        if (!m_editable || role != Qt::EditRole || !index.isValid()) return false;
        const int entry = entryAt(index.row());
        if (entry < 0) return false;
        core::OtoEntry& e = (*m_editable)[static_cast<size_t>(entry)];
        if (index.column() == 0) {
            const std::string alias = value.toString().trimmed().toStdString();
            if (alias == e.alias) return false;
            e.alias = alias;
        } else {
            // Either decimal mark is fine, whatever the language of the system.
            QString text = value.toString().trimmed();
            text.replace(QLocale().decimalPoint(), QStringLiteral("."));
            text.replace(QLatin1Char(','), QLatin1Char('.'));
            bool ok = false;
            const double v = text.toDouble(&ok);
            if (!ok || !std::isfinite(v)) return false;
            double* field[] = {nullptr, nullptr, &e.offsetMs, &e.consonantMs, &e.cutoffMs, &e.preutteranceMs, &e.overlapMs};
            if (index.column() >= 7 || *field[index.column()] == v) return false;
            *field[index.column()] = index.column() == 5 ? std::max(0.0, v) : v;
        }
        emit dataChanged(index, index);
        if (m_edited) m_edited(entry);
        return true;
    }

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
    /// Row of an entry, or -1 when the filter hides it.
    int rowOf(int entry) const {
        const auto it = std::find(m_rows.begin(), m_rows.end(), entry);
        return it == m_rows.end() ? -1 : static_cast<int>(it - m_rows.begin());
    }
    /// The entries changed in place: the rows on screen are drawn again.
    void touch() {
        if (!m_rows.empty()) emit dataChanged(index(0, 0), index(rowCount() - 1, columnCount() - 1));
    }
    int entryAt(int row) const {
        return row >= 0 && row < static_cast<int>(m_rows.size()) ? m_rows[static_cast<size_t>(row)] : -1;
    }

    int rowCount(const QModelIndex& parent = {}) const override {
        return parent.isValid() ? 0 : static_cast<int>(m_rows.size());
    }
    int columnCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : 7; }

    QVariant data(const QModelIndex& index, int role) const override {
        if (!index.isValid() || (role != Qt::DisplayRole && role != Qt::EditRole)) return {};
        const int entry = entryAt(index.row());
        if (entry < 0 || !m_entries) return {};
        const core::OtoEntry& e = (*m_entries)[static_cast<size_t>(entry)];
        const QLocale& locale = m_locale;
        if (role == Qt::EditRole) {
            // What is typed over: the alias as it is, the numbers with their decimals.
            switch (index.column()) {
            case 0: return QString::fromStdString(e.alias);
            case 2: return locale.toString(e.offsetMs, 'g', 10);
            case 3: return locale.toString(e.consonantMs, 'g', 10);
            case 4: return locale.toString(e.cutoffMs, 'g', 10);
            case 5: return locale.toString(e.preutteranceMs, 'g', 10);
            case 6: return locale.toString(e.overlapMs, 'g', 10);
            default: return {};
            }
        }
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
    std::vector<core::OtoEntry>* m_editable = nullptr;
    std::function<void(int)> m_edited;
    std::vector<int> m_rows;
    const QLocale m_locale; ///< Asked for every cell drawn: made once
};

/// The aliases as a sheet, as in a spreadsheet: typing over a cell edits it, Tab and Enter go on to
/// the next cell, and the arrows move between cells (between aliases going up and down). A cell opened
/// with a double click or F2 keeps Left and Right for the text cursor.
class OtoSheetView : public QTableView {
public:
    using QTableView::QTableView;
    bool typedIn() const { return m_typedIn; }
    /// Goes to the cell `dRow` and `dCol` away (columns that cannot be edited are skipped).
    void step(int dRow, int dCol) {
        const QModelIndex cur = currentIndex();
        if (!cur.isValid()) return;
        int row = std::clamp(cur.row() + dRow, 0, model()->rowCount() - 1);
        int col = cur.column();
        if (dCol != 0) {
            do {
                col += dCol;
            } while (col >= 0 && col < model()->columnCount() && !(model()->flags(model()->index(row, col)) & Qt::ItemIsEditable));
            if (col < 0 || col >= model()->columnCount()) col = cur.column();
        }
        const QModelIndex next = model()->index(row, col);
        setCurrentIndex(next);
        scrollTo(next);
    }

protected:
    bool edit(const QModelIndex& index, EditTrigger trigger, QEvent* event) override {
        if (trigger == AnyKeyPressed) m_typedIn = true;
        else if (trigger == DoubleClicked || trigger == EditKeyPressed) m_typedIn = false;
        return QTableView::edit(index, trigger, event);
    }

private:
    bool m_typedIn = false;
};

class OtoSheetDelegate : public QStyledItemDelegate {
public:
    OtoSheetDelegate(OtoSheetView* view) : QStyledItemDelegate(view), m_view(view) {}

protected:
    bool eventFilter(QObject* object, QEvent* event) override {
        auto* editor = qobject_cast<QWidget*>(object);
        if (editor && event->type() == QEvent::KeyPress) {
            const auto* key = static_cast<QKeyEvent*>(event);
            int dRow = 0, dCol = 0;
            switch (key->key()) {
            case Qt::Key_Up: dRow = -1; break;
            case Qt::Key_Down: dRow = 1; break;
            case Qt::Key_Return:
            case Qt::Key_Enter: dRow = (key->modifiers() & Qt::ShiftModifier) ? -1 : 1; break;
            case Qt::Key_Left:
                if (m_view->typedIn()) dCol = -1;
                break;
            case Qt::Key_Right:
                if (m_view->typedIn()) dCol = 1;
                break;
            default: break;
            }
            if (dRow != 0 || dCol != 0) {
                emit commitData(editor);
                emit closeEditor(editor, QAbstractItemDelegate::NoHint);
                m_view->step(dRow, dCol);
                return true;
            }
        }
        return QStyledItemDelegate::eventFilter(object, event);
    }

private:
    OtoSheetView* m_view;
};

} // namespace

void MainWindow::showVoicebankProfile() {
    showVoicebankProfileDialog(this, m_voicebank, m_vbIconLabel ? m_vbIconLabel->pixmap() : QPixmap());
}

void MainWindow::refreshOtoList() {
    // Another bank, or the same one read again: the entries picked before are gone.
    m_sideBankEntry = -1;
    m_otoEditorEntry = -1;
    m_otoUnsaved = false;
    applySideBankFilter();
    syncSideBankCard();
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
    m_phonemesReady = false;

    m_settings.lastVoicebankDir = dir;
    m_settings.save();
    refreshOtoList();
    refreshVoiceColors();
    loadPhonemizer(); // the voicebank may bring one
    syncSingerDisplay();
    refreshCrossfades();
    syncInspectorFromNote(m_pianoRoll->selectedNoteId());
    statusBar()->showMessage(T("Voicebank '%1' loaded (%2 entries)")
                                 .arg(QString::fromStdString(m_voicebank.name))
                                 .arg(m_voicebank.entries.size()));
}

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

void MainWindow::applyOtoChange() {
    stopAudioWork();
    m_vbCache.setVoicebank(m_voicebank);
    m_synth.clearCache();
    refreshVoiceColors();
    refreshCrossfades();
    if (m_bankModel) static_cast<BankTableModel*>(m_bankModel)->touch();
    if (m_sideBankModel) static_cast<BankTableModel*>(m_sideBankModel)->touch();
}

QList<int> MainWindow::selectedBankEntries() const {
    QList<int> out;
    if (!m_bankTable || !m_bankModel) return out;
    std::set<int> rows;
    for (const QModelIndex& i : m_bankTable->selectionModel()->selectedIndexes()) rows.insert(i.row());
    if (rows.empty() && m_bankTable->currentIndex().isValid()) rows.insert(m_bankTable->currentIndex().row());
    for (int r : rows) {
        const int e = static_cast<BankTableModel*>(m_bankModel)->entryAt(r);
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
        const int row = static_cast<BankTableModel*>(m_bankModel)->rowOf(select);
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
    if (entries.size() > 1 &&
        QMessageBox::question(this, T("Delete Aliases"), T("Delete %1 aliases from oto.ini? (The WAV files stay.)").arg(entries.size()))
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
    m_voicebank.entries[static_cast<size_t>(m_otoEditorEntry)] = updated;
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
    const auto rendered = m_synth.renderOtoPreview(entry, *wav, noteNum, 650.0, chosen.get(), m_vbCache.getFrq(entry.wavFile, *wav),
                                                   m_vbCache.resolveWavPath(entry.wavFile));
    m_player.playBuffer(rendered.samples, rendered.sampleRate);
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
    refreshVoiceColors();
    if (m_bankModel) static_cast<BankTableModel*>(m_bankModel)->touch();
    if (m_sideBankModel) static_cast<BankTableModel*>(m_sideBankModel)->touch();
    m_otoUnsaved = false;
    if (m_sideBankEntry >= 0) showSideBankEntry(m_sideBankEntry);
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

    auto* sheet = new OtoSheetView(page);
    m_bankTable = sheet;
    m_bankModel = new BankTableModel(m_bankTable);
    static_cast<BankTableModel*>(m_bankModel)->setEntries(&m_voicebank.entries);
    static_cast<BankTableModel*>(m_bankModel)->setEditable(&m_voicebank.entries, [this](int entry) { onBankCellEdited(entry); });
    m_bankTable->setModel(m_bankModel);
    m_bankTable->setItemDelegate(new OtoSheetDelegate(sheet));
    m_bankTable->setSelectionBehavior(QAbstractItemView::SelectItems);
    m_bankTable->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_bankTable->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed | QAbstractItemView::AnyKeyPressed);
    m_bankTable->setTabKeyNavigation(true);
    m_bankTable->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_bankTable, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        QMenu menu(this);
        const QList<int> chosen = selectedBankEntries();
        menu.addAction(T("Rename"), this, [this]() { renameCurrentBankEntry(); })->setEnabled(chosen.size() == 1);
        menu.addAction(T("Duplicate"), this, [this]() { duplicateBankEntries(selectedBankEntries()); })->setEnabled(!chosen.isEmpty());
        menu.addAction(T("Delete %1 alias(es)").arg(chosen.size()), this, [this]() { deleteBankEntries(selectedBankEntries()); })
            ->setEnabled(!chosen.isEmpty());
        menu.addSeparator();
        menu.addAction(T("Save oto.ini"), this, &MainWindow::onOtoSaveRequested);
        menu.exec(m_bankTable->viewport()->mapToGlobal(pos));
    });
    // Delete, Ctrl+D and F2 on the sheet (when no cell is being typed into).
    auto* del = new QAction(m_bankTable);
    del->setShortcuts({QKeySequence::Delete, QKeySequence(Qt::Key_Backspace)});
    del->setShortcutContext(Qt::WidgetShortcut);
    connect(del, &QAction::triggered, this, [this]() { deleteBankEntries(selectedBankEntries()); });
    auto* dup = new QAction(m_bankTable);
    dup->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_D));
    dup->setShortcutContext(Qt::WidgetShortcut);
    connect(dup, &QAction::triggered, this, [this]() { duplicateBankEntries(selectedBankEntries()); });
    m_bankTable->addActions({del, dup});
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
                openOtoEntry(static_cast<BankTableModel*>(m_bankModel)->entryAt(current.row()));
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
        openOtoEntry(item->data(Qt::UserRole).toInt());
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

QWidget* MainWindow::buildSideBankPage(QWidget* parent) {
    auto* page = new QWidget(parent);
    auto* col = new QVBoxLayout(page);
    col->setContentsMargins(12, 10, 12, 10);
    col->setSpacing(6);

    // The bank: its picture, name and size, and the singers to choose from.
    auto* card = new QHBoxLayout();
    card->setSpacing(8);
    m_sideBankIcon = new QLabel(page);
    m_sideBankIcon->setFixedSize(48, 48);
    m_sideBankIcon->setScaledContents(true);
    auto* cardText = new QVBoxLayout();
    cardText->setSpacing(0);
    m_sideBankName = new QLabel(T("No voice bank loaded"), page);
    m_sideBankName->setFont(uiFont(14, true));
    m_sideBankInfo = new QLabel(page);
    m_sideBankInfo->setObjectName("dim");
    m_sideBankInfo->setWordWrap(true);
    cardText->addWidget(m_sideBankName);
    cardText->addWidget(m_sideBankInfo);
    card->addWidget(m_sideBankIcon);
    card->addLayout(cardText, 1);
    col->addLayout(card);

    auto* singerRow = new QHBoxLayout();
    singerRow->setSpacing(4);
    m_singerCombo = new QComboBox(page);
    m_singerCombo->setToolTip(T("Voicebanks of the singers folder"));
    connect(m_singerCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (idx < 0) return;
        const QString dir = m_singerCombo->itemData(idx).toString();
        if (!dir.isEmpty()) loadVoicebankDirectory(dir);
    });
    auto* refreshSingersBtn = new QPushButton(QStringLiteral("↻"), page);
    refreshSingersBtn->setFixedWidth(28);
    refreshSingersBtn->setToolTip(T("Rescan singers folder"));
    connect(refreshSingersBtn, &QPushButton::clicked, this, &MainWindow::scanSingersFolder);
    auto* profileBtn = new QPushButton(T("Profile"), page);
    profileBtn->setToolTip(T("Picture, author, terms of use and readme of the voicebank"));
    connect(profileBtn, &QPushButton::clicked, this, &MainWindow::showVoicebankProfile);
    singerRow->addWidget(m_singerCombo, 1);
    singerRow->addWidget(refreshSingersBtn);
    singerRow->addWidget(profileBtn);
    col->addLayout(singerRow);

    // The aliases, searched.
    m_sideBankSearch = new QLineEdit(page);
    m_sideBankSearch->setPlaceholderText(T("Search alias or file"));
    m_sideBankSearch->setClearButtonEnabled(true);
    connect(m_sideBankSearch, &QLineEdit::textChanged, this, [this](const QString&) { applySideBankFilter(); });
    col->addWidget(m_sideBankSearch);

    m_sideBankTable = new QTableView(page);
    auto* model = new BankTableModel(m_sideBankTable);
    model->setEntries(&m_voicebank.entries);
    m_sideBankModel = model;
    m_sideBankTable->setModel(model);
    m_sideBankTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_sideBankTable->setSelectionMode(QAbstractItemView::SingleSelection);
    m_sideBankTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_sideBankTable->verticalHeader()->setVisible(false);
    m_sideBankTable->verticalHeader()->setDefaultSectionSize(22);
    m_sideBankTable->setAlternatingRowColors(true);
    m_sideBankTable->setWordWrap(false);
    m_sideBankTable->setTextElideMode(Qt::ElideMiddle);
    for (int c = 2; c < 7; ++c) m_sideBankTable->setColumnHidden(c, true); // the values are below
    m_sideBankTable->setColumnWidth(0, 110);
    m_sideBankTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_sideBankTable->setMinimumHeight(200);
    m_sideBankTable->setToolTip(T("Double-click: sing this alias on the selected note"));
    connect(m_sideBankTable->selectionModel(), &QItemSelectionModel::currentRowChanged, this,
            [this](const QModelIndex& current, const QModelIndex&) {
                showSideBankEntry(static_cast<BankTableModel*>(m_sideBankModel)->entryAt(current.row()));
            });
    connect(m_sideBankTable, &QTableView::doubleClicked, this, [this](const QModelIndex& index) {
        const int entry = static_cast<BankTableModel*>(m_sideBankModel)->entryAt(index.row());
        const auto* note = m_pianoRoll->findNoteById(m_pianoRoll->selectedNoteId());
        if (entry < 0 || !note) return;
        core::Note updated = *note;
        const auto& e = m_voicebank.entries[static_cast<size_t>(entry)];
        updated.lyric = e.alias.empty() ? e.wavFile : e.alias;
        m_pianoRoll->updateNote(updated);
        syncInspectorFromNote(note->id);
    });
    col->addWidget(m_sideBankTable, 1);

    // The alias picked: over its sample, and its values, which can be changed here.
    m_sideOtoPreview = new OtoPreview(page);
    col->addWidget(m_sideOtoPreview);
    auto* values = new QGridLayout();
    values->setHorizontalSpacing(6);
    values->setVerticalSpacing(3);
    const char* const names[] = {"Offset", "Consonant", "Cutoff", "Preutt.", "Overlap"};
    const char* const tips[] = {
        "Where the sample starts: what is before it is skipped",
        "The fixed part after the offset, kept as recorded (the consonant)",
        "Where the sample ends: negative, measured from the offset; positive, from the end of the file",
        "How much of the sample sounds before the note starts",
        "How long it crossfades with the previous note",
    };
    for (int i = 0; i < 5; ++i) {
        auto* box = new QDoubleSpinBox(page);
        box->setRange(i == 2 ? -100000.0 : (i == 4 ? -2000.0 : 0.0), 100000.0);
        box->setDecimals(1);
        box->setSuffix(QStringLiteral(" ms"));
        box->setKeyboardTracking(false);
        box->setToolTip(T(tips[i]));
        box->setEnabled(false);
        connect(box, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this]() { editSideBankEntry(); });
        m_sideOtoSpins[static_cast<size_t>(i)] = box;
        auto* label = new QLabel(T(names[i]), page);
        label->setToolTip(T(tips[i]));
        values->addWidget(label, i / 2, (i % 2) * 2);
        values->addWidget(box, i / 2, (i % 2) * 2 + 1);
    }
    col->addLayout(values);
    m_sideOtoState = new QLabel(page);
    m_sideOtoState->setObjectName("dim");
    m_sideOtoState->setWordWrap(true);
    col->addWidget(m_sideOtoState);

    auto* actions = new QGridLayout();
    actions->setSpacing(4);
    auto* playBtn = new QPushButton(T("▶ Play"), page);
    playBtn->setToolTip(T("Hear the alias as a note sings it"));
    auto* useBtn = new QPushButton(T("Use on note"), page);
    useBtn->setToolTip(T("Sing this alias on the selected note"));
    auto* editorBtn = new QPushButton(T("Oto editor"), page);
    editorBtn->setToolTip(T("Open this alias in the Voice bank page, with the full editor and the checks"));
    auto* saveBtn = new QPushButton(T("Save oto.ini"), page);
    saveBtn->setObjectName("primary");
    saveBtn->setToolTip(T("Write the changed values to the voicebank's oto.ini files"));
    for (QPushButton* b : {playBtn, useBtn, editorBtn, saveBtn}) b->setFocusPolicy(Qt::NoFocus);
    actions->addWidget(playBtn, 0, 0);
    actions->addWidget(useBtn, 0, 1);
    actions->addWidget(editorBtn, 1, 0);
    actions->addWidget(saveBtn, 1, 1);
    col->addLayout(actions);
    connect(playBtn, &QPushButton::clicked, this, [this]() {
        if (m_sideBankEntry >= 0) onOtoAuditionRequested(m_voicebank.entries[static_cast<size_t>(m_sideBankEntry)]);
    });
    connect(useBtn, &QPushButton::clicked, this, [this]() {
        const QModelIndex current = m_sideBankTable->currentIndex();
        if (current.isValid()) emit m_sideBankTable->doubleClicked(current);
    });
    connect(editorBtn, &QPushButton::clicked, this, [this]() {
        if (m_sideBankEntry < 0) return;
        showPage(m_bankPageIndex);
        openOtoEntry(m_sideBankEntry);
        if (m_bankTable && m_bankModel) {
            const int row = static_cast<BankTableModel*>(m_bankModel)->rowOf(m_sideBankEntry);
            if (row >= 0) m_bankTable->selectRow(row);
        }
    });
    connect(saveBtn, &QPushButton::clicked, this, [this]() {
        // The editor writes what it shows over its entry: let it show this one.
        if (m_sideBankEntry >= 0) openOtoEntry(m_sideBankEntry);
        onOtoSaveRequested();
    });
    showSideBankEntry(-1);
    return page;
}

void MainWindow::syncSideBankCard() {
    if (!m_sideBankName) return;
    const bool loaded = !m_voicebank.entries.empty();
    m_sideBankName->setText(loaded ? QString::fromStdString(m_voicebank.name) : T("No voice bank loaded"));
    std::set<std::string> files;
    for (const auto& e : m_voicebank.entries) files.insert(e.wavFile);
    QString info = loaded ? T("%1 aliases · %2 samples").arg(m_voicebank.entries.size()).arg(files.size()) : T("Choose a singer below");
    if (loaded && !m_voicebank.author.empty()) info += QStringLiteral("\n") + T("by %1").arg(QString::fromStdString(m_voicebank.author));
    m_sideBankInfo->setText(info);
    QPixmap picture;
    if (!m_voicebank.imagePath.empty()) {
        picture.load(QString::fromStdString((std::filesystem::path(m_voicebank.rootDir) / m_voicebank.imagePath).string()));
    }
    m_sideBankIcon->setPixmap(picture);
    m_sideBankIcon->setVisible(!picture.isNull());
}

void MainWindow::applySideBankFilter() {
    if (!m_sideBankModel) return;
    const auto& entries = m_voicebank.entries;
    const QString query = m_sideBankSearch ? m_sideBankSearch->text().trimmed().toLower() : QString();
    std::vector<int> rows;
    rows.reserve(entries.size());
    for (int i = 0; i < static_cast<int>(entries.size()); ++i) {
        const core::OtoEntry& e = entries[static_cast<size_t>(i)];
        if (!query.isEmpty() && !QString::fromStdString(e.alias).toLower().contains(query) &&
            !QString::fromStdString(e.wavFile).toLower().contains(query)) continue;
        rows.push_back(i);
    }
    auto* model = static_cast<BankTableModel*>(m_sideBankModel);
    model->setRows(std::move(rows));
    if (m_sideBankEntry >= static_cast<int>(entries.size())) m_sideBankEntry = -1;
    const int row = model->rowOf(m_sideBankEntry);
    if (row >= 0) {
        const QSignalBlocker blocker(m_sideBankTable->selectionModel());
        m_sideBankTable->selectRow(row);
    }
    showSideBankEntry(m_sideBankEntry);
}

void MainWindow::showSideBankEntry(int entry) {
    if (!m_sideOtoPreview) return;
    const bool valid = entry >= 0 && entry < static_cast<int>(m_voicebank.entries.size());
    m_sideBankEntry = valid ? entry : -1;
    if (!valid) {
        m_sideOtoPreview->setEntry(std::nullopt, nullptr);
    } else {
        const auto& e = m_voicebank.entries[static_cast<size_t>(entry)];
        m_sideOtoPreview->setEntry(e, m_vbCache.getWav(e.wavFile));
    }
    const double values[] = {
        valid ? m_voicebank.entries[static_cast<size_t>(entry)].offsetMs : 0.0,
        valid ? m_voicebank.entries[static_cast<size_t>(entry)].consonantMs : 0.0,
        valid ? m_voicebank.entries[static_cast<size_t>(entry)].cutoffMs : 0.0,
        valid ? m_voicebank.entries[static_cast<size_t>(entry)].preutteranceMs : 0.0,
        valid ? m_voicebank.entries[static_cast<size_t>(entry)].overlapMs : 0.0,
    };
    for (size_t i = 0; i < m_sideOtoSpins.size(); ++i) {
        const QSignalBlocker blocker(m_sideOtoSpins[i]);
        m_sideOtoSpins[i]->setEnabled(valid);
        m_sideOtoSpins[i]->setValue(values[i]);
    }
    m_sideOtoState->setText(m_otoUnsaved ? T("Changed values are used at once; save to keep them in oto.ini.")
                                         : valid ? T("Orange: consonant kept as recorded. Blue: vowel stretched. Red line: preutterance. Green: overlap.")
                                                 : QString());
}

void MainWindow::editSideBankEntry() {
    if (m_sideBankEntry < 0 || m_sideBankEntry >= static_cast<int>(m_voicebank.entries.size())) return;
    core::OtoEntry& e = m_voicebank.entries[static_cast<size_t>(m_sideBankEntry)];
    e.offsetMs = m_sideOtoSpins[0]->value();
    e.consonantMs = m_sideOtoSpins[1]->value();
    e.cutoffMs = m_sideOtoSpins[2]->value();
    e.preutteranceMs = m_sideOtoSpins[3]->value();
    e.overlapMs = m_sideOtoSpins[4]->value();
    m_otoUnsaved = true;
    applyOtoChange();
    if (m_otoEditorEntry == m_sideBankEntry) openOtoEntry(m_sideBankEntry);
    showSideBankEntry(m_sideBankEntry);
}

} // namespace utau::ui

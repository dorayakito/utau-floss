// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// MainWindow: what each layer and note sings with (its own singer and phonemizer), moving layers and
// notes around, and lyrics written for another kind of voicebank (CV, VCV, CVVC).
#include "ui/mainwindow/MainWindow.hpp"
#include "ui/pianoroll/PianoRollWidget.hpp"
#include "ui/app/Translator.hpp"
#include "ui/app/AppStyle.hpp"

#include "audio/engine/VoicebankCache.hpp"
#include "core/lyrics/LyricStyle.hpp"

#include <QActionGroup>
#include <QHash>
#include <QIcon>
#include <QProxyStyle>
#include <QHBoxLayout>
#include <QLabel>
#include <QPixmapCache>
#include <QSignalBlocker>
#include <QSlider>
#include <QWidgetAction>
#include <QComboBox>
#include <QFileDialog>
#include "ui/app/FileDialogs.hpp"
#include <QFileInfo>
#include <QMenu>
#include <QMessageBox>
#include <QStatusBar>
#include <QTimer>

#include <algorithm>
#include <filesystem>
#include <set>

namespace utau::ui {

namespace {
QString folderName(const std::string& dir) {
    return QString::fromStdString(std::filesystem::path(dir).filename().string());
}
} // namespace

// ---------------------------------------------------------------------------
// Layers
// ---------------------------------------------------------------------------

void MainWindow::moveLayer(int from, int to) {
    const int n = static_cast<int>(m_project.tracks.size());
    if (from < 0 || from >= n || to < 0 || to >= n || from == to) return;
    syncActiveTrackFromRoll();
    const int activeId = m_project.activeTrack().id;
    core::Track moved = std::move(m_project.tracks[static_cast<size_t>(from)]);
    m_project.tracks.erase(m_project.tracks.begin() + from);
    m_project.tracks.insert(m_project.tracks.begin() + to, std::move(moved));
    for (int i = 0; i < n; ++i) {
        if (m_project.tracks[static_cast<size_t>(i)].id == activeId) m_project.activeTrackIndex = i;
    }
    refreshLayersList();
    updateGhostTracks();
    pushUndoSnapshot();
}

void MainWindow::deleteLayer(int idx) {
    if (m_project.tracks.size() <= 1) {
        statusBar()->showMessage(T("A song keeps at least one layer."), 3000);
        return;
    }
    syncActiveTrackFromRoll();
    if (idx < 0 || static_cast<size_t>(idx) >= m_project.tracks.size()) return;
    const auto& tr = m_project.tracks[static_cast<size_t>(idx)];
    if (!tr.notes.empty() &&
        QMessageBox::question(this, T("Delete Layer"),
                              T("Delete the layer \"%1\" and its %2 notes?").arg(QString::fromStdString(tr.name)).arg(tr.notes.size()))
            != QMessageBox::Yes) {
        return;
    }
    const int active = m_project.activeTrackIndex;
    m_project.tracks.erase(m_project.tracks.begin() + idx);
    if (idx < active || active >= static_cast<int>(m_project.tracks.size())) m_project.activeTrackIndex = std::max(0, active - 1);
    applyProjectToUi();
    pushUndoSnapshot();
}

void MainWindow::setLayerSinger(int idx, const QString& dir) {
    if (idx < 0 || static_cast<size_t>(idx) >= m_project.tracks.size()) return;
    if (!dir.isEmpty() && !audio::isUtauVoicebank(dir.toStdString())) {
        statusBar()->showMessage(T("No UTAU voicebank (oto.ini) in %1.").arg(dir));
        return;
    }
    auto& track = m_project.tracks[static_cast<size_t>(idx)];
    const std::string wanted = dir.toStdString() == m_vbCache.rootDir() ? std::string() : dir.toStdString();
    if (track.voiceDir == wanted) return;
    const bool wasPlaying = m_playing;
    if (wasPlaying) onPause();
    track.voiceDir = wanted;
    syncLayerVoices();
    syncSingerDisplay();
    refreshCrossfades();
    refreshLayersList();
    pushUndoSnapshot();
    statusBar()->showMessage(wanted.empty() ? T("The layer %1 sings with the project's voicebank.").arg(QString::fromStdString(track.name))
                                            : T("The layer %1 sings with %2.").arg(QString::fromStdString(track.name), folderName(wanted)));
    if (wasPlaying) onPlayToggle();
}

void MainWindow::setLayerPhonemizer(int idx, const QString& name) {
    if (idx < 0 || static_cast<size_t>(idx) >= m_project.tracks.size()) return;
    auto& track = m_project.tracks[static_cast<size_t>(idx)];
    if (track.phonemizer == name.toStdString()) return;
    track.phonemizer = name.toStdString();
    if (syncLayerVoices() || true) phonemizerChanged();
    refreshLayersList();
    pushUndoSnapshot();
}

namespace {
/// Menus whose icons are the voicebanks' pictures, large enough to tell the singers apart.
class SingerMenuStyle : public QProxyStyle {
public:
    using QProxyStyle::QProxyStyle;
    int pixelMetric(PixelMetric metric, const QStyleOption* option, const QWidget* widget) const override {
        if (metric == PM_SmallIconSize) return 32;
        return QProxyStyle::pixelMetric(metric, option, widget);
    }
};
} // namespace

QIcon MainWindow::singerIcon(const QString& dir) {
    // The face of each folder is read once: the menu opens often, and the files rarely change.
    static QHash<QString, QString> pictures;
    auto it = pictures.find(dir);
    if (it == pictures.end()) {
        const audio::BankFace face = audio::readBankFace(dir.toStdString());
        it = pictures.insert(dir, QString::fromStdString(face.imagePath.empty() ? face.portraitPath : face.imagePath));
    }
    const QPixmap picture = bankPicture(it.value(), 32, devicePixelRatioF());
    return picture.isNull() ? QIcon() : QIcon(picture);
}

QString MainWindow::singerName(const QString& dir) {
    static QHash<QString, QString> names;
    auto it = names.find(dir);
    if (it == names.end()) {
        const audio::BankFace face = audio::readBankFace(dir.toStdString());
        QString name = QString::fromStdString(face.name).trimmed();
        if (name.isEmpty()) name = QFileInfo(dir).fileName();
        it = names.insert(dir, name);
    }
    return it.value();
}

QString MainWindow::layerSingerFolder(int index) const {
    const auto& t = m_project.tracks[static_cast<size_t>(index)];
    return QString::fromStdString(t.voiceDir.empty() ? m_vbCache.rootDir() : t.voiceDir);
}

void MainWindow::addSingerMenu(QMenu* parent, int idx) {
    const auto& track = m_project.tracks[static_cast<size_t>(idx)];
    QMenu* menu = parent->addMenu(T("Singer"));
    auto* style = new SingerMenuStyle();
    style->setParent(menu);
    menu->setStyle(style);
    auto* group = new QActionGroup(menu);
    const QString project = m_vbCache.rootDir().empty() ? T("none loaded") : QString::fromStdString(m_voicebank.name);
    const auto add = [&](const QString& text, const QString& dir, bool checked) {
        auto* act = menu->addAction(QString(text).replace('&', "&&"), this, [this, idx, dir]() { setLayerSinger(idx, dir); });
        const QString folder = dir.isEmpty() ? QString::fromStdString(m_vbCache.rootDir()) : dir;
        if (!folder.isEmpty()) act->setIcon(singerIcon(folder));
        act->setCheckable(true);
        act->setChecked(checked);
        group->addAction(act);
    };
    add(T("The project's voicebank (%1)").arg(project), {}, track.voiceDir.empty());
    menu->addSeparator();
    bool listed = track.voiceDir.empty();
    if (m_singerCombo) {
        for (int i = 0; i < m_singerCombo->count(); ++i) {
            const QString dir = m_singerCombo->itemData(i).toString();
            if (dir.isEmpty()) continue;
            const bool current = dir.toStdString() == track.voiceDir;
            listed = listed || current;
            add(m_singerCombo->itemText(i), dir, current);
        }
    }
    if (!listed) add(folderName(track.voiceDir), QString::fromStdString(track.voiceDir), true);
    menu->addSeparator();
    menu->addAction(T("Choose Folder..."), this, [this, idx]() {
        const QString dir = utau::ui::getExistingDirectory(this, T("Select Voicebank Folder"), m_settings.singersDir);
        if (!dir.isEmpty()) setLayerSinger(idx, dir);
    });
}

void MainWindow::addPhonemizerChoices(QMenu* menu, const std::string& current, const QString& inheritLabel,
                                      const std::function<void(const QString&)>& apply) {
    auto* group = new QActionGroup(menu);
    const auto add = [&](QMenu* target, const QString& text, const QString& name) {
        auto* act = target->addAction(QString(text).replace('&', "&&"), this, [apply, name]() { apply(name); });
        act->setCheckable(true);
        act->setChecked(name.toStdString() == current);
        group->addAction(act);
    };
    add(menu, inheritLabel, {});
    add(menu, T("Automatic (built-in)"), QString::fromLatin1(core::kAutomaticPhonemizer));
    if (!phonemizerPath(QStringLiteral("@voicebank")).isEmpty()) add(menu, T("From the voicebank (phonemizer.txt)"), QStringLiteral("@voicebank"));
    menu->addSeparator();
    const QStringList names = phonemizerNames();
    const QString cur = QString::fromStdString(current);
    addPhonemizersByLanguage(menu, names, cur, [&](QMenu* sub, const QString& name) { add(sub, name, name); });
    if (!cur.isEmpty() && cur != core::kAutomaticPhonemizer && cur != "@voicebank" && !names.contains(cur)) {
        add(menu, T("%1 (not found)").arg(cur), cur);
    }
}

QString MainWindow::phonemizerLabel(const std::string& name) const {
    if (name.empty()) return {};
    if (name == core::kAutomaticPhonemizer) return T("Automatic (built-in)");
    if (name == "@voicebank") return T("from the voicebank");
    return QString::fromStdString(name);
}

void MainWindow::addLayerVoiceMenus(QMenu* menu, int idx) {
    if (idx < 0 || static_cast<size_t>(idx) >= m_project.tracks.size()) return;
    addSingerMenu(menu, idx);
    QMenu* phon = menu->addMenu(T("Phonemizer"));
    const QString projectOne = m_project.phonemizer.empty() ? T("Automatic (built-in)") : phonemizerLabel(m_project.phonemizer);
    addPhonemizerChoices(phon, m_project.tracks[static_cast<size_t>(idx)].phonemizer, T("Same as the project (%1)").arg(projectOne),
                         [this, idx](const QString& name) { setLayerPhonemizer(idx, name); });
}

void MainWindow::addLayerActions(QMenu* menu, int idx) {
    const int n = static_cast<int>(m_project.tracks.size());
    if (idx < 0 || idx >= n) return;
    const auto& track = m_project.tracks[static_cast<size_t>(idx)];
    const int fxCount = effectCount(idx);
    menu->addAction(fxCount > 0 ? T("Effects (%1)...").arg(fxCount) : T("Effects..."), this, [this, idx]() { openEffects(idx); });
    menu->addSeparator();
    auto* mute = menu->addAction(T("Mute"), this, [this, idx]() { toggleLayer(idx, &core::Track::muted); });
    mute->setCheckable(true);
    mute->setChecked(track.muted);
    auto* solo = menu->addAction(T("Solo"), this, [this, idx]() { toggleLayer(idx, &core::Track::solo); });
    solo->setCheckable(true);
    solo->setChecked(track.solo);
    menu->addSeparator();
    menu->addAction(T("New Layer"), this, [this, idx]() {
        editLayer(idx);
        addLayer(false);
    });
    menu->addAction(T("Duplicate Layer"), this, [this, idx]() {
        editLayer(idx);
        addLayer(true);
    });
    menu->addAction(T("Move Up"), this, [this, idx]() { moveLayer(idx, idx - 1); })->setEnabled(idx > 0);
    menu->addAction(T("Move Down"), this, [this, idx]() { moveLayer(idx, idx + 1); })->setEnabled(idx + 1 < n);
    menu->addAction(T("Delete Layer"), this, [this, idx]() { deleteLayer(idx); })->setEnabled(n > 1);
}

const core::Voicebank& MainWindow::voicebankForTrack(const core::Track& track) const {
    if (!track.voiceDir.empty()) {
        if (const auto it = m_layerVoices.find(track.voiceDir); it != m_layerVoices.end()) return it->second->voicebank;
    }
    return m_voicebank;
}

void MainWindow::syncSingerDisplay() {
    if (!m_pianoRoll) return;
    updateDiscord();
    const core::Voicebank& vb = voicebankForTrack(m_project.activeTrack());
    const bool own = &vb != &m_voicebank;
    const auto load = [&vb](const std::string& relative) {
        QPixmap pm;
        if (relative.empty()) return pm;
        const QString path = QString::fromStdString((std::filesystem::path(vb.rootDir) / relative).string());
        if (!QPixmapCache::find(path, &pm) && pm.load(path)) QPixmapCache::insert(path, pm);
        return pm;
    };
    if (m_vbIconLabel) {
        const QPixmap icon = load(vb.imagePath);
        m_vbIconLabel->setPixmap(icon.isNull() ? defaultSingerIcon(devicePixelRatioF())
                                               : icon.scaled(56 * 2, 56 * 2, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation));
        m_vbIconLabel->setToolTip(own ? T("%1 (singer of the layer %2)").arg(QString::fromStdString(vb.name), QString::fromStdString(m_project.activeTrack().name))
                                      : T("Click to view Voicebank Profile (character.txt / readme.txt)"));
    }
    m_pianoRoll->setVoicebankName(vb.entries.empty() && !own ? QString() : QString::fromStdString(vb.name));

    // The portrait: character.yaml's, else the bank's picture, more faintly.
    QPixmap portrait;
    double opacity = 0.0;
    if (m_settings.showPortrait) {
        portrait = load(vb.portraitPath);
        opacity = vb.portraitOpacity;
        if (portrait.isNull()) {
            portrait = load(vb.imagePath);
            opacity = 0.3;
        }
        if (m_settings.portraitOpacity >= 0) opacity = m_settings.portraitOpacity / 100.0;
    }
    m_pianoRoll->setPortrait(portrait, opacity);
}

void MainWindow::addPortraitMenu(QMenu* viewMenu) {
    QMenu* menu = viewMenu->addMenu(T("Singer Portrait"));
    auto* show = menu->addAction(T("Show Behind the Notes"));
    show->setCheckable(true);
    show->setChecked(m_settings.showPortrait);
    connect(show, &QAction::toggled, this, [this](bool on) {
        m_settings.showPortrait = on;
        m_settings.save();
        syncSingerDisplay();
    });
    // Opacity, with a slider in the menu itself, so the change is seen while it is dragged.
    auto* box = new QWidget(menu);
    auto* row = new QHBoxLayout(box);
    row->setContentsMargins(12, 4, 12, 4);
    auto* label = new QLabel(T("Opacity"), box);
    auto* slider = new QSlider(Qt::Horizontal, box);
    slider->setRange(0, 100);
    slider->setMinimumWidth(140);
    auto* value = new QLabel(box);
    value->setMinimumWidth(36);
    const auto current = [this]() {
        if (m_settings.portraitOpacity >= 0) return m_settings.portraitOpacity;
        const auto& vb = voicebankForTrack(m_project.activeTrack());
        return static_cast<int>(std::lround((vb.portraitPath.empty() ? 0.3 : vb.portraitOpacity) * 100.0));
    };
    slider->setValue(current());
    value->setText(QStringLiteral("%1%").arg(slider->value()));
    connect(slider, &QSlider::valueChanged, this, [this, value](int v) {
        value->setText(QStringLiteral("%1%").arg(v));
        m_settings.portraitOpacity = v;
        syncSingerDisplay();
    });
    connect(slider, &QSlider::sliderReleased, this, [this]() { m_settings.save(); });
    row->addWidget(label);
    row->addWidget(slider, 1);
    row->addWidget(value);
    auto* action = new QWidgetAction(menu);
    action->setDefaultWidget(box);
    menu->addAction(action);
    menu->addAction(T("Use the Voicebank's Opacity"), this, [this, slider]() {
        m_settings.portraitOpacity = -1;
        m_settings.save();
        syncSingerDisplay();
        const QSignalBlocker blocker(slider);
        const auto& vb = voicebankForTrack(m_project.activeTrack());
        slider->setValue(static_cast<int>(std::lround((vb.portraitPath.empty() ? 0.3 : vb.portraitOpacity) * 100.0)));
    });
    connect(menu, &QMenu::aboutToShow, this, [slider, current, value]() {
        const QSignalBlocker blocker(slider);
        slider->setValue(current());
        value->setText(QStringLiteral("%1%").arg(slider->value()));
    });
}

// ---------------------------------------------------------------------------
// Notes
// ---------------------------------------------------------------------------

void MainWindow::setNotesPhonemizer(const QList<int>& ids, const QString& name) {
    const std::string value = name.toStdString();
    const int changed = editNotes(ids, [&value](core::Note& n) { n.phonemizer = value; });
    if (changed == 0) return;
    syncActiveTrackFromRoll();
    syncLayerVoices();
    phonemizerChanged();
    statusBar()->showMessage(name.isEmpty() ? T("%1 note(s) follow the layer's phonemizer.").arg(changed)
                                            : T("Phonemizer of %1 note(s): %2").arg(changed).arg(phonemizerLabel(value)));
}

void MainWindow::convertLyricStyleOf(const QList<int>& ids, int from, int to) {
    std::vector<core::Note> notes = m_pianoRoll->notes();
    int nextId = 1;
    for (const auto& n : notes) nextId = std::max(nextId, n.id + 1);
    int changed = 0;
    notes = core::convertLyricStyle(std::move(notes), std::set<int>(ids.begin(), ids.end()), static_cast<core::LyricStyle>(from),
                                    static_cast<core::LyricStyle>(to), nextId, &changed);
    if (changed == 0) {
        statusBar()->showMessage(T("No lyric changed."));
        return;
    }
    // The new VC notes are selected too, so that a second conversion takes them along.
    QList<int> selection = ids;
    for (const auto& n : notes) {
        if (n.id >= nextId) selection << n.id;
    }
    m_pianoRoll->replaceNotes(std::move(notes));
    m_pianoRoll->selectNotes(selection);
    onNotesChanged();
    statusBar()->showMessage(T("%1 note(s) changed.").arg(changed));
}

void MainWindow::moveNotesToLayer(const QList<int>& ids, int layer, bool copy) {
    if (layer < 0 || static_cast<size_t>(layer) >= m_project.tracks.size() || layer == m_project.activeTrackIndex) return;
    const std::set<int> wanted(ids.begin(), ids.end());
    std::vector<core::Note> keep, moved;
    for (const auto& n : m_pianoRoll->notes()) {
        if (wanted.count(n.id)) moved.push_back(n);
        if (copy || !wanted.count(n.id)) keep.push_back(n);
    }
    if (moved.empty()) return;
    auto& target = m_project.tracks[static_cast<size_t>(layer)];
    int nextId = 1;
    for (const auto& n : target.notes) nextId = std::max(nextId, n.id + 1);
    for (auto& n : moved) {
        n.id = nextId++;
        target.notes.push_back(std::move(n));
    }
    std::stable_sort(target.notes.begin(), target.notes.end(),
                     [](const core::Note& a, const core::Note& b) { return a.startTick < b.startTick; });
    if (!copy) m_pianoRoll->replaceNotes(std::move(keep));
    syncActiveTrackFromRoll();
    updateGhostTracks();
    onNotesChanged();
    refreshLayersList();
    statusBar()->showMessage((copy ? T("%1 note(s) copied to %2.") : T("%1 note(s) moved to %2."))
                                 .arg(ids.size())
                                 .arg(QString::fromStdString(target.name)));
}

void MainWindow::extendNotesToNext(const QList<int>& ids) {
    // Legato: each note reaches the start of the next one, so that nothing is silent between them.
    std::vector<core::Note> sorted = m_pianoRoll->notes();
    std::stable_sort(sorted.begin(), sorted.end(), [](const core::Note& a, const core::Note& b) { return a.startTick < b.startTick; });
    std::unordered_map<int, int> nextStart;
    for (size_t i = 0; i + 1 < sorted.size(); ++i) {
        for (size_t k = i + 1; k < sorted.size(); ++k) {
            if (sorted[k].startTick > sorted[i].startTick) {
                nextStart[sorted[i].id] = sorted[k].startTick;
                break;
            }
        }
    }
    const int changed = editNotes(ids, [&nextStart](core::Note& n) {
        const auto it = nextStart.find(n.id);
        if (it != nextStart.end()) n.lengthTicks = std::max(1, it->second - n.startTick);
    });
    if (changed > 0) statusBar()->showMessage(T("%1 note(s) now reach the next one.").arg(changed));
}

void MainWindow::splitNotes(const QList<int>& ids) {
    std::vector<core::Note> notes = m_pianoRoll->notes();
    int nextId = 1;
    for (const auto& n : notes) nextId = std::max(nextId, n.id + 1);
    const std::set<int> wanted(ids.begin(), ids.end());
    const int snap = std::max(1, m_pianoRoll->snapTicks());
    std::vector<core::Note> added;
    for (auto& n : notes) {
        if (!wanted.count(n.id) || n.lengthTicks < 2) continue;
        int half = n.lengthTicks / 2;
        if (n.lengthTicks >= 2 * snap) half = std::max(snap, (half / snap) * snap);
        core::Note second = n;
        second.id = nextId++;
        second.startTick = n.startTick + half;
        second.lengthTicks = n.lengthTicks - half;
        second.lyric = "+"; // goes on with the same vowel
        second.pitchBend.clear();
        n.lengthTicks = half;
        added.push_back(std::move(second));
    }
    if (added.empty()) return;
    const int count = static_cast<int>(added.size());
    notes.insert(notes.end(), added.begin(), added.end());
    m_pianoRoll->replaceNotes(std::move(notes));
    onNotesChanged();
    statusBar()->showMessage(T("%1 note(s) split in two.").arg(count));
}

void MainWindow::joinNotes(const QList<int>& ids) {
    // The selected notes that follow one another become one, with the lyric of the first.
    std::vector<core::Note> notes = m_pianoRoll->notes();
    std::stable_sort(notes.begin(), notes.end(), [](const core::Note& a, const core::Note& b) { return a.startTick < b.startTick; });
    const std::set<int> wanted(ids.begin(), ids.end());
    std::vector<core::Note> out;
    int joined = 0;
    for (auto& n : notes) {
        if (!out.empty() && wanted.count(n.id) && wanted.count(out.back().id) && n.noteNum == out.back().noteNum &&
            n.startTick <= out.back().startTick + out.back().lengthTicks + 5) {
            out.back().lengthTicks = std::max(out.back().lengthTicks, n.startTick + n.lengthTicks - out.back().startTick);
            ++joined;
            continue;
        }
        out.push_back(std::move(n));
    }
    if (joined == 0) {
        statusBar()->showMessage(T("Select notes of the same pitch that follow one another to join them."));
        return;
    }
    m_pianoRoll->replaceNotes(std::move(out));
    onNotesChanged();
    statusBar()->showMessage(T("%1 note(s) joined.").arg(joined + 1));
}

void MainWindow::addNoteMenuExtras(QMenu& menu, const QList<int>& ids) {
    const core::Note* first = m_pianoRoll->findNoteById(ids.first());

    // What the clipboard does, here too.
    QMenu* edit = menu.addMenu(T("Edit"));
    edit->addAction(T("Cut"), this, [this, ids]() {
        m_pianoRoll->selectNotes(ids);
        m_pianoRoll->cutSelected();
    });
    edit->addAction(T("Copy"), this, [this, ids]() {
        m_pianoRoll->selectNotes(ids);
        m_pianoRoll->copySelected();
    });
    edit->addAction(T("Paste"), this, [this]() { m_pianoRoll->pasteClipboard(); });
    edit->addAction(T("Duplicate"), this, [this, ids]() {
        m_pianoRoll->selectNotes(ids);
        m_pianoRoll->duplicateSelected();
    });
    edit->addSeparator();
    edit->addAction(T("Split in Two"), this, [this, ids]() { splitNotes(ids); });
    edit->addAction(T("Join"), this, [this, ids]() { joinNotes(ids); })->setEnabled(ids.size() > 1);
    edit->addAction(T("Legato (reach the next note)"), this, [this, ids]() { extendNotesToNext(ids); });
    edit->addSeparator();
    edit->addAction(T("Select All Notes After This"), this, [this, first]() {
        if (!first) return;
        QList<int> after;
        for (const auto& n : m_pianoRoll->notes()) {
            if (n.startTick >= first->startTick) after << n.id;
        }
        m_pianoRoll->selectNotes(after);
    });
    if (first) {
        menu.addAction(T("Play from This Note"), this, [this, tick = first->startTick]() {
            if (m_playing) onPause();
            m_pianoRoll->setPlayheadTick(tick);
            onPlayToggle();
        });
    }

    // Another layer
    if (m_project.tracks.size() > 1) {
        QMenu* move = menu.addMenu(T("Move to Layer"));
        QMenu* copy = menu.addMenu(T("Copy to Layer"));
        for (size_t i = 0; i < m_project.tracks.size(); ++i) {
            if (static_cast<int>(i) == m_project.activeTrackIndex) continue;
            const QString name = QString::fromStdString(m_project.tracks[i].name).replace('&', "&&");
            move->addAction(name, this, [this, ids, i]() { moveNotesToLayer(ids, static_cast<int>(i), false); });
            copy->addAction(name, this, [this, ids, i]() { moveNotesToLayer(ids, static_cast<int>(i), true); });
        }
    }

    // The phonemizer of these notes, over the layer's.
    QMenu* phon = menu.addMenu(T("Phonemizer"));
    const auto& track = m_project.activeTrack();
    QString layerOne = phonemizerLabel(track.phonemizer);
    if (layerOne.isEmpty()) layerOne = m_project.phonemizer.empty() ? T("Automatic (built-in)") : phonemizerLabel(m_project.phonemizer);
    std::string current = first ? first->phonemizer : std::string();
    for (int id : ids) {
        if (const auto* n = m_pianoRoll->findNoteById(id); n && n->phonemizer != current) current = "\x01"; // mixed: none checked
    }
    addPhonemizerChoices(phon, current, T("Same as the layer (%1)").arg(layerOne),
                         [this, ids](const QString& name) { setNotesPhonemizer(ids, name); });
}

void MainWindow::addLyricStyleActions(QMenu* lyric, const QList<int>& ids) {
    using S = core::LyricStyle;
    QMenu* style = lyric->addMenu(T("Convert for Another Voicebank Type"));
    const auto add = [&](const QString& text, S from, S to) {
        style->addAction(text, this, [this, ids, from, to]() { convertLyricStyleOf(ids, static_cast<int>(from), static_cast<int>(to)); });
    };
    add(T("VCV to CV"), S::VCV, S::CV);
    add(T("CV to VCV"), S::CV, S::VCV);
    add(T("CV to CVVC"), S::CV, S::CVVC);
    add(T("VCV to CVVC"), S::VCV, S::CVVC);
    style->addSeparator();
    add(T("CVVC to CV"), S::CVVC, S::CV);
    add(T("CVVC to VCV"), S::CVVC, S::VCV);
}

} // namespace utau::ui

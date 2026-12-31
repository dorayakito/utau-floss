// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// MainWindow: what the arrangement shows, and what is done from it.
#include "ui/mainwindow/MainWindow.hpp"
#include "core/tools/Phrases.hpp"
#include "ui/app/Translator.hpp"
#include "ui/pianoroll/ArrangementWidget.hpp"
#include "ui/pianoroll/MinimapWidget.hpp"
#include "ui/pianoroll/PianoRollWidget.hpp"
#include "ui/widgets/PhoneMenu.hpp"

#include <QMenu>
#include <QStatusBar>

#include <algorithm>

namespace utau::ui {

void MainWindow::createArrangement(QWidget* parent) {
    m_arrangement = new ArrangementWidget(m_pianoRoll, parent);
    m_arrangement->hide();
    m_arrangement->setProperty("utauHoldMenu", true);
    connect(m_arrangement, &ArrangementWidget::layerPicked, this, &MainWindow::editLayer);
    connect(m_arrangement, &ArrangementWidget::muteClicked, this, [this](int i) { toggleLayer(i, &core::Track::muted); });
    connect(m_arrangement, &ArrangementWidget::soloClicked, this, [this](int i) { toggleLayer(i, &core::Track::solo); });
    connect(m_arrangement, &ArrangementWidget::fxClicked, this, [this](int i) { openEffects(i); });
    connect(m_arrangement, &ArrangementWidget::renameRequested, this, &MainWindow::renameLayer);
    connect(m_arrangement, &ArrangementWidget::menuRequested, this, &MainWindow::showLayerMenu);
    connect(m_arrangement, &ArrangementWidget::layerMoved, this, &MainWindow::moveLayer);
    m_arrangement->setUserHeight(m_settings.arrangementHeight);
    connect(m_arrangement, &ArrangementWidget::userHeightChanged, this, [this](int px) {
        m_settings.arrangementHeight = px;
        m_settings.save();
    });
    connect(m_arrangement, &ArrangementWidget::emptyMenuRequested, this, [this](const QPoint& globalPos) {
        QMenu menu(this);
        menu.addAction(T("New Layer"), this, [this]() { addLayer(false); });
        menu.addAction(T("Duplicate Layer"), this, [this]() { addLayer(true); });
        execMenu(menu, globalPos, this, T("Layers"));
    });

    // The singer and phonemizer of a row: the same menus as the layer's.
    connect(m_arrangement, &ArrangementWidget::singerClicked, this, [this](int i, const QPoint& globalPos) {
        QMenu holder(this);
        addSingerMenu(&holder, i);
        if (QMenu* singers = holder.actions().value(0) ? holder.actions().value(0)->menu() : nullptr) {
            execMenu(*singers, globalPos, this, T("Singer"));
        }
    });
    connect(m_arrangement, &ArrangementWidget::phonemizerClicked, this, [this](int i, const QPoint& globalPos) {
        if (i < 0 || i >= static_cast<int>(m_project.tracks.size())) return;
        QMenu menu(this);
        const QString projectOne = m_project.phonemizer.empty() ? T("Automatic (built-in)") : phonemizerLabel(m_project.phonemizer);
        addPhonemizerChoices(&menu, m_project.tracks[static_cast<size_t>(i)].phonemizer, T("Same as the project (%1)").arg(projectOne),
                             [this, i](const QString& name) { setLayerPhonemizer(i, name); });
        execMenu(menu, globalPos, this, T("Phonemizer"));
    });

    // Volume and pan: heard while dragged, one undo step when released.
    connect(m_arrangement, &ArrangementWidget::volumeChanged, this, [this](int i, double volume) {
        if (i < 0 || i >= static_cast<int>(m_project.tracks.size())) return;
        m_project.tracks[static_cast<size_t>(i)].volume = volume;
        setDirty(true);
    });
    connect(m_arrangement, &ArrangementWidget::panChanged, this, [this](int i, double pan) {
        if (i < 0 || i >= static_cast<int>(m_project.tracks.size())) return;
        m_project.tracks[static_cast<size_t>(i)].pan = pan;
        setDirty(true);
    });
    connect(m_arrangement, &ArrangementWidget::mixCommitted, this, [this]() {
        refreshLayersList();
        pushUndoSnapshot();
    });
    connect(m_arrangement, &ArrangementWidget::backingFxClicked, this, [this](int i) { openEffects(kBackingFx + i); });
    connect(m_arrangement, &ArrangementWidget::backingMuteClicked, this, [this](int i) {
        if (i < 0 || i >= static_cast<int>(m_project.backings.size())) return;
        m_project.backings[static_cast<size_t>(i)].muted = !m_project.backings[static_cast<size_t>(i)].muted;
        applyBacking();
        pushUndoSnapshot();
    });

    // Blocks.
    connect(m_arrangement, &ArrangementWidget::blocksPressed, this, [this]() { syncActiveTrackFromRoll(); });
    m_arrangement->setDropCheck([this](const std::vector<core::NoteGroup>& blocks, int ticks, int layers, bool copy) {
        return core::canMoveNotes(m_project, blocks, ticks, layers, copy);
    });
    connect(m_arrangement, &ArrangementWidget::blocksMoved, this,
            [this](std::vector<core::NoteGroup> blocks, int ticks, int layers, bool copy) {
                if (core::moveNotes(m_project, blocks, ticks, layers, copy)) applyBlockEdit(blocks);
            });
    connect(m_arrangement, &ArrangementWidget::blocksDeleted, this, [this](const std::vector<core::NoteGroup>& blocks) {
        core::removeNotes(m_project, blocks);
        applyBlockEdit({});
    });
    connect(m_arrangement, &ArrangementWidget::blocksCopied, this, [this](const std::vector<core::NoteGroup>& blocks) {
        m_blockClip = core::takeNotes(m_project, blocks);
        statusBar()->showMessage(T("Blocks copied"), 3000);
    });
    connect(m_arrangement, &ArrangementWidget::pasteRequested, this, [this]() {
        std::vector<core::NoteGroup> placed;
        if (core::pasteNotes(m_project, m_blockClip, m_project.activeTrackIndex, m_pianoRoll->playheadTick(), placed)) {
            applyBlockEdit(placed);
        } else if (!m_blockClip.empty()) {
            statusBar()->showMessage(T("No room to paste at the playhead"), 4000);
        }
    });

    connect(m_pianoRoll, &PianoRollWidget::otherLayerPicked, this, [this](int layer, int tick, int noteNum) {
        editLayer(layer);
        for (const auto& n : m_pianoRoll->notes()) {
            if (n.startTick != tick || n.noteNum != noteNum) continue;
            m_pianoRoll->selectNotes({n.id});
            break;
        }
    });
}

void MainWindow::applyBlockEdit(const std::vector<core::NoteGroup>& blocks) {
    applyProjectToUi(); // the piano roll, the other layers and the arrangement, from the project
    m_arrangement->selectNotes(blocks);
    pushUndoSnapshot(); // one step, even when two layers changed
}

void MainWindow::syncArrangement() {
    // On a phone the screen is short: one layer alone leaves the room to the piano roll.
    const bool shown = m_settings.showArrangement && (!phoneLayout() || m_project.tracks.size() > 1);
    std::vector<ArrangementWidget::Layer> layers;
    if (shown) {
        layers.reserve(m_project.tracks.size());
        for (size_t i = 0; i < m_project.tracks.size(); ++i) {
            const auto& t = m_project.tracks[i];
            ArrangementWidget::Layer l;
            l.name = QString::fromStdString(t.name);
            l.color = QColor(QString::fromStdString(t.color));
            l.muted = t.muted;
            l.solo = t.solo;
            l.volume = t.volume;
            l.pan = t.pan;
            QStringList voice;
            l.effects = static_cast<int>(std::count_if(t.effects.begin(), t.effects.end(), [](const core::EffectSlot& e) { return !e.bypass; }));
            if (const QString folder = layerSingerFolder(static_cast<int>(i)); !folder.isEmpty()) {
                l.singer = singerName(folder);
                l.face = layerFace(static_cast<int>(i), folder, 30);
                voice << T("Singer: %1").arg(l.singer);
            }
            const std::string& phonemizer = t.phonemizer.empty() ? m_project.phonemizer : t.phonemizer;
            l.phonemizer = phonemizer.empty() ? T("Automatic") : phonemizerLabel(phonemizer);
            if (!t.phonemizer.empty()) voice << T("Phonemizer: %1").arg(phonemizerLabel(t.phonemizer));
            l.voice = voice.join(QStringLiteral(" · "));
            if (static_cast<int>(i) != m_project.activeTrackIndex) {
                l.notes.reserve(t.notes.size());
                for (const auto& n : t.notes) {
                    if (n.lyric != "R" && n.lyric != "r") l.notes.push_back({n.startTick, n.lengthTicks, n.noteNum, n.id});
                }
                std::sort(l.notes.begin(), l.notes.end(), [](const auto& a, const auto& b) { return a.start < b.start; });
            }
            layers.push_back(std::move(l));
        }
    }
    m_arrangement->setLayers(std::move(layers), m_project.activeTrackIndex);
    m_arrangement->setVisible(shown);
    m_minimap->setVisible(m_settings.showMinimap && !shown);
}

} // namespace utau::ui

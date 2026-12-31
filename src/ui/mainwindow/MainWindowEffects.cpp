// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// The effects of the layers: one chain per layer, made here in the UI thread (VST3 plugins must be),
// kept in step with the project, given to the renders, and edited in the effects window.
#include "audio/fx/Vst3Host.hpp"
#include "ui/mainwindow/MainWindow.hpp"
#include "ui/app/Translator.hpp"
#include "ui/fx/EffectsWindow.hpp"
#include "ui/fx/Vst3Catalog.hpp"

#include <QFileInfo>
#include <QStatusBar>
#include <QTimer>

#include <algorithm>
#include <map>

namespace utau::ui {

namespace {

audio::fx::Context renderContext(const core::Project& project) {
    audio::fx::Context c;
    c.sampleRate = audio::SynthEngine::kDefaultSampleRate;
    c.maxBlock = 512;
    c.tempo = project.tempo;
    c.offline = false;
    return c;
}

bool shapesMatch(const std::shared_ptr<audio::fx::EffectChain>& chain, const std::vector<core::EffectSlot>& effects) {
    return chain && chain->sameShape(effects);
}

} // namespace

namespace {
/// One chain to keep: a layer's or an instrumental's.
struct Wanted {
    int key;
    int target; ///< As openEffects takes it
    std::string name;
    const std::vector<core::EffectSlot>& effects;
};

std::vector<Wanted> wantedChains(const core::Project& project, int backingTarget) {
    std::vector<Wanted> out;
    for (size_t i = 0; i < project.tracks.size(); ++i) {
        const core::Track& t = project.tracks[i];
        out.push_back({t.id, static_cast<int>(i), t.name, t.effects});
    }
    for (size_t i = 0; i < project.backings.size(); ++i) {
        const core::BackingTrack& b = project.backings[i];
        const int n = static_cast<int>(i);
        out.push_back({-1 - n, backingTarget + n, QFileInfo(QString::fromStdString(b.path)).fileName().toStdString(), b.effects});
    }
    return out;
}
} // namespace

std::vector<core::EffectSlot>* MainWindow::effectsOf(int target) {
    if (target >= kBackingFx) {
        const auto i = static_cast<size_t>(target - kBackingFx);
        return i < m_project.backings.size() ? &m_project.backings[i].effects : nullptr;
    }
    return target >= 0 && static_cast<size_t>(target) < m_project.tracks.size()
        ? &m_project.tracks[static_cast<size_t>(target)].effects : nullptr;
}

std::shared_ptr<audio::fx::EffectChain> MainWindow::backingChain(int index) const {
    const auto it = m_trackFx.find(-1 - index);
    return it == m_trackFx.end() || !it->second.chain || it->second.chain->empty() ? nullptr : it->second.chain;
}

bool MainWindow::effectsNeedRebuild() const {
    size_t made = 0;
    for (const Wanted& w : wantedChains(m_project, kBackingFx)) {
        const auto it = m_trackFx.find(w.key);
        if (w.effects.empty()) {
            if (it != m_trackFx.end()) return true;
            continue;
        }
        ++made;
        if (it == m_trackFx.end() || !shapesMatch(it->second.chain, w.effects)) return true;
    }
    return made != m_trackFx.size(); // a chain whose layer or instrumental is gone
}

void MainWindow::syncTrackEffects(bool renderStopped) {
    const audio::fx::Context context = renderContext(m_project);
    std::set<int> alive;
    bool rebuiltShown = false;
    for (const Wanted& track : wantedChains(m_project, kBackingFx)) {
        if (track.effects.empty()) continue;
        alive.insert(track.key);
        TrackFx& rec = m_trackFx[track.key];
        if (shapesMatch(rec.chain, track.effects)) {
            // Same effects, same order: only values. Built-in values and bypass go through the chain's
            // queue; a VST3 whose saved state differs from what it holds (undo, a loaded project) gets
            // it loaded, which needs the render stopped.
            rec.chain->update(track.effects);
            for (size_t i = 0; i < track.effects.size(); ++i) {
                if (rec.states.size() <= i) rec.states.resize(i + 1);
                if (!audio::vst3::isVst3Kind(track.effects[i].kind) || track.effects[i].state == rec.states[i] || !renderStopped) continue;
                if (auto* plugin = dynamic_cast<audio::vst3::Plugin*>(rec.chain->effect(i))) {
                    if (!track.effects[i].state.empty()) plugin->loadState(track.effects[i].state);
                    rec.states[i] = track.effects[i].state;
                }
            }
            continue;
        }
        if (!renderStopped) continue; // made at the next play, when no render holds the chain
        // Another set of effects: a new chain, reusing the plugins already loaded (a VST3 takes a
        // while to start, and its window and state stay as they were).
        if (m_effectsWindow && m_effectsWindow->trackIndex() == track.target) {
            m_effectsWindow->closePluginWindows();
            rebuiltShown = true;
        }
        struct Reusable {
            std::string kind, state;
            std::unique_ptr<audio::fx::Effect> effect;
        };
        std::vector<Reusable> pool;
        if (rec.chain) {
            std::lock_guard lock(rec.chain->renderMutex());
            auto old = rec.chain->release();
            for (size_t i = 0; i < old.size(); ++i) {
                if (audio::vst3::isVst3Kind(old[i].kind) && old[i].effect) {
                    pool.push_back({old[i].kind, i < rec.states.size() ? rec.states[i] : std::string(), std::move(old[i].effect)});
                }
            }
        }
        std::vector<QString> errors(track.effects.size());
        std::vector<std::string> states(track.effects.size());
        rec.chain = audio::fx::EffectChain::build(
            track.effects, context, [&](const core::EffectSlot& slot, const audio::fx::Context& c) -> std::unique_ptr<audio::fx::Effect> {
                // Called for the slots that are not built in, with the slot itself from track.effects.
                const auto me = static_cast<size_t>(&slot - track.effects.data());
                states[me] = slot.state;
                for (auto& r : pool) {
                    if (r.effect && r.kind == slot.kind) {
                        auto* plugin = dynamic_cast<audio::vst3::Plugin*>(r.effect.get());
                        if (plugin && slot.state != r.state && !slot.state.empty()) plugin->loadState(slot.state);
                        return std::move(r.effect);
                    }
                }
                if (!audio::vst3::isVst3Kind(slot.kind)) {
                    errors[me] = T("Unknown effect.");
                    return nullptr;
                }
                std::string error;
                auto plugin = audio::vst3::Plugin::load(slot.kind, c, slot.state, &error);
                if (!plugin) errors[me] = QString::fromStdString(error);
                return plugin;
            });
        rec.states = std::move(states);
        rec.errors = std::move(errors);
        for (size_t i = 0; i < rec.errors.size(); ++i) {
            if (!rec.errors[i].isEmpty()) {
                statusBar()->showMessage(T("Effect \"%1\" on %2 could not be loaded: %3")
                                             .arg(QString::fromStdString(track.effects[i].name), QString::fromStdString(track.name), rec.errors[i]),
                                         8000);
            }
        }
    }
    if (renderStopped) {
        for (auto it = m_trackFx.begin(); it != m_trackFx.end();) {
            if (!alive.count(it->first)) {
                if (m_effectsWindow) m_effectsWindow->closePluginWindows();
                it = m_trackFx.erase(it);
            } else {
                ++it;
            }
        }
    }
    if (rebuiltShown) refreshEffectsWindow();
}

audio::fx::EffectsForTrack MainWindow::effectsForRender() const {
    // A copy of the chains as they are now: the render thread never reads m_trackFx.
    std::map<int, std::shared_ptr<audio::fx::EffectChain>> chains;
    for (const auto& [id, rec] : m_trackFx) {
        if (rec.chain && !rec.chain->empty()) chains[id] = rec.chain;
    }
    if (chains.empty()) return {};
    return [chains](const core::Track& track) -> std::shared_ptr<audio::fx::EffectChain> {
        const auto it = chains.find(track.id);
        return it == chains.end() ? nullptr : it->second;
    };
}

void MainWindow::openEffects(int target) {
    if (!effectsOf(target)) return;
    auto& catalog = Vst3Catalog::instance();
    catalog.setFolders(m_settings.vst3Folders, m_settings.vst3SystemFolders);
    if (!m_effectsWindow) {
        m_effectsWindow = new fx::EffectsWindow(this);
        m_fxStateTimer = new QTimer(this);
        m_fxStateTimer->setSingleShot(true);
        m_fxStateTimer->setInterval(250);
        connect(m_fxStateTimer, &QTimer::timeout, this, &MainWindow::saveEditedPluginStates);

        connect(m_effectsWindow, &fx::EffectsWindow::slotsChanged, this,
                [this](int t, const std::vector<core::EffectSlot>& effects, bool structural) {
                    if (!effectsOf(t)) return;
                    const bool wasPlaying = m_playing;
                    if (structural && wasPlaying) onPause();
                    *effectsOf(t) = effects;
                    syncTrackEffects(!m_playing);
                    pushBackingToPlayer(); // its chain may be another
                    pushUndoSnapshot();
                    refreshEffectsWindow();
                    refreshLayersList();
                    if (structural && wasPlaying) onPlayToggle();
                });
        connect(m_effectsWindow, &fx::EffectsWindow::paramChanged, this, [this](int t, int slot, const QString& id, double v) {
            auto* effects = effectsOf(t);
            if (!effects || slot < 0 || static_cast<size_t>(slot) >= effects->size()) return;
            (*effects)[static_cast<size_t>(slot)].setParam(id.toStdString(), v);
            if (const auto it = m_trackFx.find(fxKey(t)); it != m_trackFx.end() && it->second.chain) {
                it->second.chain->queueParam(static_cast<size_t>(slot), id.toStdString(), v);
            }
            setDirty(true);
        });
        connect(m_effectsWindow, &fx::EffectsWindow::editFinished, this, [this](int) { pushUndoSnapshot(); });
        connect(m_effectsWindow, &fx::EffectsWindow::pluginEdited, this, [this](int t, int slot) {
            m_fxEditedPlugins.insert({t, slot});
            m_fxStateTimer->start();
        });
        connect(m_effectsWindow, &fx::EffectsWindow::foldersRequested, this, [this]() { openSettingsAt(QStringLiteral("Paths")); });
        catalog.refresh(false); // new and updated plugins, in the background
    }
    if (m_playing && effectsNeedRebuild()) {
        onPause();
        syncTrackEffects(true);
        onPlayToggle();
    } else {
        syncTrackEffects(!m_playing);
    }
    m_effectsTrack = target;
    pushBackingToPlayer();
    refreshEffectsWindow();
    m_effectsWindow->show();
    m_effectsWindow->raise();
    m_effectsWindow->activateWindow();
}

namespace {
bool heard(const core::Project& project, const core::Track& track) {
    return !track.muted && (track.solo || std::none_of(project.tracks.begin(), project.tracks.end(), [](const core::Track& t) { return t.solo; }));
}
} // namespace

void MainWindow::startLayerMix() {
    m_mixLayers.clear();
    m_mixLeftOut.clear();
    std::vector<audio::AudioPlayer::LayerSource> sources;
    for (const core::Track* track : audio::SynthEngine::audibleTracks(m_project)) {
        const auto it = m_trackFx.find(track->id);
        sources.push_back({it == m_trackFx.end() ? nullptr : it->second.chain, audio::fx::sideGains(*track)});
        m_mixLayers.push_back(track->id);
    }
    for (const core::Track& track : m_project.tracks) {
        if (!heard(m_project, track)) m_mixLeftOut.insert(track.id);
    }
    m_player.setStreamLayers(std::move(sources));
}

void MainWindow::updateLayerMix() {
    for (size_t i = 0; i < m_mixLayers.size(); ++i) {
        const auto track = std::find_if(m_project.tracks.begin(), m_project.tracks.end(), [&](const core::Track& t) { return t.id == m_mixLayers[i]; });
        const bool on = track != m_project.tracks.end() && heard(m_project, *track);
        m_player.setLayerGains(i, on ? audio::fx::sideGains(*track) : audio::fx::SideGains{0.0f, 0.0f});
    }
    // One that was muted when the song started was not sung: it is played again from here, with it.
    const bool missing = std::any_of(m_project.tracks.begin(), m_project.tracks.end(), [&](const core::Track& t) {
        return m_mixLeftOut.count(t.id) > 0 && !t.notes.empty() && heard(m_project, t);
    });
    if (!missing) return;
    if (!m_mixRestartTimer) {
        m_mixRestartTimer = new QTimer(this);
        m_mixRestartTimer->setSingleShot(true);
        m_mixRestartTimer->setInterval(120);
        connect(m_mixRestartTimer, &QTimer::timeout, this, [this]() {
            if (!m_playing) return;
            onPause();
            onPlayToggle();
        });
    }
    if (!m_mixRestartTimer->isActive()) m_mixRestartTimer->start();
}

void MainWindow::refreshEffectsWindow() {
    if (!m_effectsWindow) return;
    int t = m_effectsWindow->isVisible() || m_effectsTrack >= 0 ? m_effectsTrack : -1;
    if (!effectsOf(t)) t = m_project.activeTrackIndex;
    if (!effectsOf(t)) return;
    m_effectsTrack = t;
    core::Track shown; // the window shows a name, a color and effects: an instrumental has them too
    if (t >= kBackingFx) {
        const core::BackingTrack& b = m_project.backings[static_cast<size_t>(t - kBackingFx)];
        shown.name = QFileInfo(QString::fromStdString(b.path)).fileName().toStdString();
        shown.effects = b.effects;
    } else {
        shown = m_project.tracks[static_cast<size_t>(t)];
    }
    std::shared_ptr<audio::fx::EffectChain> chain;
    std::vector<QString> errors;
    if (const auto it = m_trackFx.find(fxKey(t)); it != m_trackFx.end() && shapesMatch(it->second.chain, shown.effects)) {
        chain = it->second.chain;
        errors = it->second.errors;
    }
    m_effectsWindow->showTrack(t, shown, chain, errors);
}

void MainWindow::effectsFollowProject() {
    // After undo, redo or another project: the chains and the window follow.
    if (m_trackFx.empty() && !m_effectsWindow) return;
    if (m_playing && effectsNeedRebuild()) {
        onPause();
        syncTrackEffects(true);
        onPlayToggle();
    } else {
        syncTrackEffects(!m_playing);
    }
    if (m_effectsWindow && m_effectsWindow->isVisible()) refreshEffectsWindow();
}

void MainWindow::saveEditedPluginStates() {
    // A VST3's values live in the plugin: its state is copied into the project, once the editing stops.
    bool changed = false;
    for (const auto& [t, slot] : m_fxEditedPlugins) {
        auto* effects = effectsOf(t);
        if (!effects) continue;
        const auto it = m_trackFx.find(fxKey(t));
        if (it == m_trackFx.end() || !it->second.chain || static_cast<size_t>(slot) >= effects->size()) continue;
        auto* plugin = dynamic_cast<audio::vst3::Plugin*>(it->second.chain->effect(static_cast<size_t>(slot)));
        if (!plugin) continue;
        const std::string state = plugin->saveState();
        if (state == (*effects)[static_cast<size_t>(slot)].state) continue;
        (*effects)[static_cast<size_t>(slot)].state = state;
        if (it->second.states.size() > static_cast<size_t>(slot)) it->second.states[static_cast<size_t>(slot)] = state;
        changed = true;
    }
    m_fxEditedPlugins.clear();
    if (!changed) return;
    pushUndoSnapshot();
}

int MainWindow::effectCount(int trackIndex) const {
    if (trackIndex < 0 || static_cast<size_t>(trackIndex) >= m_project.tracks.size()) return 0;
    int n = 0;
    for (const auto& e : m_project.tracks[static_cast<size_t>(trackIndex)].effects) n += e.bypass ? 0 : 1;
    return n;
}

} // namespace utau::ui

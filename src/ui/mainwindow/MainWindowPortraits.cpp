// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// The singer's pictures: the toolbar icon, the standing picture behind the notes and the face of each
// layer, which portraits.yaml may change with the voice color or alias of what is sung.
#include "ui/mainwindow/MainWindow.hpp"
#include "ui/app/AppStyle.hpp"
#include "ui/app/Portraits.hpp"
#include "ui/app/Translator.hpp"
#include "ui/dialogs/PortraitMapDialog.hpp"
#include "ui/pianoroll/PianoRollWidget.hpp"

#include <QActionGroup>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QStatusBar>
#include <QVariantAnimation>

#include <filesystem>
#include <map>

namespace utau::ui {

namespace {

QString inBank(const core::Voicebank& vb, const std::string& relative) {
    if (relative.empty()) return {};
    return QString::fromStdString((std::filesystem::path(vb.rootDir) / relative).string());
}

bool isRest(const core::Note& n) { return n.lyric == "R" || n.lyric == "r"; }

/// The rule of portraits.yaml for a note. `alias` is what it is sung with, when known.
int ruleFor(const core::Voicebank& vb, const audio::VoicebankCache& cache, const core::Note& note,
            const std::string& prevLyric, std::string alias, const std::string& wavFile) {
    std::vector<std::string> forms;
    if (vb.portraits.usesAliases()) {
        if (alias.empty()) {
            const core::OtoEntry* entry = cache.findOto(note.lyric, note.noteNum, prevLyric, note.voiceColor);
            alias = entry ? entry->alias : note.lyric;
        }
        forms.push_back(alias);
        // The folder prefix of multi-pitch banks ("F4_か" in F4/).
        const std::string folder = wavFile.substr(0, wavFile.find('/') == std::string::npos ? 0 : wavFile.find('/')) + '_';
        if (folder.size() > 1 && alias.starts_with(folder)) forms.push_back(alias.substr(folder.size()));
        // Without what the pitch map adds, so a language suffix before the pitch one is still found.
        const auto& map = cache.prefixMap(note.voiceColor).entries();
        if (const auto it = map.find(note.noteNum); it != map.end()) {
            for (std::string form : std::vector<std::string>(forms)) {
                if (!it->second.prefix.empty() && form.starts_with(it->second.prefix)) form.erase(0, it->second.prefix.size());
                if (!it->second.suffix.empty() && form.ends_with(it->second.suffix)) form.resize(form.size() - it->second.suffix.size());
                forms.push_back(std::move(form));
            }
        }
    }
    return vb.portraits.match(note.voiceColor, forms);
}

} // namespace

QPixmap MainWindow::singerPicture(const QString& path, bool cut) {
    if (path.isEmpty()) return {};
    const QString key = path + (cut ? QStringLiteral("|cut") : QString());
    auto it = m_lookPictures.find(key);
    if (it == m_lookPictures.end()) {
        QImage image(path);
        if (cut) image = cutBackground(image);
        it = m_lookPictures.insert(key, QPixmap::fromImage(image));
    }
    return it.value();
}

const core::Note* MainWindow::portraitNote() const {
    if (!m_playing) return m_pianoRoll->findNoteById(m_pianoRoll->selectedNoteId());
    const int tick = m_pianoRoll->playheadTick();
    for (const core::Note& n : m_pianoRoll->notes()) {
        if (!isRest(n) && tick >= n.startTick && tick < n.startTick + n.lengthTicks) return &n;
    }
    return nullptr;
}

void MainWindow::updateSingerLook() {
    if (!m_pianoRoll) return;
    const core::Track& track = m_project.activeTrack();
    const core::Voicebank& vb = voicebankForTrack(track);
    const bool follows = m_settings.portraitFollowsColor && !vb.portraits.empty();

    core::PortraitLook look;
    if (follows) {
        const core::Note* note = portraitNote();
        if (!note && m_playing && !m_lookKey.isEmpty()) return; // between two notes: the last one stays
        int rule = -1;
        if (note) {
            std::string prev;
            for (const core::Note& n : m_pianoRoll->notes()) {
                if (n.startTick < note->startTick) prev = n.lyric;
            }
            const auto sung = m_sungAliases.find(note->id);
            const bool known = sung != m_sungAliases.end();
            rule = ruleFor(vb, cacheForTrack(track), *note, prev, known ? sung->second.first : std::string(),
                           known ? sung->second.second : std::string());
        }
        look = vb.portraits.lookOf(rule);
    }

    const QString iconPath = inBank(vb, look.icon.empty() ? vb.imagePath : look.icon);
    const QString standingPath = inBank(vb, look.portrait.empty() ? vb.portraitPath : look.portrait);
    const bool cut = !look.portrait.empty() && vb.portraits.transparentBackground;
    const QString key = QStringList{iconPath, standingPath, cut ? "cut" : "", m_settings.showPortrait ? "show" : "",
                                    QString::number(m_settings.portraitOpacity)}.join(QLatin1Char('|'));
    if (key == m_lookKey) return;
    m_lookKey = key;

    if (iconPath != m_iconPath || m_iconShown.isNull()) {
        m_iconPath = iconPath;
        QPixmap icon = singerPicture(iconPath, false);
        if (icon.isNull()) icon = singerPicture(inBank(vb, vb.imagePath), false);
        showSingerIcon(icon.isNull() ? defaultSingerIcon(devicePixelRatioF())
                                     : icon.scaled(56 * 2, 56 * 2, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation));
    }

    // The standing picture, else the bank's picture, more faintly.
    QPixmap portrait;
    double opacity = 0.0;
    if (m_settings.showPortrait) {
        portrait = singerPicture(standingPath, cut);
        opacity = vb.portraitOpacity;
        if (portrait.isNull()) {
            portrait = singerPicture(inBank(vb, vb.imagePath), false);
            opacity = 0.3;
        }
        if (m_settings.portraitOpacity >= 0) opacity = m_settings.portraitOpacity / 100.0;
    }
    m_pianoRoll->setPortraitTransition(static_cast<PianoRollWidget::PortraitTransition>(m_settings.portraitTransition));
    m_pianoRoll->setPortrait(portrait, opacity);
}

void MainWindow::showSingerIcon(const QPixmap& icon) {
    if (!m_vbIconLabel) return;
    const QPixmap old = m_iconShown;
    m_iconShown = icon;
    if (m_iconAnimation) m_iconAnimation->stop();
    // The other effects look odd this small: the icon always fades.
    if (m_settings.portraitTransition == 0 || old.isNull() || !isVisible()) {
        m_vbIconLabel->setPixmap(icon);
        return;
    }
    if (!m_iconAnimation) {
        m_iconAnimation = new QVariantAnimation(this);
        m_iconAnimation->setStartValue(0.0);
        m_iconAnimation->setEndValue(1.0);
        m_iconAnimation->setDuration(260);
    }
    m_iconAnimation->disconnect(this);
    connect(m_iconAnimation, &QVariantAnimation::valueChanged, this, [this, old, icon](const QVariant& v) {
        QPixmap mixed(icon.size());
        mixed.fill(Qt::transparent);
        QPainter p(&mixed);
        p.drawPixmap(mixed.rect(), old); // whole underneath, so the face never turns see-through
        p.setOpacity(v.toDouble());
        p.drawPixmap(0, 0, icon);
        p.end();
        m_vbIconLabel->setPixmap(mixed);
    });
    m_iconAnimation->start();
}

QString MainWindow::layerIconPath(int index) {
    if (index < 0 || static_cast<size_t>(index) >= m_project.tracks.size()) return {};
    const core::Track& track = m_project.tracks[static_cast<size_t>(index)];
    const core::Voicebank& vb = voicebankForTrack(track);
    // A layer whose singer is not loaded yet shows that singer's own face.
    if (!m_settings.portraitFollowsColor || vb.portraits.empty() || (!track.voiceDir.empty() && &vb == &m_voicebank)) return {};
    const auto& notes = index == m_project.activeTrackIndex && m_pianoRoll ? m_pianoRoll->notes() : track.notes;
    const audio::VoicebankCache& cache = cacheForTrack(track);
    std::map<int, int> used; // rule -> notes
    std::string prev;
    for (const core::Note& n : notes) {
        if (!isRest(n)) ++used[ruleFor(vb, cache, n, prev, {}, {})];
        prev = n.lyric;
    }
    int best = -1, most = 0;
    for (const auto& [rule, count] : used) {
        if (count > most) { best = rule; most = count; }
    }
    return inBank(vb, vb.portraits.lookOf(best).icon);
}

QPixmap MainWindow::layerFace(int index, const QString& folder, int size) {
    const QPixmap face = bankPicture(layerIconPath(index), size, devicePixelRatioF());
    return face.isNull() ? singerIcon(folder).pixmap(QSize(size, size), devicePixelRatioF()) : face;
}

void MainWindow::addPortraitChoices(QMenu* menu) {
    menu->addSeparator();
    auto* follow = menu->addAction(T("Change with the Voice Color"));
    follow->setCheckable(true);
    follow->setChecked(m_settings.portraitFollowsColor);
    connect(follow, &QAction::toggled, this, [this](bool on) {
        m_settings.portraitFollowsColor = on;
        m_settings.save();
        syncSingerDisplay();
        refreshLayersList();
    });
    QMenu* transitions = menu->addMenu(T("Transition"));
    auto* group = new QActionGroup(transitions);
    const std::pair<int, QString> choices[] = {
        {1, T("Smooth Fade")}, {2, T("Slide from the Right")}, {3, T("Soft Zoom")}, {4, T("Curtain")}, {0, T("No transition")}};
    for (const auto& [id, label] : choices) {
        auto* act = transitions->addAction(label);
        act->setCheckable(true);
        act->setChecked(m_settings.portraitTransition == id);
        group->addAction(act);
        connect(act, &QAction::triggered, this, [this, id]() {
            m_settings.portraitTransition = id;
            m_settings.save();
            m_pianoRoll->setPortraitTransition(static_cast<PianoRollWidget::PortraitTransition>(id));
        });
    }
    menu->addAction(T("Pictures by Voice Color..."), this, &MainWindow::openPortraitMapDialog);
}

void MainWindow::openPortraitMapDialog() {
    const core::Track& track = m_project.activeTrack();
    core::Voicebank* vb = &m_voicebank;
    if (!track.voiceDir.empty()) {
        if (const auto it = m_layerVoices.find(track.voiceDir); it != m_layerVoices.end()) vb = &it->second->voicebank;
    }
    if (vb->rootDir.empty()) {
        QMessageBox::information(this, T("Pictures by Voice Color"), T("Load a voicebank first."));
        return;
    }
    if (!showPortraitMapDialog(this, *vb, cacheForTrack(track).voiceColors())) return;
    m_lookPictures.clear();
    m_iconPath.clear();
    m_iconShown = QPixmap();
    syncSingerDisplay();
    refreshLayersList();
    statusBar()->showMessage(T("portraits.yaml saved."));
}

} // namespace utau::ui

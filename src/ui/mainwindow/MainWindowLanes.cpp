// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// MainWindow: the parameter lanes shown in each mode, and the bar that adds them.
#include "ui/mainwindow/MainWindow.hpp"
#include "ui/app/AppStyle.hpp"
#include "ui/pianoroll/PianoRollWidget.hpp"
#include "ui/widgets/ToolBarControls.hpp"
#include "ui/app/Translator.hpp"

#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QTabWidget>

#include <algorithm>
#include <span>

namespace utau::ui {

namespace {

/// `absent` is the value the engine uses for a note without the flag.
struct FlagLane { const char* title; const char* key; int minV; int maxV; int absent = 0; };


// Also listed for TD-PSOLA and external resamplers, as they always were.
constexpr FlagLane kTainahLanes[] = {
    {"Volume Leveling (P: 0..100)",   "P",     0, 100, 86},
    {"Gender (g: -100..100)",         "g",  -100, 100},
    {"Breathiness (B: 0..100)",       "B",     0, 100},
    {"Tension (T: -100..100)",        "T",  -100, 100},
    {"Airiness (A: 0..100)",          "A",     0, 100},
    {"Warmth (W: -100..100)",         "W",  -100, 100},
    {"Formant Shift (F: -100..100)",  "F",  -100, 100},
    {"Consonant Adj (C: -100..100)",  "C",  -100, 100},
    {"Attack Edge (E: -100..100)",    "E",  -100, 100},
    {"Nasality (N: 0..100)",          "N",     0, 100},
    {"Singers Formant (S: -100..100)","S",  -100, 100},
    {"Rhotic / R (R: 0..100)",        "R",     0, 100},
    {"Vowel Open F1 (V: -100..100)",  "V",  -100, 100},
    {"Vowel Front F2 (D: -100..100)", "D",  -100, 100},
    {"De-Esser (s: 0..100)",          "s",     0, 100},
    {"Growl (G: 0..100)",             "G",     0, 100},
    {"Saturation (U: -100..100)",     "U",  -100, 100},
    {"Humanize (J: 0..100)",          "J",     0, 100},
    {"Adaptive Larynx (K: -100..100)","K",  -100, 100},
    {"Pitch Offset (t: -100..100)",   "t",  -100, 100},
    {"High Cut (Q: 0..99)",           "Q",     0,  99},
    {"Vib Mod Blend (M: 0..100)",     "M",     0, 100},
};

constexpr FlagLane kW4uLanes[] = {
    {"Gender (g: -100..100)",         "g",  -100, 100},
    {"Pitch Offset (t: -100..100)",   "t",  -100, 100},
    {"Peak Compressor (P: 0..100)",   "P",     0, 100, 86},
};

constexpr FlagLane kMacresLanes[] = {
    {"Gender (g: -100..100)",         "g",  -100, 100},
    {"Breathiness (B: 0..100)",       "B",     0, 100},
    {"Voice Strength (O: -100..100)", "O",  -100, 100},
    {"Consonant Boost (b: 0..100)",   "b",     0, 100},
    {"Pitch Volume (A: 0..100)",      "A",     0, 100},
    {"Pitch Offset (t: -100..100)",   "t",  -100, 100},
};

constexpr FlagLane kHifisamplerLanes[] = {
    {"Gender (g: -100..100)",            "g",  -100, 100},
    {"Breathiness (Hb: 0..500)",         "Hb",    0, 500, 100},
    {"Voicing (Hv: 0..150)",             "Hv",    0, 150, 100},
    {"Tension (Ht: -100..100)",          "Ht", -100, 100},
    {"Openness (Ho: -100..100)",         "Ho", -100, 100},
    {"Singers Formant (Hr: -100..100)",  "Hr", -100, 100},
    {"Growl (HG: 0..100)",               "HG",    0, 100},
    {"Volume Leveling (P: 0..100)",      "P",     0, 100, 100},
    {"Pitch Volume (A: -100..100)",      "A",  -100, 100},
    {"Pitch Offset (t: -120..120)",      "t",  -120, 120},
};

/// The bar under the lanes.
class LaneBar : public QWidget {
public:
    using QWidget::QWidget;

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.fillRect(rect(), look().panel);
        p.fillRect(0, 0, width(), 1, look().edge);
    }
};

QString number(int v) { return v < 0 ? QStringLiteral("−%1").arg(-v) : QString::number(v); }

const QStringList kDefaultFavorites = {"phonemes", "crossfade", "envelope", "FLAG:g", "FLAG:B", "FLAG:G", "FLAG:N"};
const QStringList kDefaultLanes[] = {{"intensity"}, {"pitchbend", "modulation"}, {"phonemes", "crossfade", "FLAG:T"},
                                     {"FLAG:g", "FLAG:B", "FLAG:T", "FLAG:F"}};

} // namespace

std::vector<PianoRollWidget::Lane> MainWindow::laneCatalog() const {
    using Mode = PianoRollWidget::ParamMode;
    const auto lane = [](const char* tag, const QString& label, const QString& range, Mode mode) {
        PianoRollWidget::Lane l;
        l.tag = tag;
        l.label = label;
        l.range = range;
        l.mode = mode;
        return l;
    };
    const QString stretch = QStringLiteral("%1–%2%").arg(core::kMinPhonemeStretch).arg(core::kMaxPhonemeStretch);
    std::vector<PianoRollWidget::Lane> out = {
        lane("phonemes", T("Phonemes"), stretch, Mode::Phonemes),
        lane("crossfade", T("Crossfade"), QStringLiteral("ms"), Mode::Crossfade),
        lane("envelope", T("Envelope"), T("volume · p1–p5"), Mode::Envelope),
        lane("intensity", T("Intensity"), QStringLiteral("0…200"), Mode::Intensity),
        lane("velocity", T("Velocity"), QStringLiteral("0…200"), Mode::Velocity),
        lane("modulation", T("Modulation"), QStringLiteral("0…200"), Mode::Modulation),
        lane("pitchbend", T("PitchBend"), QStringLiteral("±300 ct"), Mode::PitchBend)};
    const std::span<const FlagLane> flags = m_settings.resamplerMode == 3 ? std::span<const FlagLane>(kW4uLanes)
        : m_settings.resamplerMode == 4                                   ? std::span<const FlagLane>(kMacresLanes)
        : m_hifisampler                                                   ? std::span<const FlagLane>(kHifisamplerLanes)
                                                                          : std::span<const FlagLane>(kTainahLanes);
    static const QRegularExpression rangeText(QStringLiteral(": [^)]*\\)"));
    for (const FlagLane& f : flags) {
        auto l = lane("", T(f.title).replace(rangeText, QStringLiteral(")")), number(f.minV) + QStringLiteral("…") + number(f.maxV), Mode::Flag);
        l.tag = QStringLiteral("FLAG:%1").arg(QLatin1String(f.key));
        l.flagKey = f.key;
        l.flagMin = f.minV;
        l.flagMax = f.maxV;
        l.flagAbsent = f.absent;
        out.push_back(std::move(l));
    }
    return out;
}

void MainWindow::loadLanes() {
    QSettings qs("utau-rt", "utau-rt");
    m_favoriteLanes = qs.value("lanes/favorites", kDefaultFavorites).toStringList();
    for (size_t i = 0; i < m_modeLanes.size(); ++i) {
        m_modeLanes[i] = qs.value(QStringLiteral("lanes/mode%1").arg(i), kDefaultLanes[i]).toStringList();
    }
    for (const QString& entry : qs.value("lanes/heights").toStringList()) {
        m_laneHeights[entry.section('=', 0, 0)] = entry.section('=', 1).toInt();
    }
    m_editMode = std::clamp(qs.value("view/mode", 2).toInt(), 0, 2);
}

void MainWindow::saveLanes() const {
    QSettings qs("utau-rt", "utau-rt");
    qs.setValue("lanes/favorites", m_favoriteLanes);
    for (size_t i = 0; i < m_modeLanes.size(); ++i) qs.setValue(QStringLiteral("lanes/mode%1").arg(i), m_modeLanes[i]);
    QStringList heights;
    for (auto it = m_laneHeights.cbegin(); it != m_laneHeights.cend(); ++it) heights << QStringLiteral("%1=%2").arg(it.key()).arg(it.value());
    qs.setValue("lanes/heights", heights);
    qs.setValue("view/mode", m_editMode);
    qs.sync(); // written now, not when the object goes away: favorites must survive closing the app
}

void MainWindow::showLanes() {
    if (!m_pianoRoll || !m_laneBar) return;
    const auto catalog = laneCatalog();
    const QStringList& shown = m_modeLanes[static_cast<size_t>(m_editMode)];
    std::vector<PianoRollWidget::Lane> lanes;
    for (const QString& tag : shown) {
        // A flag that this resampler does not have stays in the list, for when it is back.
        const auto it = std::find_if(catalog.begin(), catalog.end(), [&](const auto& l) { return l.tag == tag; });
        if (it == catalog.end()) continue;
        lanes.push_back(*it);
        lanes.back().favorite = m_favoriteLanes.contains(tag);
        lanes.back().height = m_laneHeights.value(tag, PianoRollWidget::kDefaultLaneHeight);
    }
    const bool needsPhonemes = !m_pianoRoll->hasLane(PianoRollWidget::ParamMode::Phonemes);
    m_pianoRoll->setLanes(std::move(lanes));
    m_pianoRoll->setShowPitchPoints(m_editMode != 2);
    m_pianoRoll->setPitchScreen(m_editMode == 1);
    if (needsPhonemes && m_pianoRoll->hasLane(PianoRollWidget::ParamMode::Phonemes)) refreshCrossfades();

    // The chips: deleteLater, because one of them may be what called this.
    for (QWidget* chip : m_laneChips) {
        chip->hide();
        chip->deleteLater();
    }
    m_laneChips.clear();
    auto* row = static_cast<QHBoxLayout*>(m_laneBar->layout());
    for (const auto& l : catalog) {
        if (!m_favoriteLanes.contains(l.tag)) continue;
        auto* chip = new QPushButton(l.label, m_laneBar);
        chip->setObjectName("toggle");
        chip->setFocusPolicy(Qt::NoFocus);
        chip->setCheckable(true);
        chip->setChecked(shown.contains(l.tag));
        chip->setFixedSize(std::max(76, QFontMetrics(uiFont(12, true)).horizontalAdvance(l.label) + 22), 26);
        connect(chip, &QPushButton::clicked, this, [this, tag = l.tag]() { toggleLane(tag); });
        row->insertWidget(row->count() - 1, chip);
        m_laneChips.push_back(chip);
    }
}

void MainWindow::toggleLane(const QString& tag) {
    QStringList& shown = m_modeLanes[static_cast<size_t>(m_editMode)];
    if (!shown.removeOne(tag)) shown << tag;
    saveLanes();
    showLanes();
}

void MainWindow::setEditMode(int mode) {
    // Voice shows the flags of the resampler; the voicebank editor stays in the Bank tab of the side panel.
    m_tabs->setCurrentIndex(0);
    if (m_editMode != mode) {
        m_editMode = mode;
        saveLanes();
        showLanes();
        showJunctions(); // marked only in Transitions
        updateModeBars();
    }
    if (mode == 2) m_sidePanel->setCurrent(m_junctionPage);
}

QWidget* MainWindow::buildLaneBar(QWidget* parent) {
    m_laneBar = new LaneBar(parent);
    m_laneBar->setFixedHeight(48);
    auto* row = new QHBoxLayout(m_laneBar);
    row->setContentsMargins(10, 1, 10, 0);
    row->setSpacing(6);
    auto* add = new QPushButton(T("+ Add lane"), m_laneBar);
    add->setObjectName("tool");
    add->setFocusPolicy(Qt::NoFocus);
    add->setFixedSize(124, 26);
    auto* menu = new QMenu(add);
    connect(menu, &QMenu::aboutToShow, this, [this, menu]() {
        menu->clear();
        bool flags = false;
        for (const auto& l : laneCatalog()) {
            if (!flags && l.mode == PianoRollWidget::ParamMode::Flag) {
                menu->addSeparator();
                flags = true;
            }
            auto* act = menu->addAction(QString(l.label).replace('&', "&&"), this, [this, tag = l.tag]() { toggleLane(tag); });
            act->setCheckable(true);
            act->setChecked(m_modeLanes[static_cast<size_t>(m_editMode)].contains(l.tag));
        }
    });
    add->setMenu(menu);
    row->addWidget(add);
    row->addSpacing(10);
    auto* favorites = new QLabel(T("Favorites"), m_laneBar);
    favorites->setObjectName("dim");
    favorites->setFixedWidth(std::max(60, favorites->sizeHint().width()));
    row->addWidget(favorites);
    row->addStretch(1);

    connect(m_pianoRoll, &PianoRollWidget::laneClosed, this, &MainWindow::toggleLane);
    connect(m_pianoRoll, &PianoRollWidget::laneFavoriteClicked, this, [this](const QString& tag) {
        if (!m_favoriteLanes.removeOne(tag)) m_favoriteLanes << tag;
        saveLanes();
        showLanes();
    });
    connect(m_pianoRoll, &PianoRollWidget::laneResized, this, [this]() {
        for (const auto& l : m_pianoRoll->lanes()) m_laneHeights[l.tag] = l.height;
        saveLanes();
    });
    return m_laneBar;
}

} // namespace utau::ui

// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// MainWindow: the parameter lanes shown in each mode, and the bar that adds them.
#include "ui/mainwindow/MainWindow.hpp"
#include "ui/app/AppStyle.hpp"
#include "ui/pianoroll/PianoRollWidget.hpp"
#include "ui/widgets/ToolBarControls.hpp"
#include "ui/app/Translator.hpp"
#include "ui/widgets/PhoneMenu.hpp"
#include "core/formats/PrefixMap.hpp"

#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QStatusBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QTabWidget>

#include <algorithm>
#include <iterator>
#include <set>
#include <span>
#include <functional>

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

const QStringList kDefaultFavorites = {"phonemes", "crossfade", "envelope", "vibrato", "FLAG:g", "FLAG:B", "FLAG:G", "FLAG:N"};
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
        lane("phonemes-vc", T("Phonemes (VC)"), stretch, Mode::PhonemesVc),
        lane("crossfade", T("Crossfade"), QStringLiteral("ms"), Mode::Crossfade),
        lane("envelope", T("Envelope"), T("volume · p1–p5"), Mode::Envelope),
        lane("intensity", T("Intensity"), QStringLiteral("0…200"), Mode::Intensity),
        lane("velocity", T("Velocity"), QStringLiteral("0…200"), Mode::Velocity),
        lane("modulation", T("Modulation"), QStringLiteral("0…200"), Mode::Modulation),
        lane("pitchbend", T("PitchBend"), QStringLiteral("±300 ct"), Mode::PitchBend),
        lane("vibrato", T("Vibrato"), QStringLiteral("0…100 ct"), Mode::Vibrato),
        lane("voice", T("Voice"), T("color · tone"), Mode::Voice)};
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

namespace {
/// The tones of a prefix map: each run of pitches with the same prefix and suffix, named by them.
struct Tone {
    QString name;
    int low = 0, high = 0;
};
std::vector<Tone> tonesOf(const core::PrefixMap& map) {
    std::vector<Tone> out;
    std::string last;
    for (int midi = 0; midi <= 127; ++midi) {
        const auto it = map.entries().find(midi);
        const std::string text = it == map.entries().end() ? std::string() : it->second.prefix + "\x1f" + it->second.suffix;
        const bool empty = it == map.entries().end() || (it->second.prefix.empty() && it->second.suffix.empty());
        if (!empty && !out.empty() && text == last && out.back().high == midi - 1) {
            out.back().high = midi;
            continue;
        }
        last = text;
        if (empty) continue;
        const QString prefix = QString::fromStdString(it->second.prefix), suffix = QString::fromStdString(it->second.suffix);
        out.push_back({prefix.isEmpty() ? suffix : suffix.isEmpty() ? prefix + QStringLiteral("…") : prefix + QStringLiteral("…") + suffix,
                       midi, midi});
    }
    return out;
}
} // namespace

QString MainWindow::toneLabel(const core::Note& note) {
    if (note.toneNote < 0) return {};
    for (const Tone& t : tonesOf(activeCache().prefixMap(note.voiceColor))) {
        if (note.toneNote >= t.low && note.toneNote <= t.high) return t.name;
    }
    return QString::fromStdString(core::PrefixMap::midiToNoteName(note.toneNote));
}

void MainWindow::showVoiceMenu(int noteId, const QPoint& pos) {
    const core::Note* note = m_pianoRoll->findNoteById(noteId);
    if (!note) return;
    // For the selection when the note is in it, else for the note alone.
    std::set<int> targets{noteId};
    if (m_pianoRoll->selectedNoteIds().count(noteId)) targets.insert(m_pianoRoll->selectedNoteIds().begin(), m_pianoRoll->selectedNoteIds().end());
    const auto apply = [this, targets](const std::function<void(core::Note&)>& change) {
        std::vector<core::Note> notes = m_pianoRoll->notes();
        for (auto& n : notes) {
            if (targets.count(n.id)) change(n);
        }
        m_pianoRoll->replaceNotes(std::move(notes));
        onNotesChanged(); // one undo step
    };
    QMenu menu(this);
    menu.addSection(targets.size() > 1 ? T("Voice color of %1 notes").arg(targets.size()) : T("Voice color"));
    const auto colorAct = [&](const QString& title, const std::string& color) {
        QAction* act = menu.addAction(title, this, [apply, color]() { apply([&](core::Note& n) { n.voiceColor = color; }); });
        act->setCheckable(true);
        act->setChecked(note->voiceColor == color);
    };
    colorAct(T("Default"), {});
    for (const auto& color : activeCache().voiceColors()) colorAct(QString::fromStdString(color), color);
    if (activeCache().voiceColors().empty()) {
        QAction* none = menu.addAction(T("(This voicebank has no voice colors)"));
        none->setEnabled(false);
    }
    menu.addSection(T("Tone (prefix map)"));
    QAction* automatic = menu.addAction(T("By the note's pitch"), this, [apply]() { apply([](core::Note& n) { n.toneNote = -1; }); });
    automatic->setCheckable(true);
    automatic->setChecked(note->toneNote < 0);
    const auto tones = tonesOf(activeCache().prefixMap(note->voiceColor));
    for (const Tone& t : tones) {
        const QString range = t.low == t.high ? QString::fromStdString(core::PrefixMap::midiToNoteName(t.low))
            : QStringLiteral("%1–%2").arg(QString::fromStdString(core::PrefixMap::midiToNoteName(t.low)),
                                          QString::fromStdString(core::PrefixMap::midiToNoteName(t.high)));
        const int pitch = (t.low + t.high) / 2;
        QAction* act = menu.addAction(QStringLiteral("%1    (%2)").arg(t.name, range), this,
                                      [apply, pitch]() { apply([pitch](core::Note& n) { n.toneNote = pitch; }); });
        act->setCheckable(true);
        act->setChecked(note->toneNote >= t.low && note->toneNote <= t.high);
    }
    if (tones.empty()) {
        QAction* none = menu.addAction(T("(No prefix map: Voice > Voice Color Map)"));
        none->setEnabled(false);
    }
    menu.addSeparator();
    menu.addAction(T("Voice Color Map..."), this, &MainWindow::openPrefixMapDialog);
    execMenu(menu, pos, this);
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
    for (size_t i = 0; i < m_phoneLane.size(); ++i) {
        m_phoneLane[i] = qs.value(QStringLiteral("lanes/phone%1").arg(i), m_modeLanes[i].value(0)).toString();
    }
    m_editMode = std::clamp(qs.value("view/mode", phoneLayout() ? 0 : 2).toInt(), 0, 2);
}

void MainWindow::saveLanes() const {
    QSettings qs("utau-rt", "utau-rt");
    qs.setValue("lanes/favorites", m_favoriteLanes);
    for (size_t i = 0; i < m_modeLanes.size(); ++i) qs.setValue(QStringLiteral("lanes/mode%1").arg(i), m_modeLanes[i]);
    if (phoneLayout()) {
        for (size_t i = 0; i < m_phoneLane.size(); ++i) qs.setValue(QStringLiteral("lanes/phone%1").arg(i), m_phoneLane[i]);
    }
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
    // A phone has room for one lane: the others are tabs, in the bar.
    const bool phone = phoneLayout();
    const QString& open = m_phoneLane[static_cast<size_t>(m_editMode)];
    std::vector<PianoRollWidget::Lane> lanes;
    for (const QString& tag : phone ? QStringList{m_phoneSheet ? QString() : open} : shown) {
        // A flag that this resampler does not have stays in the list, for when it is back.
        const auto it = std::find_if(catalog.begin(), catalog.end(), [&](const auto& l) { return l.tag == tag; });
        if (it == catalog.end()) continue;
        lanes.push_back(*it);
        lanes.back().favorite = m_favoriteLanes.contains(tag);
        lanes.back().height = m_laneHeights.value(tag, phone ? 120 : PianoRollWidget::kDefaultLaneHeight);
    }
    const auto showsPhonemes = [this]() {
        return m_pianoRoll->hasLane(PianoRollWidget::ParamMode::Phonemes) || m_pianoRoll->hasLane(PianoRollWidget::ParamMode::PhonemesVc);
    };
    const bool needsPhonemes = !showsPhonemes();
    m_pianoRoll->setLanes(std::move(lanes));
    m_pianoRoll->setShowPitchPoints(m_editMode != 2);
    m_pianoRoll->setPitchScreen(m_editMode == 1);
    if (needsPhonemes && showsPhonemes()) refreshCrossfades();

    // The chips: deleteLater, because one of them may be what called this.
    for (QWidget* chip : m_laneChips) {
        chip->hide();
        chip->deleteLater();
    }
    m_laneChips.clear();
    auto* row = static_cast<QHBoxLayout*>(m_laneBar->layout());
    std::vector<PianoRollWidget::Lane> tabs;
    std::copy_if(catalog.begin(), catalog.end(), std::back_inserter(tabs), [&](const auto& l) {
        return m_favoriteLanes.contains(l.tag) || (phone && (shown.contains(l.tag) || l.tag == open));
    });
    // Few fit in a phone's width: those of the mode come first.
    if (phone) std::stable_partition(tabs.begin(), tabs.end(), [&](const auto& l) { return shown.contains(l.tag); });
    if (!phone) tabs.clear(); // on a desktop the favorites are in the button's menu
    for (const auto& l : tabs) {
        auto* chip = new QPushButton(l.label, m_laneBar);
        chip->setObjectName("toggle");
        chip->setFocusPolicy(Qt::NoFocus);
        chip->setCheckable(true);
        chip->setChecked(phone ? l.tag == open : shown.contains(l.tag));
        chip->setFixedSize(std::max(76, QFontMetrics(uiFont(12, true)).horizontalAdvance(l.label) + 22), phone ? 36 : 26);
        connect(chip, &QPushButton::clicked, this, [this, phone, tag = l.tag]() { phone ? choosePhoneLane(tag) : toggleLane(tag); });
        row->insertWidget(row->count() - 1, chip);
        m_laneChips.push_back(chip);
    }
}

void MainWindow::choosePhoneLane(const QString& tag) {
    QString& open = m_phoneLane[static_cast<size_t>(m_editMode)];
    open = open == tag ? QString() : tag; // the open one again: closed, and the notes take its place
    saveLanes();
    showLanes();
}

void MainWindow::toggleLane(const QString& tag) {
    QStringList& shown = m_modeLanes[static_cast<size_t>(m_editMode)];
    QString& open = m_phoneLane[static_cast<size_t>(m_editMode)];
    if (!shown.removeOne(tag)) {
        shown << tag;
        open = tag;
    } else if (open == tag) {
        open.clear();
    }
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
        const auto catalog = laneCatalog();
        const auto add = [&](const PianoRollWidget::Lane& l) {
            auto* act = menu->addAction(QString(l.label).replace('&', "&&"), this, [this, tag = l.tag]() { toggleLane(tag); });
            act->setCheckable(true);
            act->setChecked(m_modeLanes[static_cast<size_t>(m_editMode)].contains(l.tag));
        };
        // The favorites first (the star beside a lane's name), then the others.
        bool favorites = false;
        for (const auto& l : catalog) {
            if (!m_favoriteLanes.contains(l.tag)) continue;
            add(l);
            favorites = true;
        }
        if (favorites) menu->addSeparator();
        bool flags = false;
        for (const auto& l : catalog) {
            if (m_favoriteLanes.contains(l.tag)) continue;
            if (!flags && l.mode == PianoRollWidget::ParamMode::Flag) {
                menu->addSeparator();
                flags = true;
            }
            add(l);
        }
    });
    add->setMenu(menu);
    row->addWidget(add);
    row->addStretch(1);
    m_addLaneBtn = add;

    if (phoneLayout()) { // a finger's height, and the words give their place to the tabs
        add->setText(QStringLiteral("+"));
        add->setToolTip(T("+ Add lane"));
        add->setFixedSize(44, 36);
        add->setMenu(nullptr);
        connect(add, &QPushButton::clicked, this, [this, menu]() {
            new PhoneMenu(menu, T("Lanes"), this, PhoneMenu::Side::Bottom); // deletes itself
        });
    } else { // no bar of its own: its height goes to the piano roll
        statusBar()->addPermanentWidget(add);
    }

    connect(m_pianoRoll, &PianoRollWidget::laneClosed, this, [this](const QString& tag) {
        phoneLayout() ? choosePhoneLane(tag) : toggleLane(tag); // on a phone its tab stays
    });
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

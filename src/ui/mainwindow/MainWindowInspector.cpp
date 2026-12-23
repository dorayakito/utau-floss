// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// The right panel: the inspector of the selected note and the other tabs beside it.
#include "ui/mainwindow/MainWindow.hpp"
#include "ui/widgets/PitchPointPanel.hpp"
#include "ui/widgets/ButtonWidth.hpp"
#include "ui/widgets/JunctionPanel.hpp"
#include "ui/widgets/ToolBarControls.hpp"
#include "ui/app/Translator.hpp"
#include "ui/widgets/KnobWidget.hpp"
#include "ui/pianoroll/PianoRollWidget.hpp"
#include "ui/pianoroll/SidePreviews.hpp"
#include "core/model/TempoMap.hpp"

#include <QComboBox>
#include <QRegularExpression>
#include <QStatusBar>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>

#include <vector>
#include "core/model/Vibrato.hpp"
#include <optional>
#include <algorithm>
#include <cmath>
#include <functional>

namespace utau::ui {

namespace {

/// A knob with its name above and its spin box below. Dragging shows the value on the piano roll at once
/// (`preview`) and applies it on release, as one undo step (`commit`); wheel, keys and typing in the box
/// apply directly.
template <typename SpinT>
QWidget* makeKnob(const QString& name, SpinT* spin, int defaultValue, QWidget* parent,
                  const std::function<void()>& commit, const std::function<void()>& preview) {
    auto* cell = new QWidget(parent);
    auto* v = new QVBoxLayout(cell);
    v->setContentsMargins(0, 0, 0, 4);
    v->setSpacing(1);

    auto* knob = new KnobWidget(cell);
    knob->setRange(static_cast<int>(std::lround(spin->minimum())), static_cast<int>(std::lround(spin->maximum())));
    knob->setValue(static_cast<int>(std::lround(spin->value())));
    knob->setDefaultValue(defaultValue);
    knob->followEnabled(spin);
    knob->setToolTip(T("Drag up or down (Shift: finer). Double-click: default"));
    spin->setButtonSymbols(QAbstractSpinBox::NoButtons);
    spin->setAlignment(Qt::AlignCenter);
    spin->setMinimumWidth(54);
    spin->setMaximumWidth(76);
    auto* label = new QLabel(name, cell);
    v->addWidget(label, 0, Qt::AlignHCenter);
    v->addWidget(knob, 0, Qt::AlignHCenter);
    v->addWidget(spin, 0, Qt::AlignHCenter);

    QObject::connect(knob, &KnobWidget::valueChanged, [spin, knob, commit, preview](int value) {
        {
            QSignalBlocker block(spin);
            spin->setValue(value);
        }
        if (knob->isSliderDown()) preview();
        else commit();
    });
    QObject::connect(knob, &KnobWidget::sliderReleased, [commit]() { commit(); });
    QObject::connect(spin, &SpinT::valueChanged, [spin, knob]() {
        QSignalBlocker block(knob);
        knob->setValue(static_cast<int>(std::lround(spin->value())));
        knob->update();
    });
    return cell;
}

/// Knobs side by side, four to a row.
QWidget* makeKnobGrid(QWidget* parent, const std::vector<QWidget*>& knobs) {
    auto* box = new QWidget(parent);
    auto* grid = new QGridLayout(box);
    grid->setContentsMargins(0, 2, 0, 2);
    grid->setHorizontalSpacing(4);
    grid->setVerticalSpacing(4);
    for (size_t i = 0; i < knobs.size(); ++i) {
        grid->addWidget(knobs[i], static_cast<int>(i / 4), static_cast<int>(i % 4));
        grid->setColumnStretch(static_cast<int>(i % 4), 1);
    }
    return box;
}

} // namespace

namespace {

/// A value that can also be automatic: its minimum reads "Auto". Stepping goes from the automatic
/// value upwards, and from below zero back to automatic.
class AutoSpinBox : public QDoubleSpinBox {
public:
    explicit AutoSpinBox(QWidget* parent) : QDoubleSpinBox(parent) {
        setRange(-1000.0, 2000.0);
        setSingleStep(5.0);
        setValue(minimum());
    }
    void stepBy(int steps) override {
        const double from = value() <= minimum() ? property("autoValue").toDouble() : value();
        const double to = from + steps * singleStep();
        setValue(to < 0.0 ? minimum() : to);
    }
    StepEnabled stepEnabled() const override { return isEnabled() ? StepUpEnabled | StepDownEnabled : StepEnabled(StepNone); }
};

/// The pitch of a note by its name (C4, F#3); a MIDI number typed in is taken too.
class NoteNameSpinBox : public QSpinBox {
public:
    using QSpinBox::QSpinBox;

protected:
    QString textFromValue(int value) const override {
        static const char* const names[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
        return QStringLiteral("%1%2  (%3)").arg(QLatin1String(names[((value % 12) + 12) % 12])).arg(value / 12 - 1).arg(value);
    }
    int valueFromText(const QString& text) const override {
        const auto parsed = parse(text);
        return parsed ? *parsed : value();
    }
    QValidator::State validate(QString& text, int&) const override {
        if (text.trimmed().isEmpty()) return QValidator::Intermediate;
        const auto parsed = parse(text);
        return parsed && *parsed >= minimum() && *parsed <= maximum() ? QValidator::Acceptable : QValidator::Intermediate;
    }

private:
    static std::optional<int> parse(const QString& raw) {
        const QString text = raw.section(QLatin1Char('('), 0, 0).trimmed();
        bool isNumber = false;
        const int number = text.toInt(&isNumber);
        if (isNumber) return number;
        static const QRegularExpression re(QStringLiteral("^([A-Ga-g])([#b]?)(-?\\d+)$"));
        const auto m = re.match(text);
        if (!m.hasMatch()) return std::nullopt;
        static const int steps[] = {9, 11, 0, 2, 4, 5, 7}; // A..G
        int semis = steps[m.captured(1).toUpper().at(0).unicode() - 'A'];
        if (m.captured(2) == QLatin1String("#")) ++semis;
        if (m.captured(2) == QLatin1String("b")) --semis;
        return (m.captured(3).toInt() + 1) * 12 + semis;
    }
};

/// Vibrato shapes: length, depth, period, fade in, fade out (as the Vibrato page shows them).
struct VibratoPreset {
    const char* name;
    double length, depth, period, fadeIn, fadeOut;
};
constexpr VibratoPreset kVibratoPresets[] = {
    {"Soft", 50, 20, 200, 30, 20},       {"Natural", 60, 35, 180, 25, 20},
    {"Deep", 65, 70, 190, 30, 20},       {"Fast", 55, 30, 130, 15, 15},
    {"Slow and wide", 70, 60, 260, 40, 25}, {"Late (pop)", 35, 40, 170, 40, 15},
    {"Operatic", 80, 80, 165, 20, 10},
};

/// Envelope shapes: p1 p2 p3 v1 v2 v3 v4 (p1 and p2 from the start, p3 from the end).
struct EnvelopePreset {
    const char* name;
    core::Envelope envelope;
};
EnvelopePreset envelopePreset(int index) {
    core::Envelope e; // the default
    switch (index) {
    case 1: e.p2 = 60.0; return {"Soft attack", e};
    case 2: e.p2 = 160.0; return {"Fade in", e};
    case 3: e.p3 = 220.0; return {"Fade out", e};
    case 4: e.p2 = 160.0; e.p3 = 220.0; return {"Fade in and out", e};
    case 5: e.p2 = 12.0; e.v2 = 150.0; e.v3 = 90.0; return {"Accent", e};
    case 6: e.v2 = 60.0; e.v3 = 130.0; return {"Swell", e};
    default: return {"Default", e};
    }
}
constexpr int kEnvelopePresets = 7;

} // namespace

QWidget* MainWindow::buildSidePanel() {
    m_sidePanel = new SidePanel(this);
    SidePanel* tabs = m_sidePanel;
    auto makePage = [&](const char* title) {
        auto* page = new QWidget(tabs);
        auto* f = new QFormLayout(page);
        f->setContentsMargins(16, 14, 16, 8);
        f->setVerticalSpacing(4);
        f->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
        tabs->addPage(page, T(title));
        return std::make_pair(page, f);
    };
    auto [notePage, form] = makePage("Note");
    auto [vibPage, vibForm] = makePage("Vibrato");
    const std::function<void()> commit = [this]() { onInspectorEdited(); };
    const std::function<void()> preview = [this]() { previewInspectorEdit(); };

    m_lyricEdit = new QLineEdit(notePage);
    m_noteNumSpin = new NoteNameSpinBox(notePage);
    m_noteNumSpin->setRange(24, 96);
    m_lengthSpin = new QSpinBox(notePage);
    m_lengthSpin->setRange(15, 3840);
    m_lengthSpin->setSingleStep(60);
    m_intensitySpin = new QSpinBox(notePage);
    m_intensitySpin->setRange(0, 200);
    m_velocitySpin = new QSpinBox(notePage);
    m_velocitySpin->setRange(0, 200);
    for (QSpinBox** box : {&m_consonantSpin, &m_vowelSpin}) {
        *box = new QSpinBox(notePage);
        (*box)->setRange(core::kMinPhonemeStretch, core::kMaxPhonemeStretch);
        (*box)->setSuffix("%");
    }
    m_consonantSpin->setToolTip(T("Length of the consonant, without changing the vowel (Phonemes lane)"));
    m_vowelSpin->setToolTip(T("Length of the start of the vowel, before its held part (Phonemes lane)"));
    m_modulationSpin = new QSpinBox(notePage);
    m_modulationSpin->setRange(0, 200);
    m_portamentoSpin = new QDoubleSpinBox(notePage);
    m_portamentoSpin->setRange(0.0, 500.0);
    m_portamentoSpin->setDecimals(0);
    m_portamentoSpin->setSuffix("ms");
    m_vibratoSpin = new QDoubleSpinBox(vibPage);
    m_vibratoSpin->setRange(0.0, 100.0);
    m_vibratoSpin->setDecimals(0);
    m_vibratoSpin->setSuffix("%");
    auto makeVib = [&](double lo, double hi, int decimals, const char* suffix) {
        auto* box = new QDoubleSpinBox(vibPage);
        box->setRange(lo, hi);
        box->setDecimals(decimals);
        box->setSuffix(suffix);
        return box;
    };
    m_vibDepthSpin = makeVib(0.0, 300.0, 0, " ct");
    m_vibPeriodSpin = makeVib(50.0, 1000.0, 0, " ms");
    m_vibFadeInSpin = makeVib(0.0, 100.0, 0, "%");
    m_vibFadeOutSpin = makeVib(0.0, 100.0, 0, "%");
    m_vibPhaseSpin = makeVib(0.0, 100.0, 0, "%");
    m_vibOffsetSpin = makeVib(-100.0, 100.0, 0, "%");
    m_vibVolLinkSpin = makeVib(-100.0, 100.0, 0, "%");
    for (QWidget* page : {notePage, vibPage}) {
        for (QAbstractSpinBox* box : page->findChildren<QAbstractSpinBox*>()) box->setMinimumWidth(110);
    }
    m_noteFlagsEdit = new QLineEdit(notePage);

    m_aliasLabel = new QLabel(notePage);
    m_aliasLabel->setWordWrap(true);
    m_aliasLabel->setTextFormat(Qt::PlainText);
    m_aliasLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_aliasLabel->setToolTip(T("Entries of the voicebank's oto.ini that sing this note"));


    // The transition sung into the note: typed, or picked from the voicebank over the roll.
    m_transitionEdit = new QLineEdit(notePage);
    m_transitionEdit->setToolTip(T("Alias of the transition sung into this note (the dashed box under it). Empty: chosen automatically"));
    m_transitionEdit->setClearButtonEnabled(true);
    auto* transitionPick = new QPushButton(QStringLiteral("…"), notePage);
    setCompactWidth(transitionPick, 26);
    transitionPick->setToolTip(T("Choose among the voicebank's aliases (or double-click the dashed box)"));
    auto* transitionRow = new QHBoxLayout();
    transitionRow->setSpacing(4);
    transitionRow->addWidget(m_transitionEdit, 1);
    transitionRow->addWidget(transitionPick);
    connect(transitionPick, &QPushButton::clicked, this, [this]() {
        if (m_pianoRoll->selectedNoteId() >= 0) m_pianoRoll->editTransitionAlias(m_pianoRoll->selectedNoteId());
    });
    connect(m_transitionEdit, &QLineEdit::editingFinished, this, [this]() {
        const auto* note = m_pianoRoll->findNoteById(m_pianoRoll->selectedNoteId());
        const std::string text = m_transitionEdit->text().trimmed().toStdString();
        if (!note || text == note->transitionAlias) return;
        editNotes({note->id}, [&text](core::Note& n) { n.transitionAlias = text; });
    });
    m_lengthInfo = new QLabel(notePage);
    m_lengthInfo->setObjectName("dim");

    form->addRow(T("Lyric:"), m_lyricEdit);
    form->addRow(T("Alias:"), m_aliasLabel);
    form->addRow(T("Transition:"), transitionRow);
    form->addRow(T("Note:"), m_noteNumSpin);
    form->addRow(T("Len:"), m_lengthSpin);
    form->addRow(QString(), m_lengthInfo);
    const core::Note defaults;
    form->addRow(makeKnobGrid(notePage, {
        makeKnob(T("Intensity"), m_intensitySpin, defaults.intensity, notePage, commit, preview),
        makeKnob(T("Velocity"), m_velocitySpin, defaults.velocity, notePage, commit, preview),
        makeKnob(T("Consonant"), m_consonantSpin, defaults.consonantStretch, notePage, commit, preview),
        makeKnob(T("Vowel"), m_vowelSpin, defaults.vowelStretch, notePage, commit, preview),
        makeKnob(T("Modulation"), m_modulationSpin, defaults.modulation, notePage, commit, preview),
        makeKnob(T("Portamento"), m_portamentoSpin, static_cast<int>(defaults.portamentoMs), notePage, commit, preview)}));
    const auto makeTiming = [&](const QString& tip) {
        auto* box = new AutoSpinBox(notePage);
        box->setToolTip(tip);
        box->setKeyboardTracking(false);
        box->setDecimals(1);
        box->setSuffix(" ms");
        box->setMinimumWidth(110);
        connect(box, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::onInspectorEdited);
        return box;
    };
    m_preutterSpin = makeTiming(T("Preutterance: how long before the note its sample starts. Step below 0 for automatic"));
    m_overlapSpin = makeTiming(T("Overlap: crossfade with the previous note. Step below 0 for automatic"));
    m_stpSpin = new QDoubleSpinBox(notePage);
    m_stpSpin->setToolTip(T("STP: how much of the start of the sample is skipped"));
    m_stpSpin->setKeyboardTracking(false);
    m_stpSpin->setRange(0.0, 2000.0);
    m_stpSpin->setDecimals(1);
    m_stpSpin->setSuffix(" ms");
    m_stpSpin->setMinimumWidth(110);
    connect(m_stpSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::onInspectorEdited);
    form->addRow(T("Preutt.:"), m_preutterSpin);
    form->addRow(T("Overlap:"), m_overlapSpin);
    form->addRow(T("STP:"), m_stpSpin);
    form->addRow(T("Flags:"), m_noteFlagsEdit);
    // The same list as the Voice bar's; the two follow each other.
    m_inspectorColorCombo = new QComboBox(notePage);
    m_inspectorColorCombo->addItem(T("Default"), QString());
    m_inspectorColorCombo->setToolTip(T("Voice color of the selected notes (expression subbank from character.yaml)"));
    m_inspectorColorCombo->setEnabled(false);
    form->addRow(T("Voice color:"), m_inspectorColorCombo);
    connect(m_inspectorColorCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this]() {
        mirrorVoiceColor(m_inspectorColorCombo);
        onInspectorEdited();
    });

    // The volume envelope of the selected notes, by shape (the Envelope lane edits it point by point).
    m_envelopeCombo = new QComboBox(notePage);
    m_envelopeCombo->addItem(T("Apply a shape..."));
    for (int i = 0; i < kEnvelopePresets; ++i) m_envelopeCombo->addItem(T(envelopePreset(i).name));
    m_envelopeCombo->setToolTip(T("Volume envelope of the selected notes"));
    connect(m_envelopeCombo, QOverload<int>::of(&QComboBox::activated), this, [this](int index) {
        if (index <= 0) return;
        const core::Envelope envelope = envelopePreset(index - 1).envelope;
        editNotes(selectedNoteList(), [&envelope](core::Note& n) { n.envelope = envelope; });
        const QSignalBlocker blocker(m_envelopeCombo);
        m_envelopeCombo->setCurrentIndex(0);
    });
    form->addRow(T("Envelope:"), m_envelopeCombo);

    // Actions on the selected notes.
    const auto actionButton = [&](const QString& text, const QString& tip, QWidget* page) {
        auto* b = new QPushButton(text, page);
        b->setToolTip(tip);
        b->setFocusPolicy(Qt::NoFocus);
        return b;
    };
    auto* playNote = actionButton(T("▶ Play"), T("Hear the selected note as it is rendered"), notePage);
    auto* copyNote = actionButton(T("Copy"), T("Copy the settings of this note: expression, timing, envelope, vibrato, flags"), notePage);
    auto* pasteNote = actionButton(T("Paste"), T("Give the copied settings to the selected notes (lyric, pitch and length stay)"), notePage);
    auto* resetNote = actionButton(T("Reset"), T("Back to the default expression, timing and envelope"), notePage);
    auto* noteActions = new QGridLayout();
    noteActions->setSpacing(4);
    noteActions->addWidget(playNote, 0, 0);
    noteActions->addWidget(copyNote, 0, 1);
    noteActions->addWidget(pasteNote, 1, 0);
    noteActions->addWidget(resetNote, 1, 1);
    form->addRow(noteActions);
    connect(playNote, &QPushButton::clicked, this, [this]() {
        const auto* note = m_pianoRoll->findNoteById(m_pianoRoll->selectedNoteId());
        if (!note) return;
        const double ms = core::tempoMapOf(m_project).secondsBetween(note->startTick, note->lengthTicks) * 1000.0;
        auditionNote(*note, std::clamp(ms, 150.0, 4000.0));
    });
    connect(copyNote, &QPushButton::clicked, this, [this]() {
        const auto* note = m_pianoRoll->findNoteById(m_pianoRoll->selectedNoteId());
        if (!note) return;
        m_noteClipboard = *note;
        statusBar()->showMessage(T("Settings of \"%1\" copied.").arg(QString::fromStdString(note->lyric)), 3000);
    });
    connect(pasteNote, &QPushButton::clicked, this, [this]() {
        if (!m_noteClipboard) {
            statusBar()->showMessage(T("Copy the settings of a note first."), 3000);
            return;
        }
        const core::Note from = *m_noteClipboard;
        editNotes(selectedNoteList(), [&from](core::Note& n) {
            n.intensity = from.intensity;
            n.modulation = from.modulation;
            n.velocity = from.velocity;
            n.consonantStretch = from.consonantStretch;
            n.vowelStretch = from.vowelStretch;
            n.partStretch = from.partStretch;
            n.flags = from.flags;
            n.voiceColor = from.voiceColor;
            n.envelope = from.envelope;
            n.stpMs = from.stpMs;
            n.preUtteranceOverrideMs = from.preUtteranceOverrideMs;
            n.voiceOverlapOverrideMs = from.voiceOverlapOverrideMs;
            n.portamentoMs = from.portamentoMs;
            n.vibratoLengthPct = from.vibratoLengthPct;
            n.vibratoPeriodMs = from.vibratoPeriodMs;
            n.vibratoDepthCents = from.vibratoDepthCents;
            n.vbrFadeInPct = from.vbrFadeInPct;
            n.vbrFadeOutPct = from.vbrFadeOutPct;
            n.vbrPhasePct = from.vbrPhasePct;
            n.vbrPitchOffsetPct = from.vbrPitchOffsetPct;
            n.vibratoVolLinkPct = from.vibratoVolLinkPct;
        });
    });
    connect(resetNote, &QPushButton::clicked, this, [this]() {
        const core::Note d;
        editNotes(selectedNoteList(), [&d](core::Note& n) {
            n.intensity = d.intensity;
            n.modulation = d.modulation;
            n.velocity = d.velocity;
            n.consonantStretch = d.consonantStretch;
            n.vowelStretch = d.vowelStretch;
            n.partStretch.clear();
            n.envelope = d.envelope;
            n.stpMs = d.stpMs;
            n.preUtteranceOverrideMs.reset();
            n.voiceOverlapOverrideMs.reset();
            n.intensityCurve.clear();
            n.modulationCurve.clear();
            n.tensionCurve.clear();
            n.nasalityCurve.clear();
            n.growlCurve.clear();
            n.transitionAlias.clear();
        });
    });
    const auto vib = [&](const char* name, QDoubleSpinBox* box, double value) {
        return makeKnob(T(name), box, static_cast<int>(std::lround(value)), vibPage, commit, preview);
    };
    // What the vibrato does to the pitch, over the note.
    m_vibPreview = new VibratoPreview(vibPage);
    vibForm->addRow(m_vibPreview);
    m_vibToggleBtn = new QPushButton(T("Vibrato on"), vibPage);
    m_vibToggleBtn->setCheckable(true);
    m_vibToggleBtn->setFocusPolicy(Qt::NoFocus);
    m_vibToggleBtn->setToolTip(T("Vibrato on the selected notes, or off again"));
    connect(m_vibToggleBtn, &QPushButton::clicked, this, &MainWindow::toggleVibratoOnSelection);
    m_vibPresetCombo = new QComboBox(vibPage);
    m_vibPresetCombo->addItem(T("Preset..."));
    for (const auto& preset : kVibratoPresets) m_vibPresetCombo->addItem(T(preset.name));
    m_vibPresetCombo->setToolTip(T("A ready vibrato for the selected notes; the knobs fine-tune it"));
    connect(m_vibPresetCombo, QOverload<int>::of(&QComboBox::activated), this, [this](int index) {
        if (index <= 0) return;
        const VibratoPreset& v = kVibratoPresets[index - 1];
        editNotes(selectedNoteList(), [&v](core::Note& n) {
            n.vibratoLengthPct = v.length;
            n.vibratoDepthCents = v.depth;
            n.vibratoPeriodMs = v.period;
            n.vbrFadeInPct = v.fadeIn;
            n.vbrFadeOutPct = v.fadeOut;
            n.vbrPhasePct = 0.0;
            n.vbrPitchOffsetPct = 0.0;
        });
        const QSignalBlocker blocker(m_vibPresetCombo);
        m_vibPresetCombo->setCurrentIndex(0);
    });
    auto* vibTop = new QHBoxLayout();
    vibTop->setSpacing(4);
    vibTop->addWidget(m_vibToggleBtn);
    vibTop->addWidget(m_vibPresetCombo, 1);
    vibForm->addRow(vibTop);
    vibForm->addRow(makeKnobGrid(vibPage, {
        vib("Length", m_vibratoSpin, defaults.vibratoLengthPct), vib("Depth", m_vibDepthSpin, defaults.vibratoDepthCents),
        vib("Period", m_vibPeriodSpin, defaults.vibratoPeriodMs), vib("Phase", m_vibPhaseSpin, defaults.vbrPhasePct),
        vib("Fade in", m_vibFadeInSpin, defaults.vbrFadeInPct), vib("Fade out", m_vibFadeOutSpin, defaults.vbrFadeOutPct),
        vib("Offset", m_vibOffsetSpin, defaults.vbrPitchOffsetPct), vib("Vol link", m_vibVolLinkSpin, defaults.vibratoVolLinkPct)}));

    // Moving a vibrato between notes.
    auto* copyVib = actionButton(T("Copy"), T("Copy the vibrato of this note"), vibPage);
    auto* pasteVib = actionButton(T("Paste"), T("Give the copied vibrato to the selected notes"), vibPage);
    auto* longVib = actionButton(T("Long notes"), T("Give this vibrato to every note of the layer one beat long or longer"), vibPage);
    auto* clearVib = actionButton(T("Remove"), T("Take the vibrato off the selected notes"), vibPage);
    auto* vibActions = new QGridLayout();
    vibActions->setSpacing(4);
    vibActions->addWidget(copyVib, 0, 0);
    vibActions->addWidget(pasteVib, 0, 1);
    vibActions->addWidget(longVib, 1, 0);
    vibActions->addWidget(clearVib, 1, 1);
    vibForm->addRow(vibActions);
    const auto giveVibrato = [](const core::Note& from) {
        return [from](core::Note& n) {
            n.vibratoLengthPct = from.vibratoLengthPct;
            n.vibratoPeriodMs = from.vibratoPeriodMs;
            n.vibratoDepthCents = from.vibratoDepthCents;
            n.vbrFadeInPct = from.vbrFadeInPct;
            n.vbrFadeOutPct = from.vbrFadeOutPct;
            n.vbrPhasePct = from.vbrPhasePct;
            n.vbrPitchOffsetPct = from.vbrPitchOffsetPct;
            n.vibratoVolLinkPct = from.vibratoVolLinkPct;
        };
    };
    connect(copyVib, &QPushButton::clicked, this, [this]() {
        if (const auto* note = m_pianoRoll->findNoteById(m_pianoRoll->selectedNoteId())) {
            m_vibClipboard = *note;
            statusBar()->showMessage(T("Vibrato copied."), 3000);
        }
    });
    connect(pasteVib, &QPushButton::clicked, this, [this, giveVibrato]() {
        if (!m_vibClipboard) {
            statusBar()->showMessage(T("Copy the vibrato of a note first."), 3000);
            return;
        }
        editNotes(selectedNoteList(), giveVibrato(*m_vibClipboard));
    });
    connect(longVib, &QPushButton::clicked, this, [this, giveVibrato]() {
        const auto* note = m_pianoRoll->findNoteById(m_pianoRoll->selectedNoteId());
        if (!note) return;
        core::Note from = *note;
        if (from.vibratoLengthPct <= 0.0) core::setVibrato(from, true);
        QList<int> ids;
        for (const auto& n : m_pianoRoll->notes()) {
            if (n.lengthTicks >= core::kTicksPerBeat && n.lyric != "R" && n.lyric != "r") ids.push_back(n.id);
        }
        const int changed = editNotes(ids, giveVibrato(from));
        if (changed > 0) statusBar()->showMessage(T("Vibrato given to %1 long notes.").arg(changed), 4000);
    });
    connect(clearVib, &QPushButton::clicked, this, [this]() {
        editNotes(selectedNoteList(), [](core::Note& n) { core::setVibrato(n, false); });
    });

    connect(m_lyricEdit, &QLineEdit::editingFinished, this, &MainWindow::onInspectorEdited);
    connect(m_voiceColorCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this]() {
        mirrorVoiceColor(m_voiceColorCombo);
        onInspectorEdited();
    });
    connect(m_noteNumSpin, QOverload<int>::of(&QSpinBox::valueChanged), this, &MainWindow::onInspectorEdited);
    connect(m_lengthSpin, QOverload<int>::of(&QSpinBox::valueChanged), this, &MainWindow::onInspectorEdited);
    connect(m_intensitySpin, QOverload<int>::of(&QSpinBox::valueChanged), this, &MainWindow::onInspectorEdited);
    connect(m_velocitySpin, QOverload<int>::of(&QSpinBox::valueChanged), this, &MainWindow::onInspectorEdited);
    connect(m_consonantSpin, QOverload<int>::of(&QSpinBox::valueChanged), this, &MainWindow::onInspectorEdited);
    connect(m_vowelSpin, QOverload<int>::of(&QSpinBox::valueChanged), this, &MainWindow::onInspectorEdited);
    connect(m_modulationSpin, QOverload<int>::of(&QSpinBox::valueChanged), this, &MainWindow::onInspectorEdited);
    connect(m_portamentoSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::onInspectorEdited);
    for (QDoubleSpinBox* box : {m_vibratoSpin, m_vibDepthSpin, m_vibPeriodSpin, m_vibFadeInSpin,
                                m_vibFadeOutSpin, m_vibPhaseSpin, m_vibOffsetSpin, m_vibVolLinkSpin}) {
        connect(box, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::onInspectorEdited);
    }
    connect(m_noteFlagsEdit, &QLineEdit::editingFinished, this, &MainWindow::onInspectorEdited);

    QGroupBox* layersGroup = createLayersPanel(tabs);
    layersGroup->setTitle(QString());
    layersGroup->setFlat(true);
    tabs->addPage(layersGroup, T("Layers"));

    m_bankPage = tabs->addPage(buildSideBankPage(tabs), T("Bank"));

    m_junctionPanel = new JunctionPanel(tabs);
    m_junctionPage = tabs->addPage(m_junctionPanel, T("Junctions"));
    // The selected pitch point: its page is shown when a point is picked in Pitch mode.
    m_pointPanel = new PitchPointPanel(tabs);
    m_pointPanel->setRoll(m_pianoRoll);
    m_pointPage = tabs->addPage(m_pointPanel, T("Point"));
    connect(m_pianoRoll, &PianoRollWidget::pitchPointSelected, this, [this, tabs](int noteId, int idx) {
        m_pointPanel->showPoint(noteId, idx);
        if (m_editMode == 1) tabs->setCurrent(m_pointPage);
    });
    tabs->setCurrent(m_editMode == 2 ? m_junctionPage : 0);
    return tabs;
}

void MainWindow::syncAliasLabel() {
    const auto* alias = m_pianoRoll->noteAlias(m_pianoRoll->selectedNoteId());
    m_aliasLabel->setText(alias ? alias->detail : QStringLiteral("–"));
}

QList<int> MainWindow::selectedNoteList() const {
    QList<int> ids;
    const int active = m_pianoRoll->selectedNoteId();
    if (active >= 0) ids.push_back(active);
    for (int id : m_pianoRoll->selectedNoteIds()) {
        if (id != active) ids.push_back(id);
    }
    return ids;
}

void MainWindow::syncNoteExtras() {
    const auto* note = m_pianoRoll->findNoteById(m_pianoRoll->selectedNoteId());
    if (m_transitionEdit) {
        const QSignalBlocker blocker(m_transitionEdit);
        m_transitionEdit->setEnabled(note != nullptr);
        m_transitionEdit->setText(note ? QString::fromStdString(note->transitionAlias) : QString());
        const QString automatic = note ? m_pianoRoll->ghostLabel(note->id) : QString();
        m_transitionEdit->setPlaceholderText(automatic.isEmpty() ? T("Auto (none)") : T("Auto (%1)").arg(automatic));
    }
    const core::TempoMap tempo = core::tempoMapOf(m_project);
    const double durSec = note ? tempo.secondsBetween(note->startTick, note->lengthTicks) : 1.0;
    if (m_lengthInfo) {
        m_lengthInfo->setText(note ? T("%1 ms · %2 beats")
                                         .arg(std::lround(durSec * 1000.0))
                                         .arg(QString::number(static_cast<double>(note->lengthTicks) / core::kTicksPerBeat, 'g', 3))
                                   : QString());
    }
    if (m_vibPreview) m_vibPreview->setNote(note ? std::optional<core::Note>(*note) : std::nullopt, durSec);
    if (m_vibToggleBtn) {
        const QSignalBlocker blocker(m_vibToggleBtn);
        m_vibToggleBtn->setEnabled(note != nullptr);
        m_vibToggleBtn->setChecked(note && note->vibratoLengthPct > 0.0);
        m_vibToggleBtn->setText(note && note->vibratoLengthPct > 0.0 ? T("Vibrato on") : T("Vibrato off"));
    }
}

void MainWindow::syncTimingFields() {
    const auto* note = m_pianoRoll->findNoteById(m_pianoRoll->selectedNoteId());
    const auto it = note ? m_noteTimings.find(note->id) : m_noteTimings.end();
    const auto show = [&](QDoubleSpinBox* box, const std::optional<double>& value, double automatic) {
        const QSignalBlocker blocker(box);
        box->setEnabled(note != nullptr);
        box->setProperty("autoValue", automatic);
        box->setSpecialValueText(it == m_noteTimings.end() ? T("Auto") : T("Auto (%1 ms)").arg(std::lround(automatic)));
        box->setValue(value ? std::max(*value, box->minimum() + 1.0) : box->minimum());
    };
    const NoteTimingMs timing = it == m_noteTimings.end() ? NoteTimingMs{} : it->second;
    show(m_preutterSpin, note ? note->preUtteranceOverrideMs : std::nullopt, timing.preutterMs);
    show(m_overlapSpin, note ? note->voiceOverlapOverrideMs : std::nullopt, timing.overlapMs);
    const QSignalBlocker blocker(m_stpSpin);
    m_stpSpin->setEnabled(note != nullptr);
    m_stpSpin->setValue(note ? note->stpMs : 0.0);
    for (const QDoubleSpinBox* box : {m_preutterSpin, m_overlapSpin, m_stpSpin}) m_inspectorShown[box] = box->value();
}

void MainWindow::onNotesChanged() {
    pushUndoSnapshot();
    refreshCrossfades();
    syncInspectorFromNote(m_pianoRoll->selectedNoteId());
    syncLayerInfo();
}

void MainWindow::syncInspectorFromNote(int noteId) {
    syncBatchLyrics();
    syncAliasLabel();
    syncTimingFields();
    m_updatingInspector = true;
    const auto* note = m_pianoRoll->findNoteById(noteId);
    const bool hasNote = (note != nullptr);

    m_lyricEdit->setEnabled(hasNote);
    for (QComboBox* combo : {m_voiceColorCombo, m_inspectorColorCombo}) {
        if (!combo) continue;
        const QSignalBlocker blocker(combo);
        // Remove any temporary unknown-color item left over from a previously selected note.
        for (int i = combo->count() - 1; i >= 1; --i) {
            if (combo->itemData(i, Qt::UserRole + 1).toBool()) {
                combo->removeItem(i);
            }
        }
        if (hasNote) {
            const QString qcolor = QString::fromStdString(note->voiceColor);
            int idx = combo->findData(qcolor);
            if (idx < 0 && !qcolor.isEmpty()) {
                combo->addItem(qcolor, qcolor);
                idx = combo->count() - 1;
                combo->setItemData(idx, true, Qt::UserRole + 1);
            }
            combo->setCurrentIndex(idx >= 0 ? idx : 0);
            combo->setEnabled(combo->count() > 1);
        } else {
            combo->setCurrentIndex(0);
            combo->setEnabled(false);
        }
    }
    m_noteNumSpin->setEnabled(hasNote);
    m_lengthSpin->setEnabled(hasNote);
    m_intensitySpin->setEnabled(hasNote);
    m_velocitySpin->setEnabled(hasNote);
    m_consonantSpin->setEnabled(hasNote);
    m_vowelSpin->setEnabled(hasNote);
    m_modulationSpin->setEnabled(hasNote);
    m_portamentoSpin->setEnabled(hasNote);
    for (QDoubleSpinBox* box : {m_vibratoSpin, m_vibDepthSpin, m_vibPeriodSpin, m_vibFadeInSpin,
                                m_vibFadeOutSpin, m_vibPhaseSpin, m_vibOffsetSpin, m_vibVolLinkSpin}) {
        box->setEnabled(hasNote);
    }
    m_noteFlagsEdit->setEnabled(hasNote);

    if (hasNote) {
        m_lyricEdit->setText(QString::fromStdString(note->lyric));
        m_noteNumSpin->setValue(note->noteNum);
        m_lengthSpin->setValue(note->lengthTicks);
        m_intensitySpin->setValue(note->intensity);
        m_velocitySpin->setValue(note->velocity);
        m_consonantSpin->setValue(note->consonantStretch);
        m_vowelSpin->setValue(note->vowelStretch);
        m_modulationSpin->setValue(note->modulation);
        m_portamentoSpin->setValue(note->portamentoMs);
        m_vibratoSpin->setValue(note->vibratoLengthPct);
        m_vibDepthSpin->setValue(note->vibratoDepthCents);
        m_vibPeriodSpin->setValue(note->vibratoPeriodMs);
        m_vibFadeInSpin->setValue(note->vbrFadeInPct);
        m_vibFadeOutSpin->setValue(note->vbrFadeOutPct);
        m_vibPhaseSpin->setValue(note->vbrPhasePct);
        m_vibOffsetSpin->setValue(note->vbrPitchOffsetPct);
        m_vibVolLinkSpin->setValue(note->vibratoVolLinkPct);
        m_noteFlagsEdit->setText(QString::fromStdString(note->flags));
    } else {
        m_lyricEdit->clear();
        m_noteFlagsEdit->clear();
    }
    syncNoteExtras();
    for (const QSpinBox* box : {m_noteNumSpin, m_lengthSpin, m_intensitySpin, m_velocitySpin, m_modulationSpin,
                                m_consonantSpin, m_vowelSpin}) {
        m_inspectorShown[box] = box->value();
    }
    for (const QDoubleSpinBox* box : {m_portamentoSpin, m_vibratoSpin, m_vibDepthSpin, m_vibPeriodSpin, m_vibFadeInSpin,
                                      m_vibFadeOutSpin, m_vibPhaseSpin, m_vibOffsetSpin, m_vibVolLinkSpin}) {
        m_inspectorShown[box] = box->value();
    }
    m_updatingInspector = false;
}

void MainWindow::onInspectorEdited() {
    if (m_updatingInspector) return;
    // After a preview the roll already shows the values: the release still has to make its undo step.
    const bool afterPreview = m_inspectorPreviewing;
    m_inspectorPreviewing = false;
    std::vector<core::Note> notes;
    if (!inspectorEdits(notes) && !afterPreview) return;
    if (notes.empty()) return;
    m_pianoRoll->replaceNotes(std::move(notes)); // keeps the selection
    onNotesChanged(); // one undo step for all of them
}

void MainWindow::previewInspectorEdit() {
    if (m_updatingInspector) return;
    std::vector<core::Note> notes;
    if (!inspectorEdits(notes) || notes.empty()) return;
    // Undo compares with the last committed state, not with this, so the release still makes one step.
    m_inspectorPreviewing = true;
    m_pianoRoll->replaceNotes(std::move(notes));
    syncNoteExtras(); // the vibrato drawing follows the knob
}

bool MainWindow::inspectorEdits(std::vector<core::Note>& out) {
    const int activeId = m_pianoRoll->selectedNoteId();
    const auto* active = m_pianoRoll->findNoteById(activeId);
    if (!active) return false;

    // Only what was edited here is written: the other values of each selected note stay its own,
    // and the rounding of the boxes never alters a note.
    const auto edited = [this](const auto* box) {
        const auto it = m_inspectorShown.find(box);
        return it == m_inspectorShown.end() || std::abs(it->second - box->value()) > 1e-6;
    };
    const auto store = [&](const auto* box, auto& value) {
        if (edited(box)) value = box->value();
    };
    const auto storeTiming = [&](const QDoubleSpinBox* box, std::optional<double>& value) {
        if (!edited(box)) return;
        if (box->value() <= box->minimum()) value.reset();
        else value = std::max(0.0, box->value());
    };
    const std::string lyric = m_lyricEdit->text().toStdString();
    const std::string flags = m_noteFlagsEdit->text().toStdString();
    const std::string voiceColor = m_voiceColorCombo ? m_voiceColorCombo->currentData().toString().toStdString() : std::string();
    const bool lyricEdited = lyric != active->lyric;
    const bool flagsEdited = flags != active->flags;
    const bool colorEdited = m_voiceColorCombo && m_voiceColorCombo->isEnabled() && voiceColor != active->voiceColor;

    const auto& selected = m_pianoRoll->selectedNoteIds();
    std::vector<core::Note> notes = m_pianoRoll->notes();
    bool changed = false;
    for (auto& n : notes) {
        if (n.id != activeId && selected.count(n.id) == 0) continue;
        const core::Note before = n;
        // Lyric, pitch and length are the melody: they belong to the active note alone.
        if (n.id == activeId) {
            if (lyricEdited) n.lyric = lyric;
            store(m_noteNumSpin, n.noteNum);
            store(m_lengthSpin, n.lengthTicks);
        }
        if (colorEdited) n.voiceColor = voiceColor;
        store(m_intensitySpin, n.intensity);
        store(m_velocitySpin, n.velocity);
        store(m_consonantSpin, n.consonantStretch);
        store(m_vowelSpin, n.vowelStretch);
        store(m_modulationSpin, n.modulation);
        if (edited(m_portamentoSpin)) {
            const double port = m_portamentoSpin->value();
            if (n.pitchPoints.size() == 1) {
                n.pbsTimeMs = -port * 0.5;
                n.pitchPoints[0].widthMs = std::max(1.0, port);
            }
            n.portamentoMs = port;
        }
        store(m_vibratoSpin, n.vibratoLengthPct);
        store(m_vibDepthSpin, n.vibratoDepthCents);
        store(m_vibPeriodSpin, n.vibratoPeriodMs);
        store(m_vibFadeInSpin, n.vbrFadeInPct);
        store(m_vibFadeOutSpin, n.vbrFadeOutPct);
        store(m_vibPhaseSpin, n.vbrPhasePct);
        store(m_vibOffsetSpin, n.vbrPitchOffsetPct);
        store(m_vibVolLinkSpin, n.vibratoVolLinkPct);
        if (flagsEdited) n.flags = flags;
        storeTiming(m_preutterSpin, n.preUtteranceOverrideMs);
        storeTiming(m_overlapSpin, n.voiceOverlapOverrideMs);
        store(m_stpSpin, n.stpMs);
        changed = changed || !(n == before);
    }
    out = std::move(notes); // always, so that the caller can commit what the roll already shows
    return changed;
}

void MainWindow::mirrorVoiceColor(QComboBox* from) {
    QComboBox* to = from == m_voiceColorCombo ? m_inspectorColorCombo : m_voiceColorCombo;
    if (!from || !to) return;
    const QVariant data = from->currentData();
    const QSignalBlocker blocker(to);
    int idx = to->findData(data);
    if (idx < 0 && !data.toString().isEmpty()) { // a color the voicebank list does not have, as the note keeps it
        to->addItem(data.toString(), data);
        idx = to->count() - 1;
        to->setItemData(idx, true, Qt::UserRole + 1);
    }
    to->setCurrentIndex(idx >= 0 ? idx : 0);
}

} // namespace utau::ui

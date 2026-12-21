// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/ReferencePanel.hpp"

#include "core/WavFile.hpp"
#include "ui/AppStyle.hpp"
#include "ui/Translator.hpp"
#include "ui/SidePreviews.hpp"

#include <QCheckBox>
#include <cmath>

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

namespace utau::ui {

namespace {
constexpr int kQuantize8 = core::kTicksPerBeat / 2;
constexpr int kQuantize16 = core::kTicksPerBeat / 4;
constexpr int kQuantize32 = core::kTicksPerBeat / 8;
} // namespace

ReferencePanel::ReferencePanel(QWidget* parent) : QWidget(parent) {
    auto* col = new QVBoxLayout(this);
    col->setContentsMargins(12, 12, 12, 12);
    col->setSpacing(8);

    auto* title = new QLabel(T("Audio to notes"), this);
    title->setFont(uiFont(15, true));
    col->addWidget(title);
    auto* intro = new QLabel(T("Turns a sung recording (a guide vocal, an a cappella, a hummed idea) into notes "
                               "that follow its melody. A quick start for a cover: the pitch is done, the lyric is yours."), this);
    intro->setObjectName("dim");
    intro->setWordWrap(true);
    col->addWidget(intro);

    const auto step = [&](const QString& text) {
        auto* label = new QLabel(text, this);
        label->setFont(uiFont(12.5, true));
        col->addSpacing(4);
        col->addWidget(label);
    };

    // 1. The recording: its name and length once it is read.
    step(T("1 · The recording"));
    auto* fileRow = new QHBoxLayout();
    m_fileLabel = new QLabel(T("No file chosen"), this);
    m_fileLabel->setObjectName("dim");
    m_fileLabel->setWordWrap(true);
    auto* chooseBtn = new QPushButton(T("Choose WAV..."), this);
    chooseBtn->setToolTip(T("One voice alone works best: no instruments, little reverb"));
    connect(chooseBtn, &QPushButton::clicked, this, &ReferencePanel::chooseFile);
    fileRow->addWidget(m_fileLabel, 1);
    fileRow->addWidget(chooseBtn);
    col->addLayout(fileRow);
    m_fileInfo = new QLabel(this);
    m_fileInfo->setObjectName("dim");
    col->addWidget(m_fileInfo);
    m_preview = new ReferencePreview(this);
    col->addWidget(m_preview);

    // 2. How the pitch is read; every change reads it again.
    step(T("2 · Reading the melody"));
    auto* form = new QFormLayout();
    m_sensitivity = new QSpinBox(this);
    m_sensitivity->setRange(0, 100);
    m_sensitivity->setValue(60);
    m_sensitivity->setSuffix(QStringLiteral(" %"));
    m_sensitivity->setToolTip(T("Higher reads quieter parts as voice"));
    form->addRow(T("Sensitivity"), m_sensitivity);

    m_smooth = new QDoubleSpinBox(this);
    m_smooth->setRange(0.0, 200.0);
    m_smooth->setValue(20.0);
    m_smooth->setSuffix(QStringLiteral(" ms"));
    m_smooth->setToolTip(T("Evens out small wobbles of the pitch before it is cut into notes"));
    form->addRow(T("Smooth"), m_smooth);

    m_quantize = new QComboBox(this);
    m_quantize->addItem(QStringLiteral("1/8"), kQuantize8);
    m_quantize->addItem(QStringLiteral("1/16"), kQuantize16);
    m_quantize->addItem(QStringLiteral("1/32"), kQuantize32);
    m_quantize->setCurrentIndex(1);
    m_quantize->setToolTip(T("The grid the notes start and end on, at the song's tempo"));
    form->addRow(T("Quantize"), m_quantize);

    m_minNote = new QComboBox(this);
    m_minNote->addItem(QStringLiteral("1/16"), kQuantize16);
    m_minNote->addItem(QStringLiteral("1/32"), kQuantize32);
    m_minNote->setCurrentIndex(1);
    m_minNote->setToolTip(T("Shorter sounds are left out"));
    form->addRow(T("Minimum note"), m_minNote);

    m_octave = new QSpinBox(this);
    m_octave->setRange(-2, 2);
    m_octave->setToolTip(T("Moves every note by octaves: for a voicebank that sings higher or lower than the recording"));
    form->addRow(T("Octave"), m_octave);
    col->addLayout(form);
    m_tempoInfo = new QLabel(this);
    m_tempoInfo->setObjectName("dim");
    m_tempoInfo->setWordWrap(true);
    col->addWidget(m_tempoInfo);
    for (QSpinBox* box : {m_sensitivity, m_octave}) {
        connect(box, QOverload<int>::of(&QSpinBox::valueChanged), this, [this]() { if (!m_frq.f0.empty()) generate(); });
    }
    connect(m_smooth, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this]() { if (!m_frq.f0.empty()) generate(); });
    for (QComboBox* box : {m_quantize, m_minNote}) {
        connect(box, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this]() { if (!m_frq.f0.empty()) generate(); });
    }

    // 3. The lyric, one syllable per note.
    step(T("3 · The lyric"));
    m_lyrics = new QLineEdit(this);
    m_lyrics->setPlaceholderText(QStringLiteral("さくらさくら"));
    m_lyrics->setToolTip(T("One syllable per note: words split by spaces, or one character each"));
    connect(m_lyrics, &QLineEdit::textChanged, this, [this]() {
        if (m_generated) showResult();
    });
    col->addWidget(m_lyrics);
    m_summary = new QLabel(this);
    m_summary->setWordWrap(true);
    col->addWidget(m_summary);
    m_gapsNote = new QLabel(this);
    m_gapsNote->setObjectName("dim");
    m_gapsNote->setWordWrap(true);
    col->addWidget(m_gapsNote);

    // 4. Where the notes go.
    step(T("4 · Into the song"));
    auto* place = new QFormLayout();
    m_destination = new QComboBox(this);
    m_destination->addItem(T("A new layer"));
    m_destination->addItem(T("The active layer (replaces its notes)"));
    place->addRow(T("Notes go to"), m_destination);
    m_start = new QComboBox(this);
    m_start->addItem(T("The start of the song"));
    m_start->addItem(T("The playhead"));
    place->addRow(T("Starting at"), m_start);
    col->addLayout(place);
    m_playAlong = new QCheckBox(T("Also play the recording along, as the instrumental track"), this);
    m_playAlong->setToolTip(T("To check the notes against the voice; it replaces the current instrumental"));
    col->addWidget(m_playAlong);
    m_createBtn = new QPushButton(T("Create notes"), this);
    m_createBtn->setObjectName("primary");
    m_createBtn->setEnabled(false);
    connect(m_createBtn, &QPushButton::clicked, this, &ReferencePanel::createLayerRequested);
    col->addWidget(m_createBtn);
    auto* note = new QLabel(T("Nothing changes in the song until the notes are created, and Undo takes them back."), this);
    note->setObjectName("dim");
    note->setWordWrap(true);
    col->addWidget(note);
    col->addStretch(1);
    setTempo(m_bpm);
}

void ReferencePanel::setTempo(double bpm) {
    const bool changed = std::abs(bpm - m_bpm) > 1e-9;
    m_bpm = bpm;
    m_tempoInfo->setText(T("The notes fall on the grid of the song's tempo (%1 BPM): set it to the recording's first.")
                             .arg(QString::number(m_bpm, 'g', 5)));
    if (changed && !m_frq.f0.empty()) generate();
}

bool ReferencePanel::startAtPlayhead() const { return m_start->currentIndex() == 1; }
bool ReferencePanel::replaceActiveLayer() const { return m_destination->currentIndex() == 1; }
bool ReferencePanel::playAlong() const { return m_playAlong->isChecked(); }

QString ReferencePanel::lyrics() const {
    return m_lyrics->text();
}

void ReferencePanel::chooseFile() {
    const QString path = QFileDialog::getOpenFileName(this, T("Choose the reference recording"), QString(),
                                                      QStringLiteral("WAV (*.wav)"));
    if (path.isEmpty()) return;
    core::WavData wav;
    std::string error;
    if (!core::loadWavFile(path.toStdString(), wav, &error)) {
        m_fileLabel->setText(QString::fromStdString(error));
        return;
    }
    // The pitch track is read once per file; "Generate" only reads it with the current settings.
    m_frq = core::generateFrq(wav, 256);
    m_sampleRate = wav.sampleRate;
    const double seconds = m_sampleRate > 0 ? static_cast<double>(wav.samples.size()) / m_sampleRate : 0.0;
    m_path = path;
    m_fileLabel->setText(QFileInfo(path).fileName());
    m_fileInfo->setText(T("%1 s, %2 Hz").arg(QString::number(seconds, 'f', 1)).arg(m_sampleRate));
    m_preview->setPitch(m_frq, m_sampleRate);
    m_generated = false;
    m_createBtn->setEnabled(false);
    m_summary->clear();
    m_gapsNote->clear();
    if (!m_frq.f0.empty()) generate(); // read at once: the settings then fine-tune it
}

void ReferencePanel::generate() {
    core::ReferenceOptions options;
    options.sensitivityPct = m_sensitivity->value();
    options.smoothMs = m_smooth->value();
    options.quantizeTicks = m_quantize->currentData().toInt();
    options.minTicks = m_minNote->currentData().toInt();
    options.octaveShift = m_octave->value();
    m_result = core::extractReferenceNotes(m_frq, m_sampleRate, m_bpm, options);
    m_generated = true;
    m_preview->setNotes(m_result.notes, m_bpm);
    showResult();
}

void ReferencePanel::showResult() {
    const QString lyric = lyrics();
    const auto syllables = core::splitLyricSyllables(lyric.toStdString());
    const int notes = static_cast<int>(m_result.notes.size());
    const int missing = notes - static_cast<int>(syllables.size());
    m_summary->setText(T("Notes: %1 · Pitch points: %2 · Silent parts: %3 · Discarded: %4")
                           .arg(notes).arg(m_result.pitchPoints).arg(m_result.silentGaps).arg(m_result.discarded));
    if (lyric.isEmpty()) {
        m_gapsNote->setText(T("Write the lyric to give each note its syllable."));
    } else if (missing > 0) {
        m_gapsNote->setText(T("%1 notes have no syllable; they take \"a\".").arg(missing));
    } else if (missing < 0) {
        m_gapsNote->setText(T("%1 syllables have no note; they are not used.").arg(-missing));
    } else {
        m_gapsNote->setText(T("%1 syllables for %2 notes.").arg(syllables.size()).arg(notes));
    }
    m_createBtn->setEnabled(m_generated && notes > 0);
}

} // namespace utau::ui

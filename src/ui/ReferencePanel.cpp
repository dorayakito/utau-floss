// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/ReferencePanel.hpp"

#include "core/WavFile.hpp"
#include "ui/AppStyle.hpp"
#include "ui/Translator.hpp"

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

    auto* title = new QLabel(T("Reference"), this);
    title->setFont(uiFont(15, true));
    col->addWidget(title);

    // The recording: its name and length once it is read.
    auto* fileRow = new QHBoxLayout();
    m_fileLabel = new QLabel(T("No file chosen"), this);
    m_fileLabel->setObjectName("dim");
    m_fileLabel->setWordWrap(true);
    auto* chooseBtn = new QPushButton(T("Choose WAV..."), this);
    connect(chooseBtn, &QPushButton::clicked, this, &ReferencePanel::chooseFile);
    fileRow->addWidget(m_fileLabel, 1);
    fileRow->addWidget(chooseBtn);
    col->addLayout(fileRow);
    m_fileInfo = new QLabel(this);
    m_fileInfo->setObjectName("dim");
    col->addWidget(m_fileInfo);

    // How the pitch is read.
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
    form->addRow(T("Smooth"), m_smooth);

    m_quantize = new QComboBox(this);
    m_quantize->addItem(QStringLiteral("1/8"), kQuantize8);
    m_quantize->addItem(QStringLiteral("1/16"), kQuantize16);
    m_quantize->addItem(QStringLiteral("1/32"), kQuantize32);
    m_quantize->setCurrentIndex(1);
    form->addRow(T("Quantize"), m_quantize);

    m_minNote = new QComboBox(this);
    m_minNote->addItem(QStringLiteral("1/16"), kQuantize16);
    m_minNote->addItem(QStringLiteral("1/32"), kQuantize32);
    m_minNote->setCurrentIndex(1);
    form->addRow(T("Minimum note"), m_minNote);

    m_octave = new QSpinBox(this);
    m_octave->setRange(-2, 2);
    form->addRow(T("Octave"), m_octave);

    m_lyrics = new QLineEdit(this);
    m_lyrics->setPlaceholderText(QStringLiteral("さくらさくら"));
    m_lyrics->setToolTip(T("One syllable per note: words split by spaces, or one character each"));
    connect(m_lyrics, &QLineEdit::textChanged, this, [this]() {
        if (m_generated) showResult();
    });
    form->addRow(T("Lyrics"), m_lyrics);
    col->addLayout(form);

    m_generateBtn = new QPushButton(T("Generate"), this);
    m_generateBtn->setObjectName("primary");
    m_generateBtn->setEnabled(false);
    connect(m_generateBtn, &QPushButton::clicked, this, &ReferencePanel::generate);
    col->addWidget(m_generateBtn);

    m_summary = new QLabel(this);
    m_summary->setWordWrap(true);
    col->addWidget(m_summary);
    m_gapsNote = new QLabel(this);
    m_gapsNote->setObjectName("dim");
    m_gapsNote->setWordWrap(true);
    col->addWidget(m_gapsNote);

    col->addStretch(1);
    auto* destination = new QLabel(T("Destination: new layer \"Reference\""), this);
    destination->setObjectName("dim");
    col->addWidget(destination);
    m_createBtn = new QPushButton(T("Create layer"), this);
    m_createBtn->setEnabled(false);
    connect(m_createBtn, &QPushButton::clicked, this, &ReferencePanel::createLayerRequested);
    col->addWidget(m_createBtn);
    auto* note = new QLabel(T("Nothing changes in the song until the layer is created."), this);
    note->setObjectName("dim");
    note->setWordWrap(true);
    col->addWidget(note);
}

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
    m_fileLabel->setText(QFileInfo(path).fileName());
    m_fileInfo->setText(T("%1 s, %2 Hz").arg(QString::number(seconds, 'f', 1)).arg(m_sampleRate));
    m_generateBtn->setEnabled(!m_frq.f0.empty());
    m_generated = false;
    m_createBtn->setEnabled(false);
    m_summary->clear();
    m_gapsNote->clear();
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

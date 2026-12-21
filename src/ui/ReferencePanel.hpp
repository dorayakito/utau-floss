// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/FrqFile.hpp"
#include "core/ReferenceNotes.hpp"

#include <QWidget>

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;

namespace utau::ui {

/// The side panel of a reference recording: its pitch becomes the notes of a new layer. Nothing
/// changes in the song until the layer is created.
class ReferencePanel : public QWidget {
    Q_OBJECT
public:
    explicit ReferencePanel(QWidget* parent = nullptr);

    void setTempo(double bpm) { m_bpm = bpm; }

    /// The notes of the last "Gerar", and the lyric they take.
    const core::ReferenceResult& result() const { return m_result; }
    QString lyrics() const;

signals:
    void createLayerRequested();

private:
    void chooseFile();
    void generate();
    void showResult();

    core::FrqData m_frq;
    int m_sampleRate = 0;
    double m_bpm = 120.0;
    core::ReferenceResult m_result;
    bool m_generated = false;

    QLabel* m_fileLabel = nullptr;
    QLabel* m_fileInfo = nullptr;
    QSpinBox* m_sensitivity = nullptr;
    QDoubleSpinBox* m_smooth = nullptr;
    QComboBox* m_quantize = nullptr;
    QComboBox* m_minNote = nullptr;
    QSpinBox* m_octave = nullptr;
    QLineEdit* m_lyrics = nullptr;
    QPushButton* m_generateBtn = nullptr;
    QPushButton* m_createBtn = nullptr;
    QLabel* m_summary = nullptr;
    QLabel* m_gapsNote = nullptr;
};

} // namespace utau::ui

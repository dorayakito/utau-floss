// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// "Audio to notes": a sung recording becomes notes with its melody, on a layer of their own.
#pragma once

#include "core/FrqFile.hpp"
#include "core/ReferenceNotes.hpp"

#include <QWidget>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;

namespace utau::ui {

class ReferencePreview;

class ReferencePanel : public QWidget {
    Q_OBJECT
public:
    explicit ReferencePanel(QWidget* parent = nullptr);

    void setTempo(double bpm);

    /// The notes of the last reading, and the lyric they take.
    const core::ReferenceResult& result() const { return m_result; }
    QString lyrics() const;
    QString path() const { return m_path; }
    bool startAtPlayhead() const;   ///< Else at the start of the song
    bool replaceActiveLayer() const; ///< Else on a new layer
    bool playAlong() const;          ///< The recording also becomes the instrumental track

signals:
    void createLayerRequested();

private:
    void chooseFile();
    void generate();
    void showResult();

    core::FrqData m_frq;
    int m_sampleRate = 0;
    double m_bpm = 120.0;
    QString m_path;
    core::ReferenceResult m_result;
    bool m_generated = false;

    QLabel* m_fileLabel = nullptr;
    QLabel* m_fileInfo = nullptr;
    QLabel* m_tempoInfo = nullptr;
    ReferencePreview* m_preview = nullptr;
    QSpinBox* m_sensitivity = nullptr;
    QDoubleSpinBox* m_smooth = nullptr;
    QComboBox* m_quantize = nullptr;
    QComboBox* m_minNote = nullptr;
    QSpinBox* m_octave = nullptr;
    QLineEdit* m_lyrics = nullptr;
    QComboBox* m_destination = nullptr;
    QComboBox* m_start = nullptr;
    QCheckBox* m_playAlong = nullptr;
    QPushButton* m_createBtn = nullptr;
    QLabel* m_summary = nullptr;
    QLabel* m_gapsNote = nullptr;
};

} // namespace utau::ui

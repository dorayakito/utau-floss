// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/formats/FrqFile.hpp"
#include "core/model/Models.hpp"
#include "core/formats/WavFile.hpp"

#include <QWidget>
#include <memory>

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;

namespace utau::ui {

class OtoWaveformWidget;

class OtoEditorWidget : public QWidget {
    Q_OBJECT

public:
    /// How the slice is played: as recorded, or through one of the resamplers at a pitch.
    enum PlayMode { PlayRaw = 0, PlayCurrent, PlayTainah, PlayBuiltin, PlayWorld4utau, PlayMacres };

    explicit OtoEditorWidget(QWidget* parent = nullptr);

    /// `frq`: the recording's .frq table (null: none yet); `frqOnDisk` says whether it came from a file.
    void setEntry(const core::OtoEntry& entry, std::shared_ptr<const core::WavData> wav,
                  std::shared_ptr<const core::FrqData> frq = nullptr, bool frqOnDisk = false);
    const core::OtoEntry& entry() const { return m_entry; }

    void audition(); ///< Plays the slice being edited

signals:
    void entryChanged(const core::OtoEntry& updated);
    void auditionRequested(const core::OtoEntry& entry, int playMode, int noteNum);
    void saveRequested();
    /// The .frq table was edited (drawn, fixed); `save` asks for it to be written next to the WAV.
    void frqEdited(const core::OtoEntry& entry, const core::FrqData& frq, bool save);

private slots:
    void onSpinEdited();

private:
    void syncControls();
    void syncFrqButtons();

    core::OtoEntry m_entry;
    std::shared_ptr<const core::WavData> m_wav;

    OtoWaveformWidget* m_waveform = nullptr;
    QLabel* m_fileLabel = nullptr;
    QLineEdit* m_aliasEdit = nullptr;
    QDoubleSpinBox* m_offsetSpin = nullptr;
    QDoubleSpinBox* m_consonantSpin = nullptr;
    QDoubleSpinBox* m_cutoffSpin = nullptr;
    QDoubleSpinBox* m_preutterSpin = nullptr;
    QDoubleSpinBox* m_overlapSpin = nullptr;
    QPushButton* m_auditionBtn = nullptr;
    QPushButton* m_saveBtn = nullptr;
    QComboBox* m_playMode = nullptr;
    QComboBox* m_playNote = nullptr;
    QPushButton* m_frqShowBtn = nullptr;
    QPushButton* m_frqEditBtn = nullptr;
    QPushButton* m_frqFixBtn = nullptr;
    QPushButton* m_frqUndoBtn = nullptr;
    QPushButton* m_frqSaveBtn = nullptr;
    QLabel* m_frqState = nullptr;

    bool m_updating = false;
};

} // namespace utau::ui

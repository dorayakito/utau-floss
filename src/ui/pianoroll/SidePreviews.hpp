// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// Small drawings of the side panel: the vibrato of a note, an oto entry over its sample, and the
// notes a reference recording turns into.
#pragma once

#include "core/formats/FrqFile.hpp"
#include "core/model/Models.hpp"
#include "core/formats/WavFile.hpp"

#include <QWidget>

#include <memory>
#include <optional>
#include <vector>

namespace utau::ui {

/// The pitch the vibrato adds over the note, with its fades, and the volume it links.
class VibratoPreview : public QWidget {
public:
    explicit VibratoPreview(QWidget* parent = nullptr);
    /// No note: an empty frame. `durSec` is how long the note lasts.
    void setNote(const std::optional<core::Note>& note, double durSec);
    QSize sizeHint() const override { return {300, 96}; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    std::optional<core::Note> m_note;
    double m_durSec = 1.0;
};

/// An oto.ini entry drawn over its sample: the parts cut away, the fixed consonant, and the
/// preutterance and overlap lines.
class OtoPreview : public QWidget {
public:
    explicit OtoPreview(QWidget* parent = nullptr);
    void setEntry(const std::optional<core::OtoEntry>& entry, std::shared_ptr<const core::WavData> wav);
    QSize sizeHint() const override { return {300, 88}; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    std::optional<core::OtoEntry> m_entry;
    std::shared_ptr<const core::WavData> m_wav;
    std::vector<float> m_peaks; ///< Highest level of each column, made once per entry
    int m_peakWidth = 0;
    double m_fromMs = 0.0, m_toMs = 0.0;
    void buildPeaks();
};

/// A reference recording as it is read: its pitch line, and the notes made from it.
class ReferencePreview : public QWidget {
public:
    explicit ReferencePreview(QWidget* parent = nullptr);
    void setPitch(const core::FrqData& frq, int sampleRate);
    void setNotes(const std::vector<core::Note>& notes, double bpm);
    QSize sizeHint() const override { return {300, 130}; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    std::vector<double> m_f0Midi; ///< Per frame, NaN where unvoiced
    double m_frameSec = 0.0;
    std::vector<core::Note> m_notes;
    double m_bpm = 120.0;
};

} // namespace utau::ui

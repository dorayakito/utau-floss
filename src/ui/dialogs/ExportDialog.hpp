// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/formats/WavFile.hpp"

#include "core/model/TempoMap.hpp"
#include <QColor>
#include <QDialog>
#include <QString>

#include <vector>

class QAbstractButton;
class QButtonGroup;
class QComboBox;
class QLabel;
class QLineEdit;
class QMouseEvent;
class QPaintEvent;
class QPushButton;

namespace utau::ui {

/// A layer as the export shows it.
struct ExportLayer {
    QString name;
    QColor color;
    double volume = 1.0;
    double pan = 0.0; ///< -1 (left) .. 0 .. +1 (right)
    bool muted = false;
    bool solo = false;
};

/// What the dialog knows about the song.
struct ExportInfo {
    QString projectName;
    std::vector<ExportLayer> layers;
    core::TempoMap tempo; ///< The project's tempo map: seconds and ticks, for the ruler and the range
    double wholeSec = 0.0;      ///< From the start to the end of the last note
    bool hasSelection = false;  ///< Some notes are selected
    double selectionStartSec = 0.0, selectionEndSec = 0.0;
    double cursorSec = 0.0;     ///< Where the playhead is
    QString folder;             ///< Where the files go, by default
    bool mp3Available = false;  ///< This build has the MP3 encoder
    bool ffmpegAvailable = false; ///< FFmpeg is installed in Features, or on this computer
    int layersWithEffects = 0;    ///< Layers that have effects (Layer Effects window)
};

/// What the person chose.
struct ExportRequest {
    enum class Scope { Mix, Stems };      ///< One file with everything, or one per layer
    enum class Range { Whole, Selection, FromCursor };
    enum class Format { Wav, Flac, Mp3, Ogg, M4a };

    Scope scope = Scope::Mix;
    std::vector<int> layers;              ///< Indexes of the layers that are checked
    bool respectMuteSolo = true;
    Range range = Range::Whole;
    Format format = Format::Wav;
    core::WavFormat wavFormat = core::WavFormat::Pcm24;
    int mp3Kbps = 256;
    bool stereo = true;
    bool normalize = false;
    double normalizeDb = -1.0;
    int tailMs = 500;
    bool layerEffects = true; ///< Each layer through its effects, as it is heard when playing
    bool reaperProject = false; ///< With the stems, a REAPER project that lays them out (and the instrumentals)
    QString folder;
    QString nameTemplate; ///< {projeto} and {camada}
};

/// Formats that FFmpeg writes (from a WAV of the song).
inline bool needsFfmpeg(ExportRequest::Format f) {
    return f == ExportRequest::Format::Flac || f == ExportRequest::Format::Ogg || f == ExportRequest::Format::M4a;
}

/// File extension of a format, with the dot.
inline QString exportExtension(ExportRequest::Format f) {
    switch (f) {
    case ExportRequest::Format::Flac: return QStringLiteral(".flac");
    case ExportRequest::Format::Mp3: return QStringLiteral(".mp3");
    case ExportRequest::Format::Ogg: return QStringLiteral(".ogg");
    case ExportRequest::Format::M4a: return QStringLiteral(".m4a");
    case ExportRequest::Format::Wav: break;
    }
    return QStringLiteral(".wav");
}

/// The export options: which layers, the range, the format and where the files go.
class ExportDialog : public QDialog {
    Q_OBJECT
public:
    ExportDialog(const ExportInfo& info, QWidget* parent);

    ExportRequest request() const;

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;

private:
    void buildForPhone();                  ///< One column of the usual controls, instead of the painted window
    QString rangeText(const ExportRequest& r) const;
    void refresh();                        ///< Preview names and sizes, and the texts that depend on the choices
    QStringList outputNames(const ExportRequest& r) const;
    double rangeStartSec(ExportRequest::Range r) const;
    double rangeEndSec(ExportRequest::Range r) const;
    double estimateBytes(const ExportRequest& r) const;

    ExportInfo m_info;
    QButtonGroup* m_scope = nullptr;
    QButtonGroup* m_range = nullptr;
    QButtonGroup* m_format = nullptr;
    QButtonGroup* m_bits = nullptr;
    QButtonGroup* m_channels = nullptr;
    std::vector<QAbstractButton*> m_layerChecks;
    QAbstractButton* m_respect = nullptr;
    QAbstractButton* m_normalize = nullptr;
    QComboBox* m_normalizeDb = nullptr;
    QComboBox* m_tail = nullptr;
    QAbstractButton* m_effects = nullptr;
    QAbstractButton* m_reaper = nullptr;
    QLineEdit* m_folder = nullptr;
    QLineEdit* m_name = nullptr;
    QPushButton* m_chooseFolder = nullptr;
    QPushButton* m_cancel = nullptr;
    QPushButton* m_export = nullptr;
    QLabel* m_rangeText = nullptr;         ///< Only in the phone's window
    QLabel* m_filesText = nullptr;
};

} // namespace utau::ui

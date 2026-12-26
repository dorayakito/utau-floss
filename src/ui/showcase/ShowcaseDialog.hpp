// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// The showcase window: the song as a video for TikTok, Shorts or YouTube. A preview that plays,
// the choices beside it, and the export to MP4 through FFmpeg.

#include "ui/showcase/ShowcaseScene.hpp"

#include <QDialog>
#include <QWidget>

#include <memory>
#include <optional>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSlider;
class QSpinBox;
class QTimer;

namespace utau::audio {
class AudioPlayer;
}

namespace utau::ui {

/// Draws the scene at the size of the video's shape, centered, with black around it.
class ShowcasePreview : public QWidget {
    Q_OBJECT
public:
    ShowcasePreview(ShowcaseScene& scene, QWidget* parent = nullptr);
    void setTime(double seconds);
    QSize sizeHint() const override { return {420, 640}; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    ShowcaseScene& m_scene;
    double m_time = 0.0;
};

class ShowcaseDialog : public QDialog {
    Q_OBJECT
public:
    /// `ffmpeg`: the program, empty if it is not installed. `folder`: where the video is offered to go.
    /// `saved`: the project's choices; none: the last ones used.
    ShowcaseDialog(std::shared_ptr<const ShowcaseSource> source, audio::AudioPlayer& player, QString ffmpeg,
                   QString folder, const std::optional<ShowcaseStyle>& saved, QWidget* parent = nullptr);
    ~ShowcaseDialog() override;

    const ShowcaseStyle& style() const { return m_scene.style(); }

signals:
    void styleChanged(); ///< A choice, or a lyric, changed: the project is to be saved

protected:
    void keyPressEvent(QKeyEvent* event) override;
    void reject() override;

private:
    QWidget* buildControls();
    void readStyle();      ///< From the controls into the scene, and kept for next time
    void showLook(const ShowcaseStyle& s); ///< Puts the choices a theme makes into the controls
    void chooseColor(QColor& color, const QString& title);
    void editLyrics(); ///< The lyrics as the video shows them, note by note
    void seek(double seconds);
    void togglePlay();
    void stopPlay();
    void onTick();
    void exportVideo();
    /// Puts `s` in the scene. When it is a change made here, keeps it for new projects and says so.
    void applyStyle(const ShowcaseStyle& s);
    QString defaultSubtitle() const; ///< The singers
    double rangeStart() const;
    double rangeEnd() const;

    std::shared_ptr<const ShowcaseSource> m_src;
    audio::AudioPlayer& m_player;
    QString m_ffmpeg;
    QString m_folder;
    ShowcaseScene m_scene;
    ShowcasePreview* m_preview = nullptr;

    bool m_playing = false;
    double m_playFrom = 0.0;
    double m_time = 0.0;
    QTimer* m_timer = nullptr;
    QPushButton* m_playBtn = nullptr;
    QSlider* m_slider = nullptr;
    QLabel* m_timeLabel = nullptr;

    QComboBox* m_aspect = nullptr;
    QComboBox* m_resolution = nullptr;
    QComboBox* m_fps = nullptr;
    QDoubleSpinBox* m_from = nullptr;
    QDoubleSpinBox* m_to = nullptr;
    QLineEdit* m_title = nullptr;
    QLineEdit* m_subtitle = nullptr;
    QString m_backgroundPath;
    QLabel* m_backgroundLabel = nullptr;
    QSlider* m_blur = nullptr;
    QSlider* m_dim = nullptr;
    QCheckBox* m_portrait = nullptr;
    QString m_portraitPath;
    QLabel* m_portraitLabel = nullptr;
    QSlider* m_portraitSize = nullptr;
    QComboBox* m_portraitSide = nullptr;
    QCheckBox* m_portraitReact = nullptr;
    QCheckBox* m_roll = nullptr;
    QDoubleSpinBox* m_rollSeconds = nullptr;
    QCheckBox* m_lyrics = nullptr;
    QSlider* m_lyricSize = nullptr;
    QComboBox* m_lyricLayer = nullptr;
    QComboBox* m_visualizer = nullptr;
    QSpinBox* m_bars = nullptr;
    QCheckBox* m_particles = nullptr;
    QCheckBox* m_glow = nullptr;
    QCheckBox* m_progress = nullptr;

    QComboBox* m_theme = nullptr;
    QCheckBox* m_customColors = nullptr;
    QColor m_accentColor, m_secondColor, m_textColor;
    QPushButton* m_accentBtn = nullptr;
    QPushButton* m_secondBtn = nullptr;
    QPushButton* m_textBtn = nullptr;
    QComboBox* m_font = nullptr;
    QSlider* m_titleSize = nullptr;
    QCheckBox* m_outline = nullptr;
    QComboBox* m_lyricEffect = nullptr;
    QComboBox* m_particleShape = nullptr;
    QSlider* m_particleAmount = nullptr;
    QSlider* m_vignette = nullptr;
    QSlider* m_rollOpacity = nullptr;
    QSlider* m_noteRound = nullptr;
};

} // namespace utau::ui

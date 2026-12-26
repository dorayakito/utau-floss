// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// The showcase window: the song as a video for TikTok, Shorts or YouTube. A preview that plays,
// the choices beside it, and the export to MP4 through FFmpeg.

#include "ui/showcase/ShowcaseHistory.hpp"
#include "ui/showcase/ShowcaseScene.hpp"

#include <QDialog>
#include <QWidget>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QGroupBox;
class QLineEdit;
class QMouseEvent;
class QPushButton;
class QSlider;
class QSpinBox;
class QTimer;

namespace utau::audio {
class AudioPlayer;
}

namespace utau::ui {

/// Draws the scene at the size of the video's shape, centered, with black around it. A layer is picked and
/// dragged here, where it shows.
class ShowcasePreview : public QWidget {
    Q_OBJECT
public:
    ShowcasePreview(ShowcaseScene& scene, QWidget* parent = nullptr);
    void setTime(double seconds);
    void setSelected(int index); ///< The layer outlined, -1 for none; the outline is not in the video
    QSize sizeHint() const override { return {420, 640}; }

signals:
    void layerPicked(int index);
    void layerMoved(int index, double offsetX, double offsetY); ///< In % of the frame

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    QPointF toFrame(const QPointF& widget) const;
    int layerAt(const QPointF& frame) const; ///< The one on top that shows at the time, -1 for none

    ShowcaseScene& m_scene;
    double m_time = 0.0;
    QPointF m_origin; ///< Of the frame on the widget
    double m_scale = 1.0;
    int m_selected = -1;
    int m_drag = -1;
    QPointF m_grab;      ///< In the frame, where the drag began
    QPointF m_grabStart; ///< The layer's offset then, in %
};

/// The layers as rows, the front one on top, the time along: each one's bar is where it shows. Click the dot to
/// hide it, drag the bar to move it, its ends to trim it, and click the ruler to go to a second.
class ShowcaseTimeline : public QWidget {
    Q_OBJECT
public:
    explicit ShowcaseTimeline(QWidget* parent = nullptr);
    /// `selected`: index in `layers`, -1 for none.
    void setLayers(const std::vector<ShowcaseLayer>& layers, double duration, int selected);
    void setTime(double seconds);

signals:
    void selected(int index);                     ///< Index in the stack
    void shownToggled(int index);
    void timingChanged(int index, double start, double end); ///< End 0: until the end of the video
    void seekRequested(double seconds);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    enum class Drag { None, Move, Start, End };
    int stackIndexAt(double y) const; ///< -1 for none
    double secondsAt(double x) const;
    double xAt(double seconds) const;
    QRectF barOf(const ShowcaseLayer& layer, int row) const;

    std::vector<ShowcaseLayer> m_layers;
    double m_duration = 1.0;
    double m_time = 0.0;
    int m_selected = -1;
    Drag m_drag = Drag::None;
    int m_dragIndex = -1;
    double m_grabSeconds = 0.0;
    double m_origStart = 0.0, m_origEnd = 0.0; ///< Of the layer when the drag began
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
    /// Of every control here: Ctrl+Z is the window's, not the text box's; each press of the mouse starts a step.
    bool eventFilter(QObject* watched, QEvent* event) override;
    void reject() override;

private:
    QWidget* buildControls();
    QWidget* buildLayers();
    void readStyle();      ///< From the controls into the scene, and kept for next time
    void undo();
    void redo();
    void commitStep(); ///< What changed until now is one step to undo
    void showHistory(); ///< Whether there is something to undo and redo, in their buttons
    void restoreStyle(const ShowcaseStyle& s); ///< Puts `s` in the controls and in the scene
    void showLook(const ShowcaseStyle& s); ///< Puts the choices a theme makes into the controls
    /// The theme stays chosen while its choices do; a change of any of them makes it the user's own.
    void keepTheme(ShowcaseStyle& s);
    /// Changes layer `index` of the stack in the scene, and shows the change everywhere.
    void changeLayer(int index, const std::function<void(ShowcaseLayer&)>& edit);
    void selectLayer(int index);
    void refreshLayers(); ///< The timeline and the choices of the selected layer, from the scene
    void showLayer();     ///< The choices of the selected layer in their controls
    void addLayer(ShowcaseLayer layer);
    void moveLayer(int delta);
    void removeLayer();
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
    QTimer* m_saveTimer = nullptr; ///< Keeps the choices for new projects once they stop changing
    ShowcaseHistory m_history;
    QTimer* m_stepTimer = nullptr; ///< Typing and the wheel make a step once they stop
    QPushButton* m_undoBtn = nullptr;
    QPushButton* m_redoBtn = nullptr;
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
    QString m_portraitPath;
    QLabel* m_portraitLabel = nullptr;
    QSlider* m_portraitSize = nullptr;
    QComboBox* m_portraitSide = nullptr;
    QCheckBox* m_portraitReact = nullptr;
    QDoubleSpinBox* m_rollSeconds = nullptr;
    QSlider* m_lyricSize = nullptr;
    QComboBox* m_lyricLayer = nullptr;
    QComboBox* m_visualizer = nullptr;
    QSpinBox* m_bars = nullptr;
    QCheckBox* m_glow = nullptr;

    // The layers: the stack in the timeline, and the choices of the selected one.
    ShowcaseTimeline* m_timeline = nullptr;
    int m_selected = -1; ///< Index in the stack, -1 for none
    QGroupBox* m_layerBox = nullptr;
    QLineEdit* m_layerName = nullptr;
    QCheckBox* m_layerLocked = nullptr;
    QDoubleSpinBox* m_layerStart = nullptr;
    QDoubleSpinBox* m_layerEnd = nullptr;
    QSlider* m_layerOpacity = nullptr;
    QSpinBox* m_layerScale = nullptr;
    QDoubleSpinBox* m_layerX = nullptr;
    QDoubleSpinBox* m_layerY = nullptr;
    QLineEdit* m_layerText = nullptr;
    QPushButton* m_layerColor = nullptr;
    QPushButton* m_layerVideoColor = nullptr;
    QPushButton* m_layerImage = nullptr;
    QPushButton* m_layerReset = nullptr;
    QPushButton* m_addText = nullptr;
    QPushButton* m_addImage = nullptr;
    QPushButton* m_removeLayer = nullptr;
    QPushButton* m_forward = nullptr;
    QPushButton* m_backward = nullptr;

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

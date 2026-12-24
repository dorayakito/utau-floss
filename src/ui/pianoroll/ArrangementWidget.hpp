// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QColor>
#include <QPixmap>
#include <QString>
#include <QWidget>

#include <cstdint>
#include <vector>

namespace utau::ui {

class PianoRollWidget;

/// The layers of the song, one row each, above the piano roll: which one is being edited, where each
/// one sings, and their mute and solo. A click on a row edits that layer. It takes the place of the
/// minimap when there is more than one layer, and moves the view as the minimap does.
class ArrangementWidget : public QWidget {
    Q_OBJECT

public:
    struct Span { int start = 0, length = 0, pitch = 0; };
    struct Layer {
        QString name;
        QColor color;
        std::vector<Span> notes; ///< Rests left out. Empty for the active layer: the piano roll has it
        bool muted = false, solo = false;
        QString voice; ///< Its own singer and phonemizer, for the tooltip; empty: the project's
        QString singer; ///< Name of the voicebank it sings with, under the layer's name
        QPixmap face;   ///< That voicebank's picture (null: none)
        int effects = 0; ///< Effects switched on in the layer: the FX button is lit when there are any
    };

    explicit ArrangementWidget(PianoRollWidget* roll, QWidget* parent = nullptr);

    void setLayers(std::vector<Layer> layers, int active);
    bool isDragging() const { return m_dragging; }
    /// Height chosen by dragging the bottom edge; 0: as many rows as there are layers, up to five.
    void setUserHeight(int px);
    /// Repaints if the view, the playhead or the notes moved enough to be seen.
    void syncWithRoll();

signals:
    void layerPicked(int index);
    void muteClicked(int index);
    void soloClicked(int index);
    void fxClicked(int index); ///< The FX button: the layer's effects window
    void renameRequested(int index);
    void menuRequested(int index, const QPoint& globalPos);
    /// The layer `from` was dragged by its name to the place of `to` (indices before the move).
    void layerMoved(int from, int to);
    /// Right click below the last layer.
    void emptyMenuRequested(const QPoint& globalPos);
    void userHeightChanged(int px); ///< The bottom edge was dragged (at the end of the drag)

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void leaveEvent(QEvent* event) override;
    bool event(QEvent* event) override;

private:
    enum class Part { None, Name, Fx, Mute, Solo, Notes };
    struct Hit { int row = -1; Part part = Part::None; bool operator==(const Hit&) const = default; };
    struct Look2 {
        std::uint64_t content = 0;
        int left = 0, right = 0, playhead = 0;
        bool operator==(const Look2&) const = default;
    };
    Hit hitTest(const QPointF& pos) const;
    QRectF rowRect(int row) const;
    QRectF buttonRect(int row, Part part) const;
    std::uint64_t contentRevision() const;
    double extent() const;
    double xOf(double tick, double extent) const;
    double tickAt(double x, double extent) const;
    Look2 currentLook() const;
    void clampScroll();
    void showActiveRow();
    void renderContent();
    void drawRow(QPainter& p, int row, double extent) const;

    PianoRollWidget* m_roll;
    std::vector<Layer> m_layers;
    int m_active = 0;
    std::uint64_t m_revision = 0;
    int m_scroll = 0; ///< Pixels, when there are more layers than rows
    Hit m_hover;
    QPixmap m_content; ///< Everything but the view box and the playhead: redrawn only when it changes
    std::uint64_t m_contentRevision = 0;
    Look2 m_look;
    int dropRow(double y) const;
    void applyHeight();
    bool onGrip(const QPointF& pos) const { return pos.y() >= height() - 5; }
    int m_userHeight = 0;
    bool m_resizing = false;
    double m_resizeFromY = 0.0;
    int m_resizeFromHeight = 0;
    bool m_dragging = false;
    int m_pressRow = -1;     ///< Name pressed: a drag from here moves the layer
    double m_pressY = 0.0;
    bool m_reordering = false;
    double m_reorderY = 0.0; ///< Where the dragged row is drawn
    double m_dragExtent = 0.0; ///< Scale held during a drag
    double m_dragTick = 0.0;   ///< Grabbed point, relative to the start of the view
};

} // namespace utau::ui

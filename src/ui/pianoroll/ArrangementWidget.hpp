// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "core/tools/Phrases.hpp"

#include <QColor>
#include <QPixmap>
#include <QString>
#include <QWidget>

#include <cstdint>
#include <functional>
#include <set>
#include <utility>
#include <vector>

namespace utau::ui {

class PianoRollWidget;

/// The song above the piano roll: a ruler, one row for each layer and one for each instrumental. A row's
/// header has its singer, phonemizer, volume, pan, FX, mute and solo. What a layer sings shows as blocks,
/// which are selected, moved in time and between layers, copied and deleted.
class ArrangementWidget : public QWidget {
    Q_OBJECT

public:
    struct Span { int start = 0, length = 0, pitch = 0, id = 0; };
    struct Layer {
        QString name;
        QColor color;
        std::vector<Span> notes; ///< Rests left out, by start. Empty for the active layer: the piano roll has it
        bool muted = false, solo = false;
        QString voice; ///< Its own singer and phonemizer, for the tooltip; empty: the project's
        QString singer; ///< Name of the voicebank it sings with, under the layer's name
        QPixmap face;   ///< That voicebank's picture (null: none)
        int effects = 0; ///< Effects switched on in the layer: the FX button is lit when there are any
        QString phonemizer; ///< The one it sings with, the project's when it has none
        double volume = 1.0, pan = 0.0;
    };

    explicit ArrangementWidget(PianoRollWidget* roll, QWidget* parent = nullptr);

    void setLayers(std::vector<Layer> layers, int active);
    bool isDragging() const { return m_drag == Drag::View; }
    /// Height chosen by dragging the bottom edge; 0: as many rows as there are, up to four.
    void setUserHeight(int px);
    /// Repaints if the view, the playhead or the notes moved enough to be seen.
    void syncWithRoll();
    /// Whether the selected blocks can be dropped `ticks` later and `layers` down.
    void setDropCheck(std::function<bool(const std::vector<core::NoteGroup>&, int ticks, int layers, bool copy)> check) {
        m_dropCheck = std::move(check);
    }
    /// Selects the blocks that hold these notes (where a move or a paste left them).
    void selectNotes(const std::vector<core::NoteGroup>& groups);
    /// The selected blocks, as the notes of each layer.
    std::vector<core::NoteGroup> selection() const;

signals:
    void layerPicked(int index);
    void muteClicked(int index);
    void soloClicked(int index);
    void fxClicked(int index); ///< The FX button: the layer's effects window
    void singerClicked(int index, const QPoint& globalPos);
    void phonemizerClicked(int index, const QPoint& globalPos);
    void volumeChanged(int index, double volume); ///< While it is dragged
    void panChanged(int index, double pan);
    void mixCommitted(); ///< The drag of a volume or pan ended
    void renameRequested(int index);
    void menuRequested(int index, const QPoint& globalPos);
    /// The layer `from` was dragged by its name to the place of `to` (indices before the move).
    void layerMoved(int from, int to);
    /// Right click below the last row.
    void emptyMenuRequested(const QPoint& globalPos);
    void userHeightChanged(int px); ///< The bottom edge was dragged (at the end of the drag)
    void backingMuteClicked(int index);
    void backingFxClicked(int index);
    void blocksPressed(); ///< Before a drag or a key acts on blocks: the notes of the piano roll are taken in
    void blocksMoved(const std::vector<utau::core::NoteGroup>& blocks, int ticks, int layers, bool copy);
    void blocksDeleted(const std::vector<utau::core::NoteGroup>& blocks);
    void blocksCopied(const std::vector<utau::core::NoteGroup>& blocks);
    void pasteRequested();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    bool event(QEvent* event) override;

private:
    enum class Part { None, Ruler, Name, Fx, Mute, Solo, Singer, Phonemizer, Volume, Pan, Notes,
                      BackingName, BackingFx, BackingMute, BackingVolume, BackingWave };
    enum class Drag { None, View, Height, Reorder, Block, Volume, Pan, BackingOffset, BackingVolume, Loop };
    struct Hit { int row = -1; Part part = Part::None; bool operator==(const Hit&) const = default; };
    struct Block { int from = 0, to = 0; std::vector<int> ids; };
    struct Look2 {
        std::uint64_t content = 0;
        int left = 0, right = 0, playhead = 0;
        bool operator==(const Look2&) const = default;
    };

    int layerCount() const { return static_cast<int>(m_layers.size()); }
    int rowCount() const;
    bool wide() const;
    int rowPx() const;
    bool tall() const;
    double headerWidth() const;
    Hit hitTest(const QPointF& pos) const;
    QRectF rowRect(int row) const;
    QRectF partRect(int row, Part part) const;
    double extent() const; ///< Ticks of the whole song
    double viewFrom() const;
    double viewSpan() const;
    double xOf(double tick) const;
    double tickAt(double x) const;
    void zoomTo(double from, double span);
    std::uint64_t contentRevision() const;
    Look2 currentLook() const;
    void clampScroll();
    void showActiveRow();
    void applyHeight();
    bool onGrip(const QPointF& pos) const { return pos.y() >= height() - 5; }
    int rowAt(double y) const; ///< Layer row under `y`, kept inside the layers

    std::vector<Span> spansOf(int layer) const;
    std::vector<Block> blocksOf(int layer) const;
    /// Index in blocksOf(layer) of the block under `x`, or -1.
    int blockAt(int layer, double x) const;
    void moveBlockDrag(const QPointF& pos, Qt::KeyboardModifiers modifiers);

    void renderContent();
    void drawRuler(QPainter& p) const;
    void drawRow(QPainter& p, int row) const;
    void drawHeader(QPainter& p, int row) const;
    void drawNotes(QPainter& p, int row) const;
    void drawBackingRow(QPainter& p, int row) const;
    void drawSlider(QPainter& p, const QRectF& r, double filled, bool centered, const QString& text) const;
    void drawDropPreview(QPainter& p) const;

    PianoRollWidget* m_roll;
    std::function<bool(const std::vector<core::NoteGroup>&, int, int, bool)> m_dropCheck;
    std::vector<Layer> m_layers;
    int m_active = 0;
    std::uint64_t m_revision = 0;
    int m_scroll = 0; ///< Pixels, when there are more rows than fit
    double m_from = 0.0, m_span = 0.0; ///< Zoomed stretch; span 0: the whole song
    int m_lastPlayhead = 0;
    Hit m_hover;
    QPixmap m_content; ///< Everything but the view box and the playhead: redrawn only when it changes
    std::uint64_t m_contentRevision = 0;
    Look2 m_look;
    int m_userHeight = 0;

    Drag m_drag = Drag::None;
    Hit m_press;
    QPointF m_pressPos;
    double m_pressValue = 0.0; ///< Height, volume, pan or offset when pressed
    double m_heldExtent = 0.0; ///< Scale held during a drag (0: not held)
    double m_dragTick = 0.0;   ///< Grabbed point, relative to the start of the view, or the loop's anchor
    bool m_moved = false;      ///< The pointer left where it was pressed
    double m_reorderY = 0.0;   ///< Where the dragged row is drawn

    std::set<std::pair<int, int>> m_selected; ///< Blocks, by layer and first note
    std::pair<int, int> m_clickBlock{-1, -1}; ///< Selected if the view is not dragged after all
    int m_dropTicks = 0, m_dropLayers = 0;
    bool m_dropCopy = false, m_dropFits = false;
};

} // namespace utau::ui

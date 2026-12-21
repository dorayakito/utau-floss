// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QPixmap>
#include <QWidget>

#include <array>
#include <cstdint>

namespace utau::ui {

class PianoRollWidget;

/// Overview of the whole arrangement above the piano roll: the notes of every visible layer, the
/// part on screen and the playhead. Click or drag to move the view; drag its sides to zoom.
class MinimapWidget : public QWidget {
    Q_OBJECT

public:
    explicit MinimapWidget(PianoRollWidget* roll, QWidget* parent = nullptr);

    /// True while the view is being moved from here (playback must not pull it back meanwhile).
    bool isDragging() const { return m_drag != Drag::None; }
    void setMapHeight(int height);
    /// Repaints the map if the view, the playhead or the notes moved enough to be seen.
    void syncWithRoll();

signals:
    void heightChosen(int height);
    void hideRequested();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;

private:
    enum class Drag { None, Move, LeftEdge, RightEdge };

    /// What the map shows.
    struct State {
        std::uint64_t content = 0;
        int playhead = 0;
        double extent = 0.0, start = 0.0, end = 0.0, top = 0.0, bottom = 0.0;
    };
    /// The same in half pixels: a long song moves less than that per frame.
    struct Look {
        std::uint64_t content = 0;
        double extent = 0.0;
        std::array<int, 5> marks{};
        bool operator==(const Look&) const = default;
    };
    State readState() const;
    Look lookOf(const State& s) const;
    /// Pitch range that holds the notes and the view. True if it changed.
    bool fitPitchRange(const State& s);
    void renderContent(const State& s);
    QRectF viewBox(const State& s) const;
    Drag hitTest(const QPointF& pos, const State& s) const;
    double tickAt(double x, double extent) const;
    double pitchAt(double y) const;
    double xOf(double tick, double extent) const;
    double yOf(double pitch) const;

    PianoRollWidget* m_roll;
    Look m_look;                  ///< Painted, or about to be
    QPixmap m_content, m_lit;     ///< Notes, outside and inside the view: redrawn only when they change
    State m_contentState;
    double m_highPitch = 84.0;    ///< Pitch range shown
    double m_lowPitch = 48.0;
    Drag m_drag = Drag::None;
    QPointF m_pressPos;
    double m_dragExtent = 0.0;    ///< Scale held during a drag
    double m_dragTick = 0.0;      ///< Grabbed point, relative to the start of the view
    double m_dragPitch = 0.0;     ///< Grabbed point, relative to the top of the view
    bool m_dragVertical = false;
};

} // namespace utau::ui

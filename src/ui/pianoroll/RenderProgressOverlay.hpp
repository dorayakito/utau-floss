// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QElapsedTimer>
#include <QString>
#include <QTimer>
#include <QWidget>

/// Floating panel shown while notes are resampled, with the brushed metal look of the toolbar: a
/// polished bar in the theme's accent, the share done, the note being rendered, how many are left
/// and about how long it will take.
class RenderProgressOverlay : public QWidget {
    Q_OBJECT
public:
    explicit RenderProgressOverlay(QWidget* parent);

    void setProgress(const QString& alias, int done, int total);
    /// Instead of the notes: that Wine is opening, with a bar that only moves.
    void setWaiting(bool waiting);
    /// Places the panel at the top centre of `host` (in `host`'s coordinates).
    void placeAtTopCenter(QWidget* host, const QRect& area);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    QRect closeRect() const;
    QString remainingText() const;

    QString m_alias;
    int m_done = 0;
    int m_total = 0;
    int m_startDone = 0;     ///< Notes already done when the clock started
    QElapsedTimer m_clock;   ///< Since this render began, for the time left
    QTimer m_sheen;          ///< Moves the shine along the bar while notes are left
    double m_sheenAt = 0.0;  ///< 0..1, where the shine is
    bool m_waiting = false;
    bool m_closeHover = false;
};

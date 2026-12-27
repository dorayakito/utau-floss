// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// Controls of the effect editors: a knob that shows its value and unit, a row of choices, the 31-band
// EQ's graph, and level and reduction meters. Painted with the theme's colors and the effect's own.
#pragma once

#include "ui/app/PhoneSupport.hpp"
#include "audio/fx/Effect.hpp"

#include <QColor>
#include <QWidget>

#include <array>
#include <vector>

namespace utau::ui::fx {

/// The colour of each built-in effect (and of VST3 plugins), for its card and controls.
QColor effectColor(const std::string& kind);
/// "2.4 s", "350 ms", "1.2 kHz", "-6.0 dB", "4.0:1", "45%".
QString formatValue(double value, const audio::fx::ParamInfo& info);

class FxKnob : public QWidget {
    Q_OBJECT

public:
    FxKnob(const audio::fx::ParamInfo& info, QColor accent, QWidget* parent = nullptr);
    void setValue(double value, bool notify = false);
    double value() const { return m_value; }
    QSize sizeHint() const override { return {70, 92}; }
    QSize minimumSizeHint() const override { return {62, 84}; }

signals:
    void valueChanged(double value);
    void editFinished();

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void enterEvent(QEnterEvent*) override;
    void leaveEvent(QEvent*) override;

private:
    double toPos(double value) const;
    double fromPos(double pos) const;
    void setPos(double pos);

    audio::fx::ParamInfo m_info;
    QColor m_accent;
    double m_value = 0.0;
    double m_dragPos = 0.0;
    double m_lastY = 0.0;
    bool m_dragging = false, m_hover = false;
};

/// A small row of segments for a parameter with choices ("Tape | Tube | Clip").
class FxChoice : public QWidget {
    Q_OBJECT

public:
    FxChoice(const audio::fx::ParamInfo& info, QColor accent, QWidget* parent = nullptr);
    void setValue(int index);
    QSize sizeHint() const override;

signals:
    void valueChanged(double value);
    void editFinished();

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;

private:
    QRectF segment(int i) const;
    audio::fx::ParamInfo m_info;
    QColor m_accent;
    int m_index = 0;
    bool m_compact = false; ///< Many choices: a single field that cycles and drops a menu
};

/// The 31-band graphic EQ: drag across the bands to draw the curve; double-click a band resets it.
class EqGraph : public QWidget {
    Q_OBJECT

public:
    explicit EqGraph(QColor accent, QWidget* parent = nullptr);
    void setGain(int band, double db);
    double gain(int band) const { return m_gain[static_cast<size_t>(band)]; }
    QSize sizeHint() const override { return {620, 230}; }
    QSize minimumSizeHint() const override { return phoneUi() ? QSize(240, 220) : QSize(420, 170); }

signals:
    void gainChanged(int band, double db);
    void editFinished();

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void contextMenuEvent(QContextMenuEvent*) override;
    void leaveEvent(QEvent*) override;

private:
    QRectF plot() const;
    double xOfFreq(double hz) const;
    double yOfDb(double db) const;
    int bandAt(double x) const;
    void paintAt(const QPointF& p);
    /// The response of the bands together, in dB, at `hz` (the same filters the effect runs).
    double responseDb(double hz) const;

    QColor m_accent;
    std::array<double, 31> m_gain{};
    std::array<double, 31> m_gainBefore{}; ///< At the press: a finger that rests opens the menu, and draws nothing
    int m_hoverBand = -1;
    int m_lastBand = -1;
    bool m_drawing = false;
};

/// A vertical meter: level (green to red) or reduction (from the top, in the accent).
class FxMeter : public QWidget {
    Q_OBJECT

public:
    enum class Kind { Level, Reduction, Cents };
    FxMeter(Kind kind, QString label, QColor accent, QWidget* parent = nullptr);
    void setValue(float value); ///< Level: linear peak; reduction: dB; cents: -50..50
    QSize sizeHint() const override { return {kind() == Kind::Cents ? 120 : minimumWidth(), 120}; }
    Kind kind() const { return m_kind; }

protected:
    void paintEvent(QPaintEvent*) override;

private:
    Kind m_kind;
    QString m_label;
    QColor m_accent;
    float m_value = 0.0f, m_shown = 0.0f, m_peak = 0.0f;
    int m_peakHold = 0;
};

} // namespace utau::ui::fx

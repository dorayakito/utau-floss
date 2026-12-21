// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QWidget>

class QDoubleSpinBox;
class QLabel;
class QPushButton;
class QSpinBox;

namespace utau::ui {

class PianoRollWidget;

/// The selected point of a pitch curve: its time, its height and its curve. Changing a value moves
/// the point on the piano roll.
class PitchPointPanel : public QWidget {
    Q_OBJECT
public:
    explicit PitchPointPanel(QWidget* parent = nullptr);

    void setRoll(PianoRollWidget* roll) { m_roll = roll; }
    /// Shows the point; with no point, says how to select one.
    void showPoint(int noteId, int idx);

private:
    void apply();

    PianoRollWidget* m_roll = nullptr;
    int m_noteId = -1;
    int m_idx = -1;
    QLabel* m_heading = nullptr;
    QLabel* m_position = nullptr;
    QDoubleSpinBox* m_time = nullptr;
    QSpinBox* m_height = nullptr;
    QPushButton* m_curveBtns[4] = {nullptr, nullptr, nullptr, nullptr};
    QLabel* m_empty = nullptr;
    QWidget* m_fields = nullptr;
};

} // namespace utau::ui

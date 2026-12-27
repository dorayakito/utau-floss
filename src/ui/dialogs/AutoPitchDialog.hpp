// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/tools/AutoPitch.hpp"

#include <QDialog>

#include <functional>

class QCheckBox;
class QComboBox;
class QGridLayout;
class QLabel;
class QPushButton;
class QSlider;

namespace utau::ui {

/// Shapes the curve AutoPitch predicted before it is applied. The owner previews every change on
/// the piano roll (shapeChanged), asks the model again when the take changes (takeChanged) and plays
/// it back (listenClicked).
class AutoPitchDialog : public QDialog {
    Q_OBJECT
public:
    /// `selectedCount`: notes selected in the piano roll, offered as the scope when there are any.
    explicit AutoPitchDialog(int selectedCount, QWidget* parent = nullptr);

    core::autopitch::Shape shape() const;
    bool onlySelected() const;
    void setPlaying(bool playing);
    core::autopitch::Take take() const;
    /// The take of the last applied run: what the model is asked for before the window opens.
    static core::autopitch::Take savedTake();
    void setTake(const core::autopitch::Take& take); ///< Without takeChanged
    void setDrawing(bool drawing); ///< The curve on the roll is not yet the one asked for: Apply waits
    void saveShape() const; ///< Remembered as the starting point of the next run, with the take

signals:
    void shapeChanged();
    void takeChanged();
    void listenClicked();

private:
    QSlider* addSlider(QGridLayout* grid, const QString& label, const QString& tip, int min, int max,
                       const std::function<QString(int)>& format, bool ofTake = false);
    void setShape(const core::autopitch::Shape& s);
    void onEdited();
    void onTakeEdited();
    void showVersion(int version);
    void syncVersion();
    void syncPreset();

    QComboBox* m_scope = nullptr;
    QComboBox* m_preset = nullptr;
    QSlider* m_amount = nullptr;
    QSlider* m_phraseStart = nullptr;
    QSlider* m_transitions = nullptr;
    QSlider* m_sustain = nullptr;
    QSlider* m_phraseEnd = nullptr;
    QSlider* m_smooth = nullptr;
    QSlider* m_limit = nullptr;
    QSlider* m_variation = nullptr;
    QSlider* m_speed = nullptr;
    QCheckBox* m_steadyTempo = nullptr;
    QLabel* m_versionLabel = nullptr;
    QPushButton* m_previousVersion = nullptr;
    QPushButton* m_listen = nullptr;
    QPushButton* m_apply = nullptr;
    int m_version = 1;
    bool m_drawing = false;
    bool m_updating = false;
};

} // namespace utau::ui

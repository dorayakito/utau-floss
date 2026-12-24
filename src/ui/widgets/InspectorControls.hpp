// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// Controls of the note inspector: the knobs with their boxes, a value that can be automatic and a pitch by name.
#pragma once

#include "ui/app/Translator.hpp"
#include "ui/widgets/KnobWidget.hpp"

#include <QDoubleSpinBox>
#include <QLabel>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>

#include <cmath>
#include <functional>
#include <optional>
#include <vector>

namespace utau::ui {

/// A knob with its name above and its spin box below. Dragging shows the value on the piano roll at once
/// (`preview`) and applies it on release, as one undo step (`commit`); wheel, keys and typing in the box
/// apply directly.
template <typename SpinT>
QWidget* makeKnob(const QString& name, SpinT* spin, int defaultValue, QWidget* parent,
                  const std::function<void()>& commit, const std::function<void()>& preview) {
    auto* cell = new QWidget(parent);
    auto* v = new QVBoxLayout(cell);
    v->setContentsMargins(0, 0, 0, 4);
    v->setSpacing(1);

    auto* knob = new KnobWidget(cell);
    knob->setRange(static_cast<int>(std::lround(spin->minimum())), static_cast<int>(std::lround(spin->maximum())));
    knob->setValue(static_cast<int>(std::lround(spin->value())));
    knob->setDefaultValue(defaultValue);
    knob->followEnabled(spin);
    knob->setToolTip(T("Drag up or down (Shift: finer). Double-click: default"));
    knob->setAccessibleName(name);
    spin->setAccessibleName(name);
    spin->setButtonSymbols(QAbstractSpinBox::NoButtons);
    spin->setAlignment(Qt::AlignCenter);
    spin->setMinimumWidth(54);
    spin->setMaximumWidth(76);
    auto* label = new QLabel(name, cell);
    v->addWidget(label, 0, Qt::AlignHCenter);
    v->addWidget(knob, 0, Qt::AlignHCenter);
    v->addWidget(spin, 0, Qt::AlignHCenter);

    QObject::connect(knob, &KnobWidget::valueChanged, [spin, knob, commit, preview](int value) {
        {
            QSignalBlocker block(spin);
            spin->setValue(value);
        }
        if (knob->isSliderDown()) preview();
        else commit();
    });
    QObject::connect(knob, &KnobWidget::sliderReleased, [commit]() { commit(); });
    QObject::connect(spin, &SpinT::valueChanged, [spin, knob]() {
        QSignalBlocker block(knob);
        knob->setValue(static_cast<int>(std::lround(spin->value())));
        knob->update();
    });
    return cell;
}

/// Knobs side by side, four to a row.
QWidget* makeKnobGrid(QWidget* parent, const std::vector<QWidget*>& knobs);

/// A value that can also be automatic: its minimum reads "Auto". Stepping goes from the automatic
/// value upwards, and from below zero back to automatic.
class AutoSpinBox : public QDoubleSpinBox {
public:
    explicit AutoSpinBox(QWidget* parent);
    void stepBy(int steps) override;
    StepEnabled stepEnabled() const override;
};

/// The pitch of a note by its name (C4, F#3); a MIDI number typed in is taken too.
class NoteNameSpinBox : public QSpinBox {
public:
    using QSpinBox::QSpinBox;
    /// The MIDI number of "C4", "F#3", "Bb2" or "60" (anything after a "(" is left out).
    static std::optional<int> parse(const QString& text);

protected:
    QString textFromValue(int value) const override;
    int valueFromText(const QString& text) const override;
    QValidator::State validate(QString& text, int&) const override;
};

} // namespace utau::ui

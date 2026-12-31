// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// Helpers of the piano roll painting, for its source files only.
#pragma once

#include <QColor>
#include <QPen>
#include <QString>
#include <array>
#include <cmath>

namespace utau::ui::paint {

inline QString noteName(int midiNote) {
    static constexpr std::array<const char*, 12> kNames = {
        "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
    };
    const int pc = ((midiNote % 12) + 12) % 12;
    const int octave = (midiNote / 12) - 1;
    return QString("%1%2").arg(kNames[pc]).arg(octave);
}

/// Under the line of a value.
inline QColor laneFill(QColor note) {
    note.setAlphaF(0.35f);
    return note;
}

} // namespace utau::ui::paint

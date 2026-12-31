// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// Sizes shared by the files of ArrangementWidget.
#pragma once

namespace utau::ui::arrangement {

inline constexpr int kRulerPx = 18;
inline constexpr int kRowPx = 28;      ///< One line: face, name, singer, FX, mute and solo
inline constexpr int kTallRowPx = 44;  ///< Dragged taller: phonemizer, volume and pan too
inline constexpr int kMaxRows = 3;     ///< More rows than this scroll
inline constexpr double kWideHeaderPx = 300.0;
inline constexpr double kNarrowHeaderPx = 208.0; ///< A narrow window keeps the singer, FX, mute and solo
inline constexpr double kRightPx = 6.0;

} // namespace utau::ui::arrangement

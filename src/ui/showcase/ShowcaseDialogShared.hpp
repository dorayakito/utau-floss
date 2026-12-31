// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// Helpers of the showcase window, for its source files only.
#pragma once

#include "ui/showcase/ShowcaseScene.hpp"
#include "ui/app/PhoneSupport.hpp"
#include "ui/app/Translator.hpp"
#include "core/tools/Showcase.hpp"
#include <QFileInfo>
#include <QProcess>
#include <QPushButton>
#include <QSlider>
#include <algorithm>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace utau::ui::dialog {

inline QString timeText(double seconds) {
    const int total = std::max(0, static_cast<int>(seconds));
    return QStringLiteral("%1:%2").arg(total / 60).arg(total % 60, 2, 10, QLatin1Char('0'));
}

/// FFmpeg runs without a console window on Windows.
inline void hideConsole(QProcess& process) {
#ifdef Q_OS_WIN
    process.setCreateProcessArgumentsModifier(
        [](QProcess::CreateProcessArguments* args) { args->flags |= CREATE_NO_WINDOW; });
#else
    (void)process;
#endif
}

inline QString kindLabel(LayerKind kind) {
    switch (kind) {
    case LayerKind::Background: return T("Background");
    case LayerKind::Particles: return T("Particles");
    case LayerKind::Vignette: return T("Dark corners");
    case LayerKind::Visualizer: return T("Visualizer");
    case LayerKind::Singer: return T("Singer");
    case LayerKind::PianoRoll: return T("Piano Roll");
    case LayerKind::Lyrics: return T("Lyrics");
    case LayerKind::Title: return T("Title");
    case LayerKind::Progress: return T("Progress bar");
    case LayerKind::Image: return T("Picture");
    case LayerKind::Text: return T("Text");
    }
    return {};
}

inline QString layerLabel(const ShowcaseLayer& layer) {
    if (!layer.name.isEmpty()) return layer.name;
    if (layer.kind == LayerKind::Text && !layer.text.isEmpty()) return layer.text;
    if (layer.kind == LayerKind::Image && !layer.path.isEmpty()) return QFileInfo(layer.path).completeBaseName();
    return kindLabel(layer.kind);
}

constexpr int kRuler = 22;

inline int rowHeight() { return phoneUi() ? 36 : 24; }

} // namespace utau::ui::dialog

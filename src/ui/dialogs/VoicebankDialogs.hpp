// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "audio/engine/VoicebankCache.hpp"
#include "core/model/Models.hpp"

#include <QPixmap>
#include <QWidget>

namespace utau::ui {

/// Opens the Voicebank Profile modal displaying character.txt metadata and readme.txt.
void showVoicebankProfileDialog(QWidget* parent,
                                const core::Voicebank& voicebank,
                                const QPixmap& fallbackIcon);

/// Opens the Voice Color Map: the voice colors (character.yaml) and their prefixes and suffixes per pitch
/// (prefix.map for the default one); saves them if accepted.
/// Returns true if the prefix map was saved/updated.
bool showPrefixMapDialog(QWidget* parent,
                         const core::Voicebank& voicebank,
                         audio::VoicebankCache& vbCache);

} // namespace utau::ui

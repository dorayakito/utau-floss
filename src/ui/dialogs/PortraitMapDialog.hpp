// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/model/Models.hpp"

#include <QWidget>

#include <string>
#include <vector>

namespace utau::ui {

/// Edits the voicebank's portraits.yaml: which icon and standing picture go with which voice colors,
/// prefixes and suffixes. Saves it and updates `voicebank` when accepted; returns true then.
/// Pictures chosen from outside the voicebank are copied into its portraits folder.
bool showPortraitMapDialog(QWidget* parent, core::Voicebank& voicebank, const std::vector<std::string>& voiceColors);

} // namespace utau::ui

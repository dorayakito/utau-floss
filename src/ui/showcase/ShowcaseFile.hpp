// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Where the showcase's choices are kept: in the project (.ufloss, "showcase"), or on this computer
// for the ones of a new project and for the lyrics of a .ust, which has no place for them.

#include "core/formats/JsonLite.hpp"
#include "core/model/Models.hpp"
#include "ui/showcase/ShowcaseScene.hpp"

#include <QString>

#include <string>
#include <vector>

class QSettings;

namespace utau::ui {

/// The showcase as a .ufloss keeps it (docs/ufloss-format.md); pictures inside `folder` are relative to it.
core::json::Value showcaseToJson(const ShowcaseStyle& style, const std::string& folder);
/// Fields that are missing or not valid take their defaults.
ShowcaseStyle showcaseFromJson(const core::json::Value& v, const std::string& folder);
/// The layers as a list (the "layers" of the showcase), and back. Pictures in `folder` are relative to it.
core::json::Value layersToJson(const std::vector<ShowcaseLayer>& layers, const std::string& folder);
std::vector<ShowcaseLayer> layersFromJson(const core::json::Value& list, const std::string& folder);

/// The lyrics edited for the project at `path`, kept on this computer; none for a project with no path.
ShowcaseLyricEdits loadLyricEdits(const QString& path, const core::Project& project);
void saveLyricEdits(const QString& path, const ShowcaseLyricEdits& edits);

/// Up to rc.4 the showcase and the .frq method were kept apart from the other preferences (only macOS
/// kept them at all): copies them from `old`, without replacing what is there. Done once.
void moveOldPreferences(const QSettings& old);

} // namespace utau::ui

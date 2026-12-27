// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// "Colors" tab of the settings: themes of the window and the piano roll, in the legacy UTAU / UTAU Colours format.

#include "core/tools/ColorTheme.hpp"

#include <QWidget>

#include <map>
#include <vector>

class QCheckBox;
class QComboBox;
class QPushButton;
class QTimer;

namespace utau::ui {

/// User themes live in <app data>/utaucolours.ini (UTAU Colours theme list format).
std::vector<core::ColorTheme> loadUserColorThemes();
void saveUserColorThemes(const std::vector<core::ColorTheme>& themes);
/// Built-in themes followed by the user's; the first one is the default.
std::vector<core::ColorTheme> allColorThemes();
core::ColorTheme findColorTheme(const QString& name);
QString colorThemeTitle(const core::ColorTheme& theme); ///< As listed, in the language of the interface

class ColorThemeEditor : public QWidget {
    Q_OBJECT

public:
    ColorThemeEditor(const QString& activeTheme, QWidget* parent = nullptr);
    QString activeThemeName() const;
    /// Writes the user themes (call when the settings dialog is accepted).
    void commit() const;

signals:
    /// The theme under the mouse in the list, or the chosen one once the list closes or a color changes:
    /// shown at once as a preview. Nothing is saved; the settings dialog restores the saved theme on Cancel.
    void previewRequested(const utau::core::ColorTheme& theme, bool automatic);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    core::ColorTheme* current();
    core::ColorTheme* themeAt(int index); ///< nullptr for a heading
    void schedulePreview(int index);
    void rebuildCombo(const QString& select);
    void refreshSwatches();
    void editColor(const std::string& key);
    core::ColorTheme* editableCurrent(); ///< Copies a built-in theme before it is changed
    QString uniqueName(const QString& base) const;

    void onDuplicate();
    void onRename();
    void onDelete();
    void onImportList();
    void onExportList();
    void onImportSettingIni();
    void onApplyToSettingIni();

    std::vector<core::ColorTheme> m_themes; ///< built-ins first, then user themes
    QComboBox* m_combo = nullptr;
    QTimer* m_previewTimer = nullptr; ///< Waits a moment so sweeping the list does not restyle every row
    int m_previewIndex = -1;
    QPushButton* m_renameBtn = nullptr;
    QPushButton* m_deleteBtn = nullptr;
    std::map<std::string, QPushButton*> m_swatches;
};

} // namespace utau::ui

// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// The effects of a layer: the chain as cards (drag to reorder, power to bypass, x to remove), the
// selected effect's editor beside it, and a menu that adds the built-in effects and the VST3 plugins
// found in the registered folders.
#pragma once

#include "audio/fx/EffectChain.hpp"
#include "core/model/Models.hpp"

#include <QPointer>
#include <QWidget>

#include <memory>
#include <vector>

class QLabel;
class QListWidget;
class QPushButton;
class QBoxLayout;
class QStackedWidget;

namespace utau::ui::fx {

class Vst3Window;

class EffectsWindow : public QWidget {
    Q_OBJECT

public:
    explicit EffectsWindow(QWidget* parent = nullptr);
    ~EffectsWindow() override;

    /// Shows the effects of layer `trackIndex`; `chain` is what plays (meters, plugin editors).
    /// `errors`: why a slot's plugin could not be loaded, by slot.
    void showTrack(int trackIndex, const core::Track& track, std::shared_ptr<audio::fx::EffectChain> chain,
                   const std::vector<QString>& errors);
    int trackIndex() const { return m_track; }
    /// Closes the plugins' own windows (before the plugins go away).
    void closePluginWindows();

signals:
    /// Effects added, removed, moved or bypassed. `structural`: not only bypass.
    void slotsChanged(int track, const std::vector<core::EffectSlot>& effects, bool structural);
    void paramChanged(int track, int slot, const QString& id, double value);
    void editFinished(int track);
    /// A VST3 changed its values (in its own window or the generic editor).
    void pluginEdited(int track, int slot);
    void foldersRequested();

protected:
    void resizeEvent(QResizeEvent*) override;

private:
    /// On a phone: the chain above the controls, or beside them when it is turned.
    void fitPhone();
    void rebuildList();
    void selectSlot(int index);
    void buildAddMenu();
    void addEffect(const core::EffectSlot& slot);
    void removeSlot(int index);
    void toggleBypass(int index);
    void openPluginWindow(int index);
    void updateScanStatus();
    QString slotTitle(const core::EffectSlot& slot) const;
    QString slotSubtitle(const core::EffectSlot& slot) const;

    int m_track = -1;
    QString m_trackName;
    QColor m_trackColor;
    std::vector<core::EffectSlot> m_slots;
    std::vector<QString> m_errors;
    std::shared_ptr<audio::fx::EffectChain> m_chain;
    int m_selected = -1;

    QLabel* m_title = nullptr;
    QLabel* m_editorTitle = nullptr;
    QLabel* m_editorSubtitle = nullptr;
    QLabel* m_chainLabel = nullptr;
    QBoxLayout* m_body = nullptr;
    QListWidget* m_list = nullptr;
    QStackedWidget* m_editors = nullptr;
    QWidget* m_empty = nullptr;
    QWidget* m_editor = nullptr;
    QPushButton* m_add = nullptr;
    QLabel* m_scan = nullptr;
    std::vector<QPointer<Vst3Window>> m_pluginWindows;
};

} // namespace utau::ui::fx

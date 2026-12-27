// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// The editor of one effect: the built-in ones laid out by kind (the EQ's graph, the multiband's three
// columns, knobs for the rest, with meters), and for a VST3 its own window or, where that is not
// possible, a list of its values.
#pragma once

#include "audio/fx/Effect.hpp"
#include "core/model/Models.hpp"

#include <QPointer>
#include <QWidget>

#include <functional>
#include <map>

class QCloseEvent;
class QGridLayout;
class QLabel;
class QSlider;
class QTimer;

namespace Steinberg {
class IPlugView;
}

namespace utau::audio::vst3 {
class Plugin;
}

namespace utau::ui::fx {

class FxKnob;
class FxChoice;
class EqGraph;
class FxMeter;

class BuiltinEditor : public QWidget {
    Q_OBJECT

public:
    /// `live`: the effect that plays, for the meters (may be null).
    BuiltinEditor(const core::EffectSlot& slot, audio::fx::Effect* live, QWidget* parent = nullptr);
    /// Shows these values (undo, a preset) without sending them back.
    void showValues(const core::EffectSlot& slot);

signals:
    void paramChanged(const QString& id, double value);
    void editFinished();

private:
    void addControl(const audio::fx::ParamInfo& p, QWidget* parent, QGridLayout* grid, int row, int col);
    void pollMeters();

    std::string m_kind;
    QColor m_accent;
    audio::fx::Effect* m_live = nullptr;
    std::map<std::string, FxKnob*> m_knobs;
    std::map<std::string, FxChoice*> m_choices;
    EqGraph* m_eq = nullptr;
    FxMeter* m_in = nullptr;
    FxMeter* m_out = nullptr;
    FxMeter* m_reduction = nullptr;
    QTimer* m_meterTimer = nullptr;
};

/// The plugin's own editor, in a window of its own. Closes itself if the plugin has none.
class Vst3Window : public QWidget {
    Q_OBJECT

public:
    /// Null if the plugin has no editor this system can show (then use the generic one).
    static Vst3Window* open(audio::vst3::Plugin* plugin, const QString& title, QWidget* parent);
    ~Vst3Window() override;
    audio::vst3::Plugin* plugin() const { return m_plugin; }
    void resizeToPlugin(int w, int h);

protected:
    void closeEvent(QCloseEvent* e) override;

private:
    Vst3Window(audio::vst3::Plugin* plugin, QWidget* parent);
    audio::vst3::Plugin* m_plugin;
    Steinberg::IPlugView* m_view = nullptr;
    QWidget* m_host = nullptr;
    struct Frame;
    std::unique_ptr<Frame> m_frame;
};

/// Every value of a VST3 as a slider with its text: works everywhere, and lets values be found by name.
class Vst3GenericEditor : public QWidget {
    Q_OBJECT

public:
    Vst3GenericEditor(audio::vst3::Plugin* plugin, QColor accent, QWidget* parent = nullptr);
    /// Reads the values again (the plugin's own editor changed them).
    void refresh();

signals:
    void edited();

private:
    audio::vst3::Plugin* m_plugin;
    struct Row {
        std::uint32_t id;
        QSlider* slider;
        QLabel* value;
    };
    std::vector<Row> m_rows;
    bool m_refreshing = false;
};

/// What the effects window shows for a VST3 slot.
class Vst3Panel : public QWidget {
    Q_OBJECT

public:
    /// `plugin` null: it could not be loaded (`error` says why).
    Vst3Panel(const core::EffectSlot& slot, audio::vst3::Plugin* plugin, const QString& error, QWidget* parent = nullptr);
    void refresh();

signals:
    void openWindowRequested();
    void edited();

private:
    Vst3GenericEditor* m_generic = nullptr;
};

} // namespace utau::ui::fx

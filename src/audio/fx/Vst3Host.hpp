// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// VST3 effects on a layer: finding the plugins in the folders the user registered, loading one as an
// fx::Effect, its state saved in the project, and its own editor window.
//
// Threads: a plugin is loaded, switched on, edited and closed in the UI thread; process() and reset()
// run in the render thread. Values the plugin's editor changes reach the processor through a lock-free
// queue.
#pragma once

#include "audio/fx/Effect.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace Steinberg {
class IPlugView;
}

namespace utau::audio::vst3 {

struct PluginInfo {
    std::string path;     ///< The .vst3 bundle
    std::string classId;  ///< 32 hex digits
    std::string name;
    std::string vendor;
    std::string version;
    std::string subCategories; ///< "Fx|Reverb"
};

/// The folders where plugins are installed on this system.
std::vector<std::string> defaultFolders();
/// Every .vst3 bundle under these folders (not inside one another).
std::vector<std::string> findBundles(const std::vector<std::string>& folders);
/// Loads a bundle in this process and lists its effects. A broken plugin can crash here: the program
/// runs this in a child process of its own (see scanMain).
std::vector<PluginInfo> scanBundle(const std::string& path, std::string* error = nullptr);
/// The child process: prints scanBundle's result for `path` as lines; returns the exit code.
int scanMain(const std::string& path);
/// One line per plugin, as scanMain prints it, and back.
std::string toLine(const PluginInfo& info);
bool fromLine(const std::string& line, PluginInfo& info);

/// The kind of an effect slot that holds this plugin: "vst3:<bundle>#<class id>".
std::string kindOf(const PluginInfo& info);
bool isVst3Kind(const std::string& kind);
bool parseKind(const std::string& kind, std::string& path, std::string& classId);

struct ParamDesc {
    std::uint32_t id = 0;
    std::string title;
    std::string units;
    double defaultValue = 0.0; ///< Normalized, 0..1
    int steps = 0;             ///< 0: continuous; 1: on/off; n: n+1 values
    bool readOnly = false;
    bool hidden = false;
    bool bypass = false;
};

class Plugin final : public fx::Effect {
public:
    /// Loads and switches on the plugin a slot names, with its saved state. Null on failure.
    static std::unique_ptr<Plugin> load(const std::string& kind, const fx::Context& context,
                                        const std::string& stateBase64, std::string* error = nullptr);
    ~Plugin() override;

    void prepare(const fx::Context& context) override;
    void reset() override;
    void process(float* left, float* right, int frames) override;
    /// A plugin keeps its values in its state; this does nothing.
    void setParam(const std::string&, double) override {}
    double tailSeconds() const override;

    const std::string& name() const { return m_name; }
    /// Component and controller state, base64.
    std::string saveState() const;
    bool loadState(const std::string& base64);

    std::vector<ParamDesc> params() const;
    double paramValue(std::uint32_t id) const;
    std::string paramText(std::uint32_t id, double normalized) const;
    /// The generic editor turned a value (UI thread): the controller and processor both get it.
    void editParam(std::uint32_t id, double normalized);

    /// The plugin's own editor, or null. The caller attaches it and releases it.
    Steinberg::IPlugView* createView();
    /// UI thread: the plugin's editor finished changing a value.
    std::function<void()> onEdited;

    struct Impl;

private:
    Plugin();
    std::unique_ptr<Impl> m_impl;
    std::string m_name;
};

/// base64, for plugin states in the project file.
std::string toBase64(const std::string& bytes);
std::string fromBase64(const std::string& text);

} // namespace utau::audio::vst3

// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/fx/Vst3Host.hpp"

#include "pluginterfaces/base/funknownimpl.h"
#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstmessage.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"
#include "pluginterfaces/vst/vstspeaker.h"
#include "public.sdk/source/common/memorystream.h"
#include "public.sdk/source/vst/hosting/connectionproxy.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "public.sdk/source/vst/hosting/module.h"
#include "public.sdk/source/vst/hosting/parameterchanges.h"
#include "public.sdk/source/vst/hosting/processdata.h"
#include "public.sdk/source/vst/utility/stringconvert.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <map>
#include <mutex>
#include <sstream>

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace utau::audio::vst3 {

namespace {

/// The host as plugins see it. Made once, never freed: plugins may keep it until the program ends.
HostApplication& hostContext() {
    static auto* host = new HostApplication();
    return *host;
}

/// Loaded bundles. Never unloaded, not even when the program ends (the map is never destroyed):
/// unloading a module while a plugin from it lives, or while its editor still has a timer running,
/// crashes, and several plugins crash in their own exit code when it runs during the program's exit.
VST3::Hosting::Module::Ptr moduleFor(const std::string& path, std::string* error) {
    static auto* mutexPtr = new std::mutex;
    static auto* modulesPtr = new std::map<std::string, VST3::Hosting::Module::Ptr>;
    std::mutex& mutex = *mutexPtr;
    auto& modules = *modulesPtr;
    std::lock_guard lock(mutex);
    if (auto it = modules.find(path); it != modules.end()) return it->second;
    std::string err;
    auto module = VST3::Hosting::Module::create(path, err);
    if (!module) {
        if (error) *error = err.empty() ? "The plugin could not be loaded." : err;
        return nullptr;
    }
    modules[path] = module;
    return module;
}

bool isEffect(const VST3::Hosting::ClassInfo& info) {
    if (info.category() != kVstAudioEffectClass) return false;
    const std::string sub = info.subCategoriesString();
    // Instruments make sound of their own from notes: not something a voice goes through.
    return sub.find("Instrument") == std::string::npos || sub.find("Fx") != std::string::npos;
}

std::string clean(std::string s) {
    for (char& c : s) {
        if (c == '\t' || c == '\n' || c == '\r') c = ' ';
    }
    return s;
}

/// Tells the plugin's editor changes to the plugin. Lives as long as the plugin.
class ComponentHandler : public U::ImplementsNonDestroyable<U::Directly<IComponentHandler>> {
public:
    ParameterChangeTransfer* toProcessor = nullptr;
    std::function<void()>* onEdited = nullptr;
    int editing = 0;

    tresult PLUGIN_API beginEdit(ParamID) override {
        ++editing;
        return kResultOk;
    }
    tresult PLUGIN_API performEdit(ParamID id, ParamValue value) override {
        if (toProcessor) toProcessor->addChange(id, value, 0);
        // A value set without begin/end (some editors do): it is done at once.
        if (editing == 0 && onEdited && *onEdited) (*onEdited)();
        return kResultOk;
    }
    tresult PLUGIN_API endEdit(ParamID) override {
        editing = std::max(0, editing - 1);
        if (onEdited && *onEdited) (*onEdited)();
        return kResultOk;
    }
    tresult PLUGIN_API restartComponent(int32) override {
        // Values changed all at once (a preset): the state now differs from the project's.
        if (onEdited && *onEdited) (*onEdited)();
        return kResultOk;
    }
};

std::string streamBytes(const MemoryStream& s) { return std::string(s.getData(), static_cast<size_t>(s.getSize())); }

void putU32(std::string& out, uint32_t v) {
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<char>((v >> (8 * i)) & 0xFF));
}

bool getU32(const std::string& in, size_t& at, uint32_t& v) {
    if (at + 4 > in.size()) return false;
    v = 0;
    for (int i = 0; i < 4; ++i) v |= static_cast<uint32_t>(static_cast<unsigned char>(in[at + i])) << (8 * i);
    at += 4;
    return true;
}

} // namespace

// ---- Finding plugins ------------------------------------------------------------------------------

std::vector<std::string> defaultFolders() {
    std::vector<std::string> out;
#if defined(__APPLE__)
    out.push_back("/Library/Audio/Plug-Ins/VST3");
    if (const char* home = std::getenv("HOME")) out.push_back(std::string(home) + "/Library/Audio/Plug-Ins/VST3");
#elif defined(_WIN32)
    if (const char* common = std::getenv("CommonProgramFiles")) out.push_back(std::string(common) + "\\VST3");
    else out.push_back("C:\\Program Files\\Common Files\\VST3");
    if (const char* local = std::getenv("LOCALAPPDATA")) out.push_back(std::string(local) + "\\Programs\\Common\\VST3");
#else
    if (const char* home = std::getenv("HOME")) out.push_back(std::string(home) + "/.vst3");
    out.push_back("/usr/lib/vst3");
    out.push_back("/usr/local/lib/vst3");
#endif
    return out;
}

std::vector<std::string> findBundles(const std::vector<std::string>& folders) {
    namespace fs = std::filesystem;
    std::vector<std::string> out;
    for (const auto& folder : folders) {
        std::error_code ec;
        if (folder.empty() || !fs::is_directory(fs::path(folder), ec)) continue;
        fs::recursive_directory_iterator it(fs::path(folder), fs::directory_options::skip_permission_denied, ec), end;
        for (; !ec && it != end; it.increment(ec)) {
            const fs::path& p = it->path();
            std::string ext = p.extension().string();
            std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (ext != ".vst3") continue;
            out.push_back(p.string());
            if (it->is_directory(ec)) it.disable_recursion_pending(); // a bundle's insides are not plugins
        }
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

std::vector<PluginInfo> scanBundle(const std::string& path, std::string* error) {
    std::vector<PluginInfo> out;
    auto module = moduleFor(path, error);
    if (!module) return out;
    const auto& factory = module->getFactory();
    const std::string factoryVendor = factory.info().vendor();
    for (const auto& c : factory.classInfos()) {
        if (!isEffect(c)) continue;
        PluginInfo info;
        info.path = path;
        info.classId = c.ID().toString(false);
        info.name = clean(c.name());
        info.vendor = clean(c.vendor().empty() ? factoryVendor : c.vendor());
        info.version = clean(c.version());
        info.subCategories = clean(c.subCategoriesString());
        out.push_back(std::move(info));
    }
    if (out.empty() && error && error->empty()) *error = "No effects in this bundle.";
    return out;
}

int scanMain(const std::string& path) {
    std::string error;
    const auto list = scanBundle(path, &error);
    for (const auto& info : list) std::cout << toLine(info) << '\n';
    std::cout.flush();
    if (list.empty()) std::cerr << error << '\n';
    std::cerr.flush();
    // Out at once: no static destructors, no plugin exit code that might crash after the answer.
    std::_Exit(list.empty() ? 2 : 0);
}

std::string toLine(const PluginInfo& i) {
    return "VST3\t" + i.path + '\t' + i.classId + '\t' + i.name + '\t' + i.vendor + '\t' + i.version + '\t' + i.subCategories;
}

bool fromLine(const std::string& line, PluginInfo& info) {
    std::vector<std::string> f;
    std::stringstream ss(line);
    std::string part;
    while (std::getline(ss, part, '\t')) f.push_back(part);
    if (f.size() < 4 || f[0] != "VST3") return false;
    while (f.size() < 7) f.emplace_back();
    if (!f.back().empty() && f.back().back() == '\r') f.back().pop_back();
    info = {f[1], f[2], f[3], f[4], f[5], f[6]};
    return !info.path.empty() && info.classId.size() == 32;
}

std::string kindOf(const PluginInfo& info) { return "vst3:" + info.path + "#" + info.classId; }

bool isVst3Kind(const std::string& kind) { return kind.rfind("vst3:", 0) == 0; }

bool parseKind(const std::string& kind, std::string& path, std::string& classId) {
    if (!isVst3Kind(kind)) return false;
    const size_t hash = kind.rfind('#');
    if (hash == std::string::npos || hash < 5) return false;
    path = kind.substr(5, hash - 5);
    classId = kind.substr(hash + 1);
    return !path.empty() && classId.size() == 32;
}

// ---- A loaded plugin ------------------------------------------------------------------------------

struct Plugin::Impl {
    VST3::Hosting::Module::Ptr module;
    IPtr<IComponent> component;
    IPtr<IAudioProcessor> processor;
    IPtr<IEditController> controller;
    bool separateController = false;
    IPtr<ConnectionProxy> componentProxy, controllerProxy;
    ComponentHandler handler;

    fx::Context context;
    HostProcessData data;
    ProcessContext processContext{};
    ParameterChanges inChanges, outChanges;
    ParameterChangeTransfer toProcessor;
    int inChannels = 0, outChannels = 2;
    bool active = false;
    bool processing = false;

    ~Impl() {
        if (processor && processing) processor->setProcessing(false);
        if (component && active) component->setActive(false);
        data.unprepare();
        if (componentProxy) componentProxy->disconnect();
        if (controllerProxy) controllerProxy->disconnect();
        if (controller) controller->setComponentHandler(nullptr);
        if (controller && separateController) controller->terminate();
        if (component) component->terminate();
        controller = nullptr;
        processor = nullptr;
        component = nullptr;
    }

    /// The main stereo bus in and out; some effects take mono in.
    void setupBuses() {
        const int32 ins = component->getBusCount(kAudio, kInput);
        const int32 outs = component->getBusCount(kAudio, kOutput);
        std::vector<SpeakerArrangement> in(static_cast<size_t>(std::max(0, ins)), SpeakerArr::kEmpty);
        std::vector<SpeakerArrangement> out(static_cast<size_t>(std::max(0, outs)), SpeakerArr::kEmpty);
        for (size_t i = 0; i < in.size(); ++i) processor->getBusArrangement(kInput, static_cast<int32>(i), in[i]);
        for (size_t i = 0; i < out.size(); ++i) processor->getBusArrangement(kOutput, static_cast<int32>(i), out[i]);
        if (!in.empty()) in[0] = SpeakerArr::kStereo;
        if (!out.empty()) out[0] = SpeakerArr::kStereo;
        if (processor->setBusArrangements(in.data(), ins, out.data(), outs) != kResultOk && !in.empty()) {
            in[0] = SpeakerArr::kMono;
            processor->setBusArrangements(in.data(), ins, out.data(), outs);
        }
        if (ins > 0) component->activateBus(kAudio, kInput, 0, true);
        if (outs > 0) component->activateBus(kAudio, kOutput, 0, true);
        SpeakerArrangement a = 0;
        if (ins > 0 && processor->getBusArrangement(kInput, 0, a) == kResultOk) inChannels = SpeakerArr::getChannelCount(a);
        if (outs > 0 && processor->getBusArrangement(kOutput, 0, a) == kResultOk) outChannels = SpeakerArr::getChannelCount(a);
        if (outs == 0) outChannels = 0;
    }

    bool start(std::string* error) {
        ProcessSetup setup{kRealtime, kSample32, context.maxBlock, context.sampleRate};
        if (processor->canProcessSampleSize(kSample32) != kResultOk) {
            if (error) *error = "The plugin does not take 32-bit audio.";
            return false;
        }
        if (processor->setupProcessing(setup) != kResultOk) {
            if (error) *error = "The plugin refused the sample rate or block size.";
            return false;
        }
        if (component->setActive(true) != kResultOk) {
            if (error) *error = "The plugin could not be switched on.";
            return false;
        }
        active = true;
        data.prepare(*component, context.maxBlock, kSample32);
        data.processMode = kRealtime;
        data.processContext = &processContext;
        data.inputParameterChanges = &inChanges;
        data.outputParameterChanges = &outChanges;
        processContext.sampleRate = context.sampleRate;
        processContext.tempo = context.tempo;
        processContext.timeSigNumerator = 4;
        processContext.timeSigDenominator = 4;
        processContext.state = ProcessContext::kPlaying | ProcessContext::kTempoValid | ProcessContext::kTimeSigValid;
        processing = processor->setProcessing(true) == kResultOk || true; // kNotImplemented is fine too
        return true;
    }
};

Plugin::Plugin() : m_impl(std::make_unique<Impl>()) {}

Plugin::~Plugin() = default;

std::unique_ptr<Plugin> Plugin::load(const std::string& kind, const fx::Context& context, const std::string& stateBase64,
                                     std::string* error) {
    std::string path, cid;
    if (!parseKind(kind, path, cid)) {
        if (error) *error = "Not a VST3 effect.";
        return nullptr;
    }
    auto module = moduleFor(path, error);
    if (!module) return nullptr;
    const auto uid = VST3::UID::fromString(cid, false);
    if (!uid) {
        if (error) *error = "Bad plugin id.";
        return nullptr;
    }
    std::unique_ptr<Plugin> plugin(new Plugin());
    Impl& p = *plugin->m_impl;
    p.module = module;
    p.context = context;
    p.context.maxBlock = std::clamp(context.maxBlock, 32, 4096);
    const auto& factory = module->getFactory();
    for (const auto& c : factory.classInfos()) {
        if (c.ID() == *uid) plugin->m_name = c.name();
    }
    p.component = factory.createInstance<IComponent>(*uid);
    if (!p.component || p.component->initialize(&hostContext()) != kResultOk) {
        if (error) *error = "The plugin could not be created.";
        p.component = nullptr;
        return nullptr;
    }
    p.processor = U::cast<IAudioProcessor>(p.component);
    if (!p.processor) {
        if (error) *error = "The plugin does not process audio.";
        return nullptr;
    }
    // The editor part: the same object, or a second one the component names.
    p.controller = U::cast<IEditController>(p.component);
    if (!p.controller) {
        TUID controllerId;
        if (p.component->getControllerClassId(controllerId) == kResultOk) {
            p.controller = factory.createInstance<IEditController>(VST3::UID::fromTUID(controllerId));
            if (p.controller) {
                if (p.controller->initialize(&hostContext()) == kResultOk) p.separateController = true;
                else p.controller = nullptr;
            }
        }
    }
    if (p.controller && p.separateController) {
        auto componentPoint = U::cast<IConnectionPoint>(p.component);
        auto controllerPoint = U::cast<IConnectionPoint>(p.controller);
        if (componentPoint && controllerPoint) {
            p.componentProxy = owned(new ConnectionProxy(componentPoint));
            p.controllerProxy = owned(new ConnectionProxy(controllerPoint));
            p.componentProxy->connect(controllerPoint);
            p.controllerProxy->connect(componentPoint);
        }
    }
    p.toProcessor.setMaxParameters(4096);
    p.inChanges.setMaxParameters(1024);
    p.outChanges.setMaxParameters(1024);
    p.handler.toProcessor = &p.toProcessor;
    p.handler.onEdited = &plugin->onEdited;
    if (p.controller) p.controller->setComponentHandler(&p.handler);

    p.setupBuses();
    if (p.outChannels == 0) {
        if (error) *error = "The plugin has no audio output.";
        return nullptr;
    }
    if (!stateBase64.empty()) plugin->loadState(stateBase64);
    if (!p.start(error)) return nullptr;
    return plugin;
}

void Plugin::prepare(const fx::Context& context) {
    // Switched on for the chain's rate and block size when it was loaded; the rate never changes.
    m_impl->processContext.tempo = context.tempo;
}

void Plugin::reset() {
    Impl& p = *m_impl;
    // Off and on again: plugins clear their delay lines and tails there.
    p.processor->setProcessing(false);
    p.processor->setProcessing(true);
    p.processContext.projectTimeSamples = 0;
    p.processContext.continousTimeSamples = 0;
}

void Plugin::process(float* left, float* right, int frames) {
    Impl& p = *m_impl;
    if (!p.active || frames <= 0) return;
    frames = std::min(frames, p.context.maxBlock);
    AudioBusBuffers* in = p.data.numInputs > 0 ? &p.data.inputs[0] : nullptr;
    AudioBusBuffers* out = &p.data.outputs[0];
    if (in && p.inChannels > 0) {
        if (p.inChannels == 1) {
            for (int i = 0; i < frames; ++i) in->channelBuffers32[0][i] = 0.5f * (left[i] + right[i]);
        } else {
            std::memcpy(in->channelBuffers32[0], left, sizeof(float) * static_cast<size_t>(frames));
            std::memcpy(in->channelBuffers32[1], right, sizeof(float) * static_cast<size_t>(frames));
            for (int32 c = 2; c < in->numChannels; ++c) std::memset(in->channelBuffers32[c], 0, sizeof(float) * static_cast<size_t>(frames));
        }
    }
    p.inChanges.clearQueue();
    p.outChanges.clearQueue();
    p.toProcessor.transferChangesTo(p.inChanges);
    p.data.numSamples = frames;
    if (p.processor->process(p.data) != kResultOk) return; // leaves the audio as it was
    p.processContext.projectTimeSamples += frames;
    p.processContext.continousTimeSamples += frames;
    if (p.outChannels == 1) {
        std::memcpy(left, out->channelBuffers32[0], sizeof(float) * static_cast<size_t>(frames));
        std::memcpy(right, out->channelBuffers32[0], sizeof(float) * static_cast<size_t>(frames));
    } else {
        std::memcpy(left, out->channelBuffers32[0], sizeof(float) * static_cast<size_t>(frames));
        std::memcpy(right, out->channelBuffers32[1], sizeof(float) * static_cast<size_t>(frames));
    }
}

double Plugin::tailSeconds() const {
    const uint32 tail = m_impl->processor->getTailSamples();
    if (tail == kNoTail) return 0.0;
    if (tail == kInfiniteTail) return 10.0;
    return std::min(10.0, static_cast<double>(tail) / m_impl->context.sampleRate);
}

std::string Plugin::saveState() const {
    Impl& p = *m_impl;
    MemoryStream componentState, controllerState;
    p.component->getState(&componentState);
    if (p.controller) p.controller->getState(&controllerState);
    std::string bytes = "UVS1";
    const std::string a = streamBytes(componentState), b = streamBytes(controllerState);
    putU32(bytes, static_cast<uint32_t>(a.size()));
    bytes += a;
    putU32(bytes, static_cast<uint32_t>(b.size()));
    bytes += b;
    return toBase64(bytes);
}

bool Plugin::loadState(const std::string& base64) {
    Impl& p = *m_impl;
    const std::string bytes = fromBase64(base64);
    if (bytes.size() < 8 || bytes.compare(0, 4, "UVS1") != 0) return false;
    size_t at = 4;
    uint32_t n = 0;
    if (!getU32(bytes, at, n) || at + n > bytes.size()) return false;
    std::string a = bytes.substr(at, n);
    at += n;
    std::string b;
    if (getU32(bytes, at, n) && at + n <= bytes.size()) b = bytes.substr(at, n);
    MemoryStream componentState(a.data(), static_cast<TSize>(a.size()));
    if (p.component->setState(&componentState) != kResultOk) return false;
    if (p.controller) {
        MemoryStream again(a.data(), static_cast<TSize>(a.size()));
        p.controller->setComponentState(&again);
        if (!b.empty()) {
            MemoryStream controllerState(b.data(), static_cast<TSize>(b.size()));
            p.controller->setState(&controllerState);
        }
    }
    return true;
}

std::vector<ParamDesc> Plugin::params() const {
    std::vector<ParamDesc> out;
    auto& c = m_impl->controller;
    if (!c) return out;
    const int32 count = c->getParameterCount();
    for (int32 i = 0; i < count; ++i) {
        ParameterInfo info{};
        if (c->getParameterInfo(i, info) != kResultOk) continue;
        ParamDesc d;
        d.id = info.id;
        d.title = StringConvert::convert(info.title);
        d.units = StringConvert::convert(info.units);
        d.defaultValue = info.defaultNormalizedValue;
        d.steps = info.stepCount;
        d.readOnly = (info.flags & ParameterInfo::kIsReadOnly) != 0;
        d.hidden = (info.flags & ParameterInfo::kIsHidden) != 0;
        d.bypass = (info.flags & ParameterInfo::kIsBypass) != 0;
        out.push_back(std::move(d));
    }
    return out;
}

double Plugin::paramValue(std::uint32_t id) const {
    return m_impl->controller ? m_impl->controller->getParamNormalized(id) : 0.0;
}

std::string Plugin::paramText(std::uint32_t id, double normalized) const {
    if (!m_impl->controller) return {};
    String128 text{};
    if (m_impl->controller->getParamStringByValue(id, normalized, text) != kResultOk) return {};
    return StringConvert::convert(text);
}

void Plugin::editParam(std::uint32_t id, double normalized) {
    if (m_impl->controller) m_impl->controller->setParamNormalized(id, normalized);
    m_impl->toProcessor.addChange(id, normalized, 0);
}

IPlugView* Plugin::createView() {
    if (!m_impl->controller) return nullptr;
    return m_impl->controller->createView(ViewType::kEditor);
}

// ---- base64 -------------------------------------------------------------------------------------

std::string toBase64(const std::string& bytes) {
    static const char* const table = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((bytes.size() + 2) / 3 * 4);
    size_t i = 0;
    for (; i + 2 < bytes.size(); i += 3) {
        const uint32_t v = (uint32_t(uint8_t(bytes[i])) << 16) | (uint32_t(uint8_t(bytes[i + 1])) << 8) | uint8_t(bytes[i + 2]);
        out += table[(v >> 18) & 63];
        out += table[(v >> 12) & 63];
        out += table[(v >> 6) & 63];
        out += table[v & 63];
    }
    if (i < bytes.size()) {
        uint32_t v = uint32_t(uint8_t(bytes[i])) << 16;
        if (i + 1 < bytes.size()) v |= uint32_t(uint8_t(bytes[i + 1])) << 8;
        out += table[(v >> 18) & 63];
        out += table[(v >> 12) & 63];
        out += i + 1 < bytes.size() ? table[(v >> 6) & 63] : '=';
        out += '=';
    }
    return out;
}

std::string fromBase64(const std::string& text) {
    auto value = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1;
    };
    std::string out;
    uint32_t acc = 0;
    int bits = 0;
    for (char c : text) {
        const int v = value(c);
        if (v < 0) continue; // padding, line breaks
        acc = (acc << 6) | static_cast<uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<char>((acc >> bits) & 0xFF));
        }
    }
    return out;
}

} // namespace utau::audio::vst3

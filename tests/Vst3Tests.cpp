// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// The VST3 host: slot kinds, the scanner's lines and base64 always; with UTAU_VST3_TEST_PLUGIN set to
// a .vst3 bundle, also loading that plugin, running audio through it and its state's round trip.
#include "audio/fx/EffectChain.hpp"
#include "audio/fx/Vst3Host.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <numbers>

using namespace utau;
using namespace utau::audio;

namespace {
void check(bool pass, const std::string& label) {
    if (pass) return;
    std::cerr << "Vst3 test failed: " << label << '\n';
    std::exit(1);
}
} // namespace

int main() {
    for (const std::string bytes : {std::string(), std::string("a"), std::string("ab"), std::string("abc"), std::string("\0\xff\x10zz", 5)}) {
        check(vst3::fromBase64(vst3::toBase64(bytes)) == bytes, "base64 round trip");
    }
    check(vst3::toBase64("Man") == "TWFu" && vst3::toBase64("Ma") == "TWE=", "base64 alphabet");

    vst3::PluginInfo info{"/Some Folder/My Fx.vst3", "0123456789ABCDEF0123456789ABCDEF", "My Fx", "Me", "1.0", "Fx|Reverb"};
    vst3::PluginInfo back;
    check(vst3::fromLine(vst3::toLine(info), back), "scanner line parses");
    check(back.path == info.path && back.classId == info.classId && back.name == info.name && back.subCategories == info.subCategories,
          "scanner line round trip");
    std::string path, cid;
    check(vst3::parseKind(vst3::kindOf(info), path, cid) && path == info.path && cid == info.classId, "kind round trip");
    check(!vst3::parseKind("reverb", path, cid), "a built-in is not a VST3");

    const char* bundle = std::getenv("UTAU_VST3_TEST_PLUGIN");
    if (!bundle || !*bundle) {
        std::cout << "Vst3 tests passed (no plugin given)\n";
        return 0;
    }
    std::string error;
    const auto list = vst3::scanBundle(bundle, &error);
    check(!list.empty(), "scan finds an effect: " + error);
    std::cout << "Found: " << list[0].name << " by " << list[0].vendor << " (" << list[0].subCategories << ")\n";

    const fx::Context ctx{44100, 512, 120, false};
    auto plugin = vst3::Plugin::load(vst3::kindOf(list[0]), ctx, {}, &error);
    check(plugin != nullptr, "plugin loads: " + error);
    const auto params = plugin->params();
    std::cout << params.size() << " parameters, tail " << plugin->tailSeconds() << " s\n";
    std::vector<float> l(44100), r(44100);
    for (size_t i = 0; i < l.size(); ++i) l[i] = r[i] = static_cast<float>(0.3 * std::sin(2 * std::numbers::pi * 330.0 * i / 44100.0));
    for (size_t at = 0; at < l.size(); at += 512) plugin->process(l.data() + at, r.data() + at, static_cast<int>(std::min<size_t>(512, l.size() - at)));
    for (size_t i = 0; i < l.size(); ++i) check(std::isfinite(l[i]) && std::isfinite(r[i]), "plugin output is finite");

    // Turn a value, save, load into a new instance: the value is there.
    const vst3::ParamDesc* knob = nullptr;
    for (const auto& p : params) {
        if (!p.readOnly && !p.hidden && !p.bypass && p.steps == 0) {
            knob = &p;
            break;
        }
    }
    const std::string state = [&] {
        if (knob) plugin->editParam(knob->id, 0.25);
        // The processor picks the change up in its next block, then its state has it.
        std::vector<float> a(512), b(512);
        plugin->process(a.data(), b.data(), 512);
        return plugin->saveState();
    }();
    check(!state.empty(), "state saves");
    auto again = vst3::Plugin::load(vst3::kindOf(list[0]), ctx, state, &error);
    check(again != nullptr, "plugin loads with state: " + error);
    if (knob) {
        std::cout << "Knob \"" << knob->title << "\": " << again->paramValue(knob->id) << " (" << again->paramText(knob->id, again->paramValue(knob->id)) << ")\n";
        check(std::abs(again->paramValue(knob->id) - 0.25) < 0.02, "state keeps the value");
    }

    // In a chain, through the factory the UI uses.
    core::EffectSlot slot;
    slot.kind = vst3::kindOf(list[0]);
    slot.state = state;
    auto chain = fx::EffectChain::build({slot}, ctx, [](const core::EffectSlot& s, const fx::Context& c) -> std::unique_ptr<fx::Effect> {
        return vst3::Plugin::load(s.kind, c, s.state);
    });
    check(chain->effect(0) != nullptr, "chain holds the plugin");
    chain->reset();
    std::vector<float> cl(3000, 0.1f), cr(3000, 0.1f);
    chain->process(cl.data(), cr.data(), cl.size());
    for (float x : cl) check(std::isfinite(x), "chain output is finite");
    std::cout << "Vst3 tests passed with " << list[0].name << "\n";
    return 0;
}

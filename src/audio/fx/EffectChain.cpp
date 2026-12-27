// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/fx/EffectChain.hpp"

#include <algorithm>
#include <cmath>

namespace utau::audio::fx {

std::shared_ptr<EffectChain> EffectChain::build(const std::vector<core::EffectSlot>& effects, const Context& context,
                                                const ExternalFactory& external) {
    auto chain = std::make_shared<EffectChain>();
    chain->m_context = context;
    chain->m_context.maxBlock = std::clamp(context.maxBlock, 32, 4096);
    for (const auto& s : effects) {
        Slot slot;
        slot.kind = s.kind;
        slot.bypass = s.bypass;
        if (findBuiltin(s.kind)) {
            slot.effect = createBuiltin(s.kind);
            for (const auto& [id, v] : s.params) slot.effect->setParam(id, v);
            slot.effect->prepare(chain->m_context);
        } else if (external) {
            slot.effect = external(s, chain->m_context); // prepared by the factory
        }
        chain->m_slots.push_back(std::move(slot));
    }
    return chain;
}

bool EffectChain::sameShape(const std::vector<core::EffectSlot>& effects) const {
    if (effects.size() != m_slots.size()) return false;
    for (size_t i = 0; i < effects.size(); ++i) {
        if (effects[i].kind != m_slots[i].kind) return false;
    }
    return true;
}

void EffectChain::update(const std::vector<core::EffectSlot>& effects) {
    std::lock_guard lock(m_pendingMutex);
    for (size_t i = 0; i < effects.size() && i < m_slots.size(); ++i) {
        m_pending.push_back({i, {}, effects[i].bypass ? 1.0 : 0.0});
        // A VST3 keeps its values in its state, which the UI loads into the plugin itself.
        if (findBuiltin(effects[i].kind)) {
            for (const auto& [id, v] : effects[i].params) m_pending.push_back({i, id, v});
        }
    }
    m_dirty.store(true, std::memory_order_release);
}

void EffectChain::queueParam(size_t slot, const std::string& id, double value) {
    std::lock_guard lock(m_pendingMutex);
    m_pending.push_back({slot, id, value});
    m_dirty.store(true, std::memory_order_release);
}

void EffectChain::queueBypass(size_t slot, bool bypass) {
    std::lock_guard lock(m_pendingMutex);
    m_pending.push_back({slot, {}, bypass ? 1.0 : 0.0});
    m_dirty.store(true, std::memory_order_release);
}

void EffectChain::applyPending() {
    std::lock_guard lock(m_pendingMutex);
    for (const Change& c : m_pending) {
        if (c.slot >= m_slots.size()) continue;
        Slot& s = m_slots[c.slot];
        if (c.id.empty()) {
            const bool now = c.value >= 0.5;
            if (now != s.bypass && !now && s.effect) s.effect->reset(); // back in: no stale tail from before
            s.bypass = now;
        } else if (s.effect) {
            s.effect->setParam(c.id, c.value);
        }
    }
    m_pending.clear();
    m_dirty.store(false, std::memory_order_relaxed);
}

void EffectChain::reset() {
    if (m_dirty.load(std::memory_order_acquire)) applyPending();
    for (auto& s : m_slots) {
        if (s.effect) s.effect->reset();
    }
}

void EffectChain::process(float* left, float* right, size_t frames) {
    const size_t block = static_cast<size_t>(m_context.maxBlock);
    for (size_t at = 0; at < frames; at += block) {
        if (m_dirty.load(std::memory_order_acquire)) applyPending();
        const int n = static_cast<int>(std::min(block, frames - at));
        for (auto& s : m_slots) {
            if (!s.bypass && s.effect) s.effect->process(left + at, right + at, n);
        }
    }
}

double EffectChain::tailSeconds() const {
    // In series: each one's tail goes through the ones after it, so the tails add up.
    double tail = 0.0;
    for (const auto& s : m_slots) {
        if (!s.bypass && s.effect) tail += s.effect->tailSeconds();
    }
    return std::min(tail, 20.0);
}

SideGains sideGains(const core::Track& track) {
    const float vol = static_cast<float>(std::clamp(track.volume, 0.0, 2.0));
    const double pan = std::clamp(track.pan, -1.0, 1.0);
    return {vol * static_cast<float>(std::min(1.0, 1.0 - pan)), vol * static_cast<float>(std::min(1.0, 1.0 + pan))};
}

TrackFx::TrackFx(std::shared_ptr<EffectChain> chain, const core::Track& track) : m_chain(std::move(chain)) {
    const SideGains sides = sideGains(track);
    m_left = sides.left;
    m_right = sides.right;
    if (active()) {
        m_l.resize(static_cast<size_t>(m_chain->maxBlock()));
        m_r.resize(m_l.size());
    }
}

size_t TrackFx::tailFrames(int sampleRate) const {
    return active() ? static_cast<size_t>(std::ceil(m_chain->tailSeconds() * sampleRate)) : 0;
}

void TrackFx::mixInto(std::span<float> stereo, std::span<const float> mono, size_t from, size_t to) {
    if (!active()) {
        const size_t end = std::min(to, mono.size());
        for (size_t i = from; i < end; ++i) {
            stereo[(i - from) * 2] += mono[i] * m_left;
            stereo[(i - from) * 2 + 1] += mono[i] * m_right;
        }
        return;
    }
    const size_t block = m_l.size();
    for (size_t at = from; at < to; at += block) {
        const size_t n = std::min(block, to - at);
        for (size_t k = 0; k < n; ++k) {
            const size_t i = at + k;
            m_l[k] = m_r[k] = i < mono.size() ? mono[i] : 0.0f;
        }
        m_chain->process(m_l.data(), m_r.data(), n);
        for (size_t k = 0; k < n; ++k) {
            const size_t o = (at + k - from) * 2;
            stereo[o] += std::isfinite(m_l[k]) ? m_l[k] * m_left : 0.0f;
            stereo[o + 1] += std::isfinite(m_r[k]) ? m_r[k] * m_right : 0.0f;
        }
    }
}

} // namespace utau::audio::fx

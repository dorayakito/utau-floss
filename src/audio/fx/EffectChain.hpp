// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// The effects of one layer, in order. The UI owns the chain (VST3 plugins are made and switched on in
// the UI thread); a render takes it for as long as it runs, and changes made meanwhile wait in a queue
// that the render picks up between blocks.
#pragma once

#include "audio/fx/Effect.hpp"
#include "core/model/Models.hpp"

#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace utau::audio::fx {

class EffectChain {
public:
    struct Slot {
        std::string kind;
        std::unique_ptr<Effect> effect; ///< Null: the effect could not be loaded (a missing plugin); passes through
        bool bypass = false;
    };

    /// Makes an effect that is not built in (a VST3), or null. Called in the UI thread.
    using ExternalFactory = std::function<std::unique_ptr<Effect>(const core::EffectSlot&, const Context&)>;

    /// The chain for `slots`, prepared for `context`.
    static std::shared_ptr<EffectChain> build(const std::vector<core::EffectSlot>& effects, const Context& context,
                                              const ExternalFactory& external = {});

    bool empty() const { return m_slots.empty(); }
    size_t size() const { return m_slots.size(); }
    Effect* effect(size_t i) const { return i < m_slots.size() ? m_slots[i].effect.get() : nullptr; }
    const std::string& kind(size_t i) const { return m_slots[i].kind; }
    /// True when the chain was built for these effects in this order (only the values may differ).
    bool sameShape(const std::vector<core::EffectSlot>& effects) const;
    /// Queues the values and bypass of `slots` (same shape) for the next block.
    void update(const std::vector<core::EffectSlot>& effects);
    /// Takes the effects out (the chain is empty after), so that a new chain can reuse them.
    std::vector<Slot> release() { return std::exchange(m_slots, {}); }
    void queueParam(size_t slot, const std::string& id, double value);
    void queueBypass(size_t slot, bool bypass);

    // ---- For the render ------------------------------------------------------------------------
    /// Held by a render while it runs: one render at a time uses the chain.
    std::mutex& renderMutex() { return m_render; }
    /// Silence in the effects (tails, filters) for a render that starts over.
    void reset();
    /// Processes stereo in place, any length; picks up queued changes between blocks.
    void process(float* left, float* right, size_t frames);
    /// How long the chain keeps sounding after the voice stops.
    double tailSeconds() const;
    int maxBlock() const { return m_context.maxBlock; }

private:
    void applyPending();

    Context m_context;
    std::vector<Slot> m_slots;
    std::mutex m_render;

    struct Change {
        size_t slot;
        std::string id; ///< Empty: bypass
        double value;
    };
    std::mutex m_pendingMutex;
    std::vector<Change> m_pending;
    std::atomic<bool> m_dirty{false};
};

/// Which chain a layer uses; null or empty: none.
using EffectsForTrack = std::function<std::shared_ptr<EffectChain>(const core::Track&)>;

/// What a layer's volume and pan make of its left and right sides.
struct SideGains {
    float left = 1.0f, right = 1.0f;
};
SideGains sideGains(const core::Track& track);

/// Runs one layer's voice through its chain, in order, block after block, and adds it to a stereo
/// mix with the layer's volume and pan. Frames past the voice's end feed silence, for the tail.
class TrackFx {
public:
    TrackFx(std::shared_ptr<EffectChain> chain, const core::Track& track);
    bool active() const { return m_chain && !m_chain->empty(); }
    /// Frames to render after the voice ends.
    size_t tailFrames(int sampleRate) const;
    /// Adds frames [from, to) of the layer to `stereo` (interleaved, starting at `from`). `mono` may be
    /// shorter than `to`: the rest is silence. Must be called with consecutive ranges.
    void mixInto(std::span<float> stereo, std::span<const float> mono, size_t from, size_t to);

private:
    std::shared_ptr<EffectChain> m_chain;
    float m_left = 1.0f, m_right = 1.0f;
    std::vector<float> m_l, m_r;
};

} // namespace utau::audio::fx

// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/engine/NoteRenderQueue.hpp"

#include <algorithm>
#include <cmath>
#include <set>

#ifdef __APPLE__
#include <pthread/qos.h>
#endif

namespace utau::audio::detail {
namespace {

// In-process key only. Lengths delimit strings and curves. Keep full parameter
// precision, rounding only timeline subtraction noise to a nanosecond.
std::string keyFor(const ResampleRequest& req) {
    std::string key;
    key.reserve(160 + req.wavPath.size() + req.pitchCurveCents.size() * sizeof(int));
    const auto number = [&](auto n) { key.append(reinterpret_cast<const char*>(&n), sizeof n); };
    for (const auto* text : {&req.wavPath, &req.oto.alias, &req.flags}) {
        number(text->size());
        key += *text;
    }
    for (double x : {req.oto.offsetMs, req.oto.consonantMs, req.oto.cutoffMs,
                     req.tempo, req.stpMs, req.maxStretch}) number(x);
    for (int x : {req.targetNoteNum, req.outSampleRate, req.velocity, req.intensity,
                  req.modulation, req.f0Method}) number(x);
    number(req.levelVoice);
    number(std::llround(req.durationMs * 1e6));
    number(std::llround(req.curveOffsetMs * 1e6));
    number(req.phonemeMap.size());
    for (const auto& pt : req.phonemeMap) {
        number(pt.outMs);
        number(pt.sourceMs);
    }
    for (const auto* curve : {&req.intensityCurve, &req.modulationCurve, &req.tensionCurve, &req.nasalityCurve, &req.growlCurve}) {
        number(curve->size());
        for (const auto& pt : *curve) {
            number(pt.offsetMs);
            number(pt.value);
        }
    }
    if (!req.pitchCurveCents.empty()) {
        key.append(reinterpret_cast<const char*>(req.pitchCurveCents.data()), req.pitchCurveCents.size() * sizeof(int));
    }
    return key;
}

std::atomic<unsigned> g_threadLimit{0};

unsigned coreCount() {
    const unsigned limit = g_threadLimit.load(std::memory_order_relaxed);
    return limit > 0 ? std::min(limit, 32u) : std::clamp(std::thread::hardware_concurrency(), 1u, 8u);
}

/// Lets as many notes render at once as there are cores, over all the tracks, the earliest first.
class RenderTurn {
public:
    explicit RenderTurn(double when) : m_when(when) {
        std::unique_lock lock(s_mutex);
        s_waiting.insert(when);
        s_changed.wait(lock, [&] { return s_running < coreCount() && *s_waiting.begin() >= m_when; });
        s_waiting.erase(s_waiting.find(when));
        ++s_running;
        lock.unlock();
        s_changed.notify_all(); // the next one may fit too
    }
    ~RenderTurn() {
        {
            std::lock_guard lock(s_mutex);
            --s_running;
        }
        s_changed.notify_all();
    }
    RenderTurn(const RenderTurn&) = delete;
    RenderTurn& operator=(const RenderTurn&) = delete;

private:
    const double m_when;
    static inline std::mutex s_mutex;
    static inline std::condition_variable s_changed;
    static inline std::multiset<double> s_waiting;
    static inline unsigned s_running = 0;
};

} // namespace

void setRenderThreadLimit(unsigned threads) { g_threadLimit.store(threads, std::memory_order_relaxed); }

void NoteCache::clear() {
    std::lock_guard lock(m_mutex);
    m_entries.clear();
    m_order.clear();
    m_bytes = 0;
}

void NoteCache::setLimit(size_t bytes) {
    std::lock_guard lock(m_mutex);
    m_limit = bytes;
    trim();
}

size_t NoteCache::bytes() const {
    std::lock_guard lock(m_mutex);
    return m_bytes;
}

void NoteCache::trim() {
    while (m_bytes > m_limit) {
        const auto oldest = m_entries.find(m_order.front());
        m_bytes -= oldest->second.bytes;
        m_entries.erase(oldest);
        m_order.pop_front();
    }
}

NoteAudio NoteCache::find(const std::string& key, const ResampleRequest& req) {
    std::lock_guard lock(m_mutex);
    const auto it = m_entries.find(key);
    if (it == m_entries.end()) return {};
    const Entry& found = it->second;
    const bool same = req.wav && req.wav->id != 0 ? found.wavId == req.wav->id : found.wav.lock() == req.wav;
    if (!same) return {};
    m_order.splice(m_order.end(), m_order, it->second.position);
    return it->second.audio;
}

void NoteCache::store(const std::string& key, const ResampleRequest& req, const NoteAudio& audio) {
    if (!audio || audio->empty()) return;
    const size_t bytes = audio->capacity() * sizeof(float) + 2 * key.size();
    std::lock_guard lock(m_mutex);
    if (bytes > m_limit) return;
    if (auto it = m_entries.find(key); it != m_entries.end()) {
        m_bytes -= it->second.bytes;
        m_order.erase(it->second.position);
        m_entries.erase(it);
    }
    m_order.push_back(key);
    m_entries.emplace(key, Entry{req.wav, req.wav ? req.wav->id : 0, audio, std::prev(m_order.end()), bytes});
    m_bytes += bytes;
    trim();
}

NoteRenderQueue::NoteRenderQueue(const IResampler& engine, NoteCache& cache, size_t count,
                                 const std::atomic<bool>* cancel)
    : m_engine(engine), m_cache(cache),
      m_limit(engine.supportsParallel() ? std::min<size_t>(count, coreCount()) : 1),
      m_cancel(cancel) {}

NoteRenderQueue::~NoteRenderQueue() {
    {
        std::lock_guard lock(m_mutex);
        m_stop = true;
    }
    m_ready.notify_all();
    for (auto& thread : m_workers) thread.join();
}

void NoteRenderQueue::worker() {
#ifdef __APPLE__
    // Pre-rendering is background work: the interface gets the cores when both need them.
    pthread_set_qos_class_self_np(QOS_CLASS_UTILITY, 0);
#endif
    for (;;) {
        std::unique_lock lock(m_mutex);
        m_ready.wait(lock, [&] { return m_stop || !m_tasks.empty(); });
        if (m_stop) return;
        auto task = std::move(m_tasks.front());
        m_tasks.pop_front();
        lock.unlock();
        task();
    }
}

NoteAudio NoteRenderQueue::synthesize(const ResampleRequest& req) const {
    if (m_cancel && m_cancel->load()) return {};
    return std::make_shared<const std::vector<float>>(m_engine.resample(req));
}

NoteAudio NoteRenderQueue::render(const ResampleRequest& req) {
    const auto key = keyFor(req);
    if (auto hit = m_cache.find(key, req)) return hit;
    auto audio = synthesize(req);
    m_cache.store(key, req, audio);
    return audio;
}

void NoteRenderQueue::prepare(size_t index, ResampleRequest req, double margin, double when) {
    auto key = keyFor(req);
    for (const auto& slot : m_pending) {
        if (slot.job->key == key) {
            m_pending.push_back({index, margin, slot.job});
            return;
        }
    }
    auto job = std::make_shared<Job>();
    job->req = std::make_shared<const ResampleRequest>(std::move(req));
    job->key = std::move(key);
    job->audio = m_cache.find(job->key, *job->req);
    if (!job->audio && m_limit > 1) {
        std::packaged_task<NoteAudio()> task([this, when, input = job->req] {
            const RenderTurn turn(when);
            return synthesize(*input);
        });
        job->future = task.get_future();
        if (m_workers.size() < m_limit) m_workers.emplace_back([this] { worker(); });
        {
            std::lock_guard lock(m_mutex);
            m_tasks.push_back(std::move(task));
        }
        m_ready.notify_one();
    }
    m_pending.push_back({index, margin, std::move(job)});
}

NoteRenderQueue::Result NoteRenderQueue::take(size_t index, double margin) {
    auto slot = std::move(m_pending.front());
    m_pending.pop_front();
    auto& job = *slot.job;
    if (slot.index != index || slot.margin != margin) return {};
    if (!job.audio) {
        job.audio = job.future.valid() ? job.future.get() : synthesize(*job.req);
        m_cache.store(job.key, *job.req, job.audio);
    }
    return {job.req, job.audio};
}

} // namespace utau::audio::detail

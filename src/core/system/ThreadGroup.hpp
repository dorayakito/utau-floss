// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <atomic>
#include <functional>
#include <memory>
#include <thread>
#include <vector>

namespace utau::core {

/// Background work that does not outlive its owner: the destructor asks it to stop and waits.
class ThreadGroup {
public:
    ThreadGroup() = default;
    ThreadGroup(const ThreadGroup&) = delete;
    ThreadGroup& operator=(const ThreadGroup&) = delete;
    ~ThreadGroup() {
        m_stop = true;
        for (auto& worker : m_workers) worker.thread.join();
    }

    /// Runs `work`, which checks `stop` between pieces of a long job.
    void run(std::function<void(const std::atomic<bool>& stop)> work) {
        std::erase_if(m_workers, [](Worker& w) {
            if (!w.done->load()) return false;
            w.thread.join();
            return true;
        });
        auto done = std::make_shared<std::atomic<bool>>(false);
        m_workers.push_back({std::thread([this, done, work = std::move(work)]() {
                                 work(m_stop);
                                 done->store(true);
                             }),
                             done});
    }

private:
    struct Worker {
        std::thread thread;
        std::shared_ptr<std::atomic<bool>> done;
    };
    std::vector<Worker> m_workers;
    std::atomic<bool> m_stop{false};
};

} // namespace utau::core

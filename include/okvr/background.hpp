// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <chrono>
#include <future>
#include <optional>
#include <utility>

namespace okvr {
// One result at a time, made on a worker while the caller keeps drawing.
// Destruction waits for work which is still running.
template <class T>
class Background {
    std::future<T> result_;

public:
    bool busy() const { return result_.valid(); }

    // Deferred work runs in the next take(), on the caller's own thread.
    template <class F>
    void start(std::launch policy, F work) {
        result_ = std::async(policy, std::move(work));
    }

    // The result, once, when there is one. Throws what the work threw.
    std::optional<T> take() {
        if (!busy() || result_.wait_for(std::chrono::seconds(0)) == std::future_status::timeout)
            return {};
        return result_.get();
    }
};
} // namespace okvr

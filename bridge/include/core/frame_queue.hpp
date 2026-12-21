#pragma once

#include <atomic>
#include <chrono>
#include <deque>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <optional>

#include <nlohmann/json.hpp>

namespace ai_player {

// Adapted from the upstream TaskQueue, with bounded work and cancellation before execution.
class FrameQueue {
public:
    enum class State { waiting, running, cancelled };
    struct Ticket {
        std::future<nlohmann::json> result;
        std::shared_ptr<std::atomic<State>> state;
        bool Cancel();
    };

    std::optional<Ticket> Enqueue(std::function<nlohmann::json()> fn);
    void Process(std::chrono::milliseconds budget);
    void Stop();

private:
    struct Job {
        std::packaged_task<nlohmann::json()> task;
        std::shared_ptr<std::atomic<State>> state;
    };

    std::mutex mutex_;
    std::deque<Job> jobs_;
    bool stopped_ = false;
};

}

#include "core/frame_queue.hpp"

#include <utility>

namespace ai_player {

bool FrameQueue::Ticket::Cancel() {
    auto expected = State::waiting;
    return state->compare_exchange_strong(expected, State::cancelled);
}

std::optional<FrameQueue::Ticket> FrameQueue::Enqueue(std::function<nlohmann::json()> fn) {
    std::lock_guard lock(mutex_);
    if (stopped_ || jobs_.size() >= 128) return std::nullopt;
    std::packaged_task<nlohmann::json()> task(std::move(fn));
    auto state = std::make_shared<std::atomic<State>>(State::waiting);
    Ticket ticket{task.get_future(), state};
    jobs_.push_back(Job{std::move(task), std::move(state)});
    return std::optional<Ticket>(std::move(ticket));
}

void FrameQueue::Process(std::chrono::milliseconds budget) {
    const auto deadline = std::chrono::steady_clock::now() + budget;
    do {
        std::optional<Job> job;
        {
            std::unique_lock lock(mutex_, std::try_to_lock);
            if (!lock.owns_lock() || jobs_.empty()) return;
            job.emplace(std::move(jobs_.front()));
            jobs_.pop_front();
        }
        auto expected = State::waiting;
        if (job->state->compare_exchange_strong(expected, State::running)) job->task();
    } while (std::chrono::steady_clock::now() < deadline);
}

void FrameQueue::Stop() {
    std::lock_guard lock(mutex_);
    stopped_ = true;
    for (const auto& job : jobs_) job.state->store(State::cancelled);
    jobs_.clear();
}

}

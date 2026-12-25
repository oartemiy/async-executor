#pragma once

#include <async/task.hpp>
#include <compare>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <queue>
#include <unordered_set>
#include <vector>

namespace async::detail {

class Scheduler : public std::enable_shared_from_this<Scheduler> {
public:
    bool Push(std::shared_ptr<Task> task);

    std::shared_ptr<Task> Pop();

    void Close();
    void OnTaskReady(const std::shared_ptr<Task>& task);
    void OnTaskCanceled(const std::shared_ptr<Task>& task);

private:
    struct Timer {
        TimePoint deadline;
        std::weak_ptr<Task> task;

        auto operator<=>(const Timer& other) const {
            return deadline <=> other.deadline;
        }
    };

    void ProcessExpiredTimersLocked();

    mutable std::mutex mutex_;
    std::condition_variable queue_ready_cv_;
    std::queue<std::shared_ptr<Task>> task_queue_;
    std::unordered_set<std::shared_ptr<Task>> pending_tasks_;
    std::priority_queue<Timer, std::vector<Timer>, std::greater<>> timers_;
    bool closed_ = false;
};

}  // namespace async::detail

#pragma once

#include <async/task.hpp>
// #include <compare>
#include <cstddef>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <queue>
#include <unordered_set>
#include <vector>
#include "async/detail/global_queue.hpp"
#include "async/detail/worker_context.hpp"
#include "async/detail/worker_state.hpp"

namespace async::detail {

class Scheduler : public std::enable_shared_from_this<Scheduler> {
public:
    explicit Scheduler(std::size_t num_workers);

    bool Push(std::shared_ptr<Task> task);

    std::shared_ptr<Task> Pop();

    void Close();

    void OnTaskReady(const std::shared_ptr<Task>& task);

    void OnTaskCanceled(const std::shared_ptr<Task>& task);

    void AttachWorker(std::size_t index);

    void DetachWorker();

    bool IsWorkerThread() const noexcept;

private:
    struct Timer {
        TimePoint deadline;
        std::weak_ptr<Task> task;

        auto operator<=>(const Timer& other) const {
            return deadline <=> other.deadline;
        }
    };

    void ProcessExpiredTimersLocked();

    void EnqueueReadyLocked(std::shared_ptr<Task> task);

    std::shared_ptr<Task> TryPopLocal();

    std::shared_ptr<Task> TrySteal();

    std::shared_ptr<Task> TryFindWork();

    inline static thread_local WorkerContext current_worker{nullptr, 0};

    mutable std::mutex mutex_;
    std::condition_variable tasks_ready_cv_;

    GlobalQueue global_queue_;
    std::vector<std::unique_ptr<WorkerState>> workers_;

    std::unordered_set<std::shared_ptr<Task>> pending_tasks_;
    std::priority_queue<Timer, std::vector<Timer>, std::greater<>> timers_;

    bool closed_ = false;
};

}  // namespace async::detail

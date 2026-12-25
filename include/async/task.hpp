#pragma once

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <exception>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

namespace async {

using TimePoint = std::chrono::system_clock::time_point;
using Clock = std::chrono::system_clock;
namespace detail {
class Scheduler;

}

class Task : public std::enable_shared_from_this<Task> {
public:
    virtual ~Task() = default;

    virtual void Run() = 0;

    void AddDependency(std::shared_ptr<Task> dep);

    void AddTrigger(std::shared_ptr<Task> dep);

    void SetTimeTrigger(TimePoint at);

    bool IsCompleted();

    bool IsFailed();

    bool IsCanceled();

    bool IsFinished();

    std::exception_ptr GetError();

    std::optional<TimePoint> GetFinishedAt() const;

    void Cancel();

    void Wait();

private:
    enum class TaskState { Created, Cancelled, Running, Failed, Completed };

    friend class ThreadPool;
    friend class detail::Scheduler;

    TaskState state_ = TaskState::Created;
    mutable std::mutex mutex_;
    std::condition_variable wait_cv_;

    std::vector<std::weak_ptr<Task>> dependents_;
    std::vector<std::weak_ptr<Task>> triggers_;

    std::optional<TimePoint> deadline_;
    std::optional<TimePoint> finished_at_;

    std::size_t remaining_dependencies_ = 0;
    std::weak_ptr<detail::Scheduler> scheduler_;
    std::exception_ptr exc_ptr_ = nullptr;

    bool submitted_ = false;
    bool is_one_of_triggers_completed_ = false;
    bool has_triggers_ = false;
    bool has_dependencies_ = false;

    virtual void OnCanceled() noexcept {
    }
    void Execute();

    bool IsFinishedLocked() const;

    bool TryStart();

    void Complete();
    void Fail(std::exception_ptr exc_ptr);

    bool IsReadyLocked() const;

    void OnDependencyFinished();

    void OnTriggerFinished();

    void NotifyDependents();

    void NotifyTriggered();
};

}  // namespace async

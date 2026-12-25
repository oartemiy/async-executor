#include <async/detail/scheduler.hpp>
#include <async/task.hpp>
#include <cassert>
#include <utility>

namespace async {

void Task::AddDependency(std::shared_ptr<Task> dep) {
    assert(this != dep.get());
    std::scoped_lock lock(mutex_, dep->mutex_);
    has_dependencies_ = true;
    if (!dep->IsFinishedLocked()) {
        dep->dependents_.push_back(weak_from_this());
        ++remaining_dependencies_;
    }
}

void Task::AddTrigger(std::shared_ptr<Task> dep) {
    assert(this != dep.get());
    std::scoped_lock lock(mutex_, dep->mutex_);

    has_triggers_ = true;

    if (dep->IsFinishedLocked()) {
        is_one_of_triggers_completed_ = true;
    } else {
        dep->triggers_.push_back(weak_from_this());
    }
}

void Task::SetTimeTrigger(TimePoint at) {
    std::lock_guard lock(mutex_);
    deadline_ = at;
}

bool Task::IsCompleted() {
    std::lock_guard lock(mutex_);
    return state_ == TaskState::Completed;
}

bool Task::IsFailed() {
    std::lock_guard lock(mutex_);
    return state_ == TaskState::Failed;
}

bool Task::IsCanceled() {
    std::lock_guard lock(mutex_);
    return state_ == TaskState::Cancelled;
}

bool Task::IsFinished() {
    std::lock_guard lock(mutex_);
    return IsFinishedLocked();
}

std::exception_ptr Task::GetError() {
    std::lock_guard lock(mutex_);
    return exc_ptr_;
}

std::optional<TimePoint> Task::GetFinishedAt() const {
    std::lock_guard lock(mutex_);
    return finished_at_;
}

void Task::Wait() {
    std::unique_lock lock(mutex_);
    wait_cv_.wait(lock, [this] { return IsFinishedLocked(); });
}

void Task::Execute() {
    if (TryStart()) {
        try {
            Run();
        } catch (const TaskCancelled&) {
            FinishCancellation(TaskState::Running);
            return;
        } catch (...) {
            Fail(std::current_exception());
            return;
        }
        Complete();
    }
}

bool Task::IsFinishedLocked() const {
    return state_ == TaskState::Completed || state_ == TaskState::Failed ||
           state_ == TaskState::Cancelled;
}

bool Task::TryStart() {
    std::lock_guard lock(mutex_);
    if (state_ == TaskState::Created) {
        state_ = TaskState::Running;
        return true;
    }
    return false;
}

bool Task::IsReadyLocked() const {
    bool no_constraints = !has_dependencies_ && !has_triggers_ && !deadline_;
    bool dependencies_ready = has_dependencies_ && remaining_dependencies_ == 0;
    bool trigger_ready = is_one_of_triggers_completed_;
    bool time_ready = deadline_ && Clock::now() >= *deadline_;

    return state_ == TaskState::Created &&
           (no_constraints || dependencies_ready || trigger_ready || time_ready);
}

void Task::NotifyDependents() {
    std::vector<std::weak_ptr<Task>> deps;
    {
        std::lock_guard lock(mutex_);
        deps = std::move(dependents_);
    }
    for (auto& dep : deps) {
        if (auto task = dep.lock()) {
            task->OnDependencyFinished();
        }
    }
}

void Task::NotifyTriggered() {
    std::vector<std::weak_ptr<Task>> trigs;
    {
        std::lock_guard lock(mutex_);
        trigs = std::move(triggers_);
    }
    for (auto& trig : trigs) {
        if (auto task = trig.lock()) {
            task->OnTriggerFinished();
        }
    }
}

void Task::Cancel() {
    // A synchronous callback can release the caller’s last owning pointer.
    auto keep_alive = weak_from_this().lock();
    FinishCancellation(TaskState::Created);
}

void Task::FinishCancellation(TaskState expected) {
    std::shared_ptr<detail::Scheduler> scheduler;
    bool request_only;
    {
        std::lock_guard lock(mutex_);
        if (IsFinishedLocked()) {
            return;
        }
        request_only = state_ == TaskState::Running && expected == TaskState::Created;
        if (!request_only) {
            assert(state_ == expected);
            state_ = TaskState::Cancelled;
            scheduler = scheduler_.lock();
            finished_at_ = Clock::now();
        }
    }

    // Stop callbacks may synchronously re-enter Task methods.
    stop_source_.request_stop();
    if (request_only) {
        return;
    }
    wait_cv_.notify_all();
    if (scheduler) {
        scheduler->OnTaskCanceled(shared_from_this());
    }
    NotifyTriggered();
    NotifyDependents();
    // Destroy user captures outside all locks.
    OnCanceled();
}

void Task::Complete() {
    {
        std::lock_guard lock(mutex_);
        assert(state_ == TaskState::Running);
        state_ = TaskState::Completed;
        finished_at_ = Clock::now();
    }
    wait_cv_.notify_all();
    NotifyTriggered();
    NotifyDependents();
}

void Task::Fail(std::exception_ptr exc_ptr) {
    {
        std::lock_guard lock(mutex_);
        assert(state_ == TaskState::Running);
        state_ = TaskState::Failed;
        exc_ptr_ = exc_ptr;
        finished_at_ = Clock::now();
    }
    wait_cv_.notify_all();
    NotifyTriggered();
    NotifyDependents();
}

void Task::OnDependencyFinished() {
    std::shared_ptr<detail::Scheduler> scheduler;
    {
        std::lock_guard lock(mutex_);
        assert(remaining_dependencies_ > 0);
        --remaining_dependencies_;
        if (submitted_ && IsReadyLocked()) {
            scheduler = scheduler_.lock();
        }
    }
    if (scheduler) {
        scheduler->OnTaskReady(shared_from_this());
    }
}

void Task::OnTriggerFinished() {
    std::shared_ptr<detail::Scheduler> scheduler;
    {
        std::lock_guard lock(mutex_);
        if (is_one_of_triggers_completed_) {
            return;
        }
        is_one_of_triggers_completed_ = true;
        if (submitted_ && IsReadyLocked()) {
            scheduler = scheduler_.lock();
        }
    }
    if (scheduler) {
        scheduler->OnTaskReady(shared_from_this());
    }
}

}  // namespace async

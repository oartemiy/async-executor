#include <async/detail/scheduler.hpp>
#include <utility>

namespace async::detail {

bool Scheduler::Push(std::shared_ptr<Task> task) {
    bool need_notify = false;
    {
        std::scoped_lock lock(mutex_, task->mutex_);
        if (task->submitted_ || task->IsFinishedLocked()) {
            return true;
        }
        if (closed_) {
            return false;
        }
        bool ready = task->IsReadyLocked();
        if (ready) {
            task_queue_.push(task);
            need_notify = true;
        } else {
            pending_tasks_.insert(task);
            if (task->deadline_) {
                need_notify = timers_.empty() || *task->deadline_ < timers_.top().deadline;
                timers_.emplace(*task->deadline_, task->weak_from_this());
            }
        }
        task->scheduler_ = weak_from_this();
        task->submitted_ = true;
    }
    if (need_notify) {
        queue_ready_cv_.notify_one();
    }
    return true;
}

void Scheduler::OnTaskReady(const std::shared_ptr<Task>& task) {
    {
        std::lock_guard lock(mutex_);
        auto it = pending_tasks_.find(task);
        if (it == pending_tasks_.end()) {
            return;
        }
        task_queue_.push(task);
        pending_tasks_.erase(it);
    }
    queue_ready_cv_.notify_one();
}

void Scheduler::OnTaskCanceled(const std::shared_ptr<Task>& task) {
    std::lock_guard lock(mutex_);
    pending_tasks_.erase(task);
}

void Scheduler::ProcessExpiredTimersLocked() {
    while (!timers_.empty() && timers_.top().deadline <= Clock::now()) {
        auto timer = timers_.top();
        timers_.pop();

        if (auto task = timer.task.lock()) {
            auto it = pending_tasks_.find(task);
            if (it == pending_tasks_.end()) {
                continue;
            }
            task_queue_.push(task);
            pending_tasks_.erase(it);
        }
    }
}

std::shared_ptr<Task> Scheduler::Pop() {
    std::unique_lock lock(mutex_);
    while (true) {
        ProcessExpiredTimersLocked();

        if (!task_queue_.empty()) {
            auto task = std::move(task_queue_.front());
            task_queue_.pop();

            if (!task_queue_.empty() || !timers_.empty()) {
                queue_ready_cv_.notify_one();
            }

            return task;
        }

        if (closed_) {
            return nullptr;
        }

        if (timers_.empty()) {
            queue_ready_cv_.wait(lock);
        } else {
            auto deadline = timers_.top().deadline;
            queue_ready_cv_.wait_until(lock, deadline);
        }
    }
}

void Scheduler::Close() {
    decltype(pending_tasks_) pending;
    {
        std::lock_guard lock(mutex_);
        closed_ = true;
        pending.swap(pending_tasks_);
    }
    queue_ready_cv_.notify_all();
    for (const auto& task : pending) {
        task->Cancel();
    }
}

}  // namespace async::detail

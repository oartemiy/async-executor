#include <async/detail/scheduler.hpp>
#include <cassert>
#include <cstddef>
#include <memory>
#include <mutex>
#include <random>
#include <utility>
#include "async/detail/worker_state.hpp"
#include "async/task.hpp"

namespace async::detail {

Scheduler::Scheduler(std::size_t num_workers) {
    assert(num_workers >= 1);

    workers_.reserve(num_workers);

    for (std::size_t i = 0; i < num_workers; ++i) {
        auto worker = std::make_unique<WorkerState>();

        worker->random.seed(static_cast<std::minstd_rand::result_type>(i + 1));

        workers_.push_back(std::move(worker));
    }
}

void Scheduler::AttachWorker(std::size_t index) {
    current_worker = {this, index};
}

void Scheduler::DetachWorker() {
    current_worker = {nullptr, 0};
}

bool Scheduler::IsWorkerThread() const noexcept {
    return current_worker.scheduler == this;
}

void Scheduler::EnqueueReadyLocked(std::shared_ptr<Task> task) {
    if (IsWorkerThread()) {
        workers_[current_worker.index]->queue.Push(std::move(task));
    } else {
        global_queue_.Push(std::move(task));
    }
}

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
            EnqueueReadyLocked(task);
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
        tasks_ready_cv_.notify_one();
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
        global_queue_.Push(task);
        pending_tasks_.erase(it);
    }
    tasks_ready_cv_.notify_one();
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
            global_queue_.Push(task);
            pending_tasks_.erase(it);
        }
    }
}

std::shared_ptr<Task> Scheduler::TryPopLocal() {
    auto cur_idx = current_worker.index;
    return workers_[cur_idx]->queue.TryPop();
}

std::shared_ptr<Task> Scheduler::TrySteal() {
    auto cur_idx = current_worker.index;
    auto size = workers_.size();
    auto start_idx =
        std::uniform_int_distribution<std::size_t>(0u, size - 1)(workers_[cur_idx]->random);
    for (std::size_t offset = 0; offset < size; ++offset) {
        if (auto steal_idx = (start_idx + offset) % size; steal_idx != cur_idx) {
            if (auto task = workers_[steal_idx]->queue.TrySteal()) {
                return task;
            }
        }
    }
    return nullptr;
}

std::shared_ptr<Task> Scheduler::TryFindWork() {
    if (auto task = TryPopLocal()) {
        return task;
    }

    if (auto task = global_queue_.TryPop()) {
        return task;
    }

    return TrySteal();
}

std::shared_ptr<Task> Scheduler::Pop() {
    constexpr std::size_t kFastPathBudget = 32;
    auto& count = workers_[current_worker.index]->tasks_since_timer_check;
    if (count < kFastPathBudget) {
        if (auto task = TryFindWork()) {
            ++count;
            return task;
        }
    }

    count = 0;
    std::unique_lock lock(mutex_);
    while (true) {
        ProcessExpiredTimersLocked();

        // Prioritize global work and recheck every queue before parking.
        auto task = global_queue_.TryPop();
        if (!task) {
            task = TryPopLocal();
        }
        if (!task) {
            task = TrySteal();
        }
        if (task) {
            // Hand off remaining work or the next deadline to another worker.
            if (!timers_.empty() || !global_queue_.Empty()) {
                tasks_ready_cv_.notify_one();
            }
            return task;
        }

        if (closed_) {
            return nullptr;
        }

        if (timers_.empty()) {
            tasks_ready_cv_.wait(lock);
        } else {
            auto deadline = timers_.top().deadline;
            tasks_ready_cv_.wait_until(lock, deadline);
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
    tasks_ready_cv_.notify_all();
    for (const auto& task : pending) {
        task->Cancel();
    }
}

}  // namespace async::detail

#include <async/detail/work_stealing_queue.hpp>

#include <utility>

namespace async::detail {

void WorkStealingQueue::Push(std::shared_ptr<Task> task) {
    std::lock_guard lock(mutex_);
    tasks_.push_back(std::move(task));
}

std::shared_ptr<Task> WorkStealingQueue::TryPop() {
    std::lock_guard lock(mutex_);
    if (tasks_.empty()) {
        return nullptr;
    }
    auto task = std::move(tasks_.back());
    tasks_.pop_back();
    return task;
}

std::shared_ptr<Task> WorkStealingQueue::TrySteal() {
    std::lock_guard lock(mutex_);
    if (tasks_.empty()) {
        return nullptr;
    }
    auto task = std::move(tasks_.front());
    tasks_.pop_front();
    return task;
}

bool WorkStealingQueue::Empty() const {
    std::lock_guard lock(mutex_);
    return tasks_.empty();
}

}  // namespace async::detail

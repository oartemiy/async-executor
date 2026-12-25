#include <async/detail/global_queue.hpp>

#include <utility>

namespace async::detail {

void GlobalQueue::Push(std::shared_ptr<Task> task) {
    std::lock_guard lock(mutex_);
    tasks_.push(std::move(task));
}

std::shared_ptr<Task> GlobalQueue::TryPop() {
    std::lock_guard lock(mutex_);
    if (tasks_.empty()) {
        return nullptr;
    }
    auto task = std::move(tasks_.front());
    tasks_.pop();
    return task;
}

bool GlobalQueue::Empty() const {
    std::lock_guard lock(mutex_);
    return tasks_.empty();
}

}  // namespace async::detail

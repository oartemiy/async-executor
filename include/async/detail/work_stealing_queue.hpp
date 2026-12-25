#pragma once

#include <deque>
#include <memory>
#include <mutex>

namespace async {
class Task;
}

namespace async::detail {

class WorkStealingQueue {
public:
    void Push(std::shared_ptr<Task> task);

    std::shared_ptr<Task> TryPop();

    std::shared_ptr<Task> TrySteal();

    bool Empty() const;

private:
    mutable std::mutex mutex_;
    std::deque<std::shared_ptr<Task>> tasks_;
};

}  // namespace async::detail

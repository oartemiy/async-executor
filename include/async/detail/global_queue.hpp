#pragma once

#include <mutex>
#include <queue>
#include <memory>

namespace async {
class Task;
}

namespace async::detail {

class GlobalQueue {
public:
    void Push(std::shared_ptr<Task> task);

    std::shared_ptr<Task> TryPop();

    bool Empty() const;

private:
    mutable std::mutex mutex_;
    std::queue<std::shared_ptr<Task>> tasks_;
};

}  // namespace async::detail

#include <async/executor.hpp>
#include <async/detail/scheduler.hpp>

namespace async {

void Executor::Submit(std::shared_ptr<Task> task) const {
    auto scheduler = scheduler_.lock();
    if (!scheduler || !scheduler->Push(task)) {
        task->Cancel();
    }
}

}  // namespace async

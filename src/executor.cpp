#include <async/detail/scheduler.hpp>
#include <async/executor.hpp>
#include <stdexcept>

namespace async {

Executor::Executor(int num_threads) : scheduler_(std::make_shared<detail::Scheduler>()) {
    if (num_threads <= 0) {
        throw std::runtime_error{"Invalid numbers of threads. Required at least 1 thread"};
    }
    try {
        workers_.reserve(num_threads);
        for (int i = 0; i < num_threads; ++i) {
            workers_.emplace_back(&Executor::WorkerThread, this);
        }
    } catch (...) {
        StartShutdown();
        WaitShutdown();
        throw;
    }
}

void Executor::WorkerThread() {
    while (auto current_task = scheduler_->Pop()) {
        current_task->Execute();
    }
}

std::shared_ptr<Executor> MakeThreadPoolExecutor(int num_threads) {
    return std::make_shared<Executor>(num_threads);
}

void Executor::Submit(std::shared_ptr<Task> task) {
    if (!scheduler_->Push(task)) {
        task->Cancel();
    }
}

void Executor::StartShutdown() { scheduler_->Close(); }

void Executor::WaitShutdown() {
    std::call_once(join_flag_, [this] {
        for (auto& worker : workers_) {
            if (worker.joinable()) {
                worker.join();
            }
        }
    });
}

Executor::~Executor() {
    StartShutdown();
    WaitShutdown();
}

}  // namespace async

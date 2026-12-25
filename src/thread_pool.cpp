#include <async/detail/scheduler.hpp>
#include <async/thread_pool.hpp>
#include <memory>
#include <stdexcept>
#include <thread>

namespace async {

ThreadPool::ThreadPool(int num_threads) : scheduler_(std::make_shared<detail::Scheduler>()) {
    if (num_threads <= 0) {
        throw std::runtime_error{"Invalid numbers of threads. Required at least 1 thread"};
    }
    try {
        workers_.reserve(num_threads);
        for (int i = 0; i < num_threads; ++i) {
            workers_.emplace_back(ThreadPool::WorkerThread, scheduler_);
        }
    } catch (...) {
        StartShutdown();
        WaitShutdown();
        throw;
    }
}

bool ThreadPool::IsWorkerThread() const noexcept {
    return current_scheduler == scheduler_.get();
}

void ThreadPool::WorkerThread(std::shared_ptr<detail::Scheduler> scheduler) {
    current_scheduler = scheduler.get();

    while (auto current_task = scheduler->Pop()) {
        current_task->Execute();
    }

    current_scheduler = nullptr;
}

void ThreadPool::StartShutdown() {
    scheduler_->Close();
}

void ThreadPool::WaitShutdown() {
    if (IsWorkerThread()) {
        throw std::logic_error("Worker cannot wait for its own pool");
    }
    std::call_once(join_flag_, [this] {
        for (auto& worker : workers_) {
            if (worker.joinable()) {
                worker.join();
            }
        }
    });
}

ThreadPool::~ThreadPool() {
    StartShutdown();

    if (IsWorkerThread()) {
        // The current worker cannot join itself. Peers may depend on this task.
        // Each worker owns its scheduler and can drain the queue independently.
        for (auto& worker : workers_) {
            if (worker.joinable()) {
                worker.detach();
            }
        }
    } else {
        WaitShutdown();
    }
}

}  // namespace async

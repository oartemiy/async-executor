#include <async/detail/scheduler.hpp>
#include <async/executor.hpp>
#include <memory>
#include <stdexcept>
#include <thread>

namespace async {

Executor::Executor(int num_threads) : scheduler_(std::make_shared<detail::Scheduler>()) {
    if (num_threads <= 0) {
        throw std::runtime_error{"Invalid numbers of threads. Required at least 1 thread"};
    }
    try {
        workers_.reserve(num_threads);
        for (int i = 0; i < num_threads; ++i) {
            workers_.emplace_back(Executor::WorkerThread, scheduler_);
        }
    } catch (...) {
        StartShutdown();
        WaitShutdown();
        throw;
    }
}

bool Executor::IsWorkerThread() const noexcept {
    return current_scheduler == scheduler_.get();
}

void Executor::WorkerThread(std::shared_ptr<detail::Scheduler> shed) {
    current_scheduler = shed.get();

    while (auto current_task = shed->Pop()) {
        current_task->Execute();
    }

    current_scheduler = nullptr;
}

std::shared_ptr<Executor> MakeThreadPoolExecutor(int num_threads) {
    return std::make_shared<Executor>(num_threads);
}

void Executor::Submit(std::shared_ptr<Task> task) {
    if (!scheduler_->Push(task)) {
        task->Cancel();
    }
}

void Executor::StartShutdown() {
    scheduler_->Close();
}

void Executor::WaitShutdown() {
    if (IsWorkerThread()) {
        throw std::logic_error("Worker cannot wait for its own executor");
    }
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

#pragma once

#include <async/executor.hpp>
#include <cstddef>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace async {

class ThreadPool {
public:
    explicit ThreadPool(int num_threads);

    ThreadPool(const ThreadPool&) = delete;

    ThreadPool& operator=(const ThreadPool&) = delete;

    ThreadPool(ThreadPool&&) = delete;

    ThreadPool& operator=(ThreadPool&&) = delete;

    ~ThreadPool();

    [[nodiscard]] Executor GetExecutor() const noexcept {
        return Executor(scheduler_);
    }
    void StartShutdown();

    void WaitShutdown();

private:
    static void WorkerThread(std::shared_ptr<detail::Scheduler> sched, std::size_t idx);

    bool IsWorkerThread() const noexcept;

    std::shared_ptr<detail::Scheduler> scheduler_;
    std::vector<std::jthread> workers_;
    std::once_flag join_flag_;
};

}  // namespace async

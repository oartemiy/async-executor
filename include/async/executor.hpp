#pragma once

#include <async/future.hpp>
#include <functional>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>
#include "async/detail/scheduler.hpp"

namespace async {

class Executor {
public:
    explicit Executor(int num_threads);
    Executor(const Executor&) = delete;
    Executor& operator=(const Executor&) = delete;
    Executor(Executor&&) = delete;
    Executor& operator=(Executor&&) = delete;
    ~Executor();

    void Submit(std::shared_ptr<Task> task);

    void StartShutdown();
    void WaitShutdown();

    template <class T>
    FuturePtr<T> Invoke(std::function<T()> fn);

    template <class Y, class T>
    FuturePtr<Y> Then(FuturePtr<T> input, std::function<Y()> fn);

    template <class T>
    FuturePtr<std::vector<T>> WhenAll(std::vector<FuturePtr<T>> all);

    template <class T>
    FuturePtr<T> WhenFirst(std::vector<FuturePtr<T>> all);

    template <class T>
    FuturePtr<std::vector<T>> WhenAllBeforeDeadline(std::vector<FuturePtr<T>> all,
                                                    TimePoint deadline);

private:
    static void WorkerThread(std::shared_ptr<detail::Scheduler> sched);

    inline static thread_local detail::Scheduler* current_scheduler = nullptr;

    bool IsWorkerThread() const noexcept;

    std::shared_ptr<detail::Scheduler> scheduler_;
    std::vector<std::jthread> workers_;
    std::once_flag join_flag_;
};

std::shared_ptr<Executor> MakeThreadPoolExecutor(int num_threads);

template <typename T>
FuturePtr<T> Executor::Invoke(std::function<T()> fn) {
    auto future_ptr = std::make_shared<Future<T>>(std::move(fn));
    Submit(future_ptr);
    return future_ptr;
}

template <typename Y, typename T>
FuturePtr<Y> Executor::Then(FuturePtr<T> input, std::function<Y()> fn) {
    auto future_ptr = std::make_shared<Future<Y>>(std::move(fn));
    future_ptr->AddDependency(input);
    Submit(future_ptr);
    return future_ptr;
}

template <class T>
FuturePtr<std::vector<T>> Executor::WhenAll(std::vector<FuturePtr<T>> all) {
    auto future_ptr = std::make_shared<Future<std::vector<T>>>([all] {
        std::vector<T> results;
        results.reserve(all.size());
        for (auto& fut : all) {
            results.emplace_back(fut->Get());
        }
        return results;
    });
    for (auto& fut : all) {
        future_ptr->AddDependency(fut);
    }
    Submit(future_ptr);
    return future_ptr;
}

template <class T>
FuturePtr<T> Executor::WhenFirst(std::vector<FuturePtr<T>> all) {
    if (all.empty()) {
        throw std::runtime_error{"WhenFirst requires at least one future"};
    }
    auto future_ptr = std::make_shared<Future<T>>([all] {
        TimePoint min_time = TimePoint::max();
        FuturePtr<T> min_time_task;
        for (auto& fut : all) {
            auto finished_at = fut->GetFinishedAt();
            if (finished_at && min_time > finished_at.value()) {
                min_time = *finished_at;
                min_time_task = fut;
            }
        }
        return min_time_task->Get();
    });
    for (auto& fut : all) {
        future_ptr->AddTrigger(fut);
    }
    Submit(future_ptr);
    return future_ptr;
}

template <class T>
FuturePtr<std::vector<T>> Executor::WhenAllBeforeDeadline(std::vector<FuturePtr<T>> all,
                                                          TimePoint deadline) {
    auto future_ptr = std::make_shared<Future<std::vector<T>>>([all, deadline] {
        std::vector<T> results;
        results.reserve(all.size());
        for (auto& fut : all) {
            auto finished_at = fut->GetFinishedAt();

            if (finished_at && *finished_at <= deadline) {
                results.emplace_back(fut->Get());
            }
        }
        return results;
    });
    for (auto& fut : all) {
        future_ptr->AddDependency(fut);
    }
    if (!all.empty()) {
        future_ptr->SetTimeTrigger(deadline);
    }
    Submit(future_ptr);
    return future_ptr;
}

}  // namespace async

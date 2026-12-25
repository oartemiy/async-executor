#pragma once

#include <async/future.hpp>
#include <functional>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

namespace async {

class Executor {
public:
    void Submit(std::shared_ptr<Task> task) const;

    template <class T>
    FuturePtr<T> Invoke(std::function<T()> fn) const;

    template <class Y, class T>
    FuturePtr<Y> Then(FuturePtr<T> input, std::function<Y()> fn) const;

    template <class T>
    FuturePtr<std::vector<T>> WhenAll(std::vector<FuturePtr<T>> all) const;

    template <class T>
    FuturePtr<T> WhenFirst(std::vector<FuturePtr<T>> all) const;

    template <class T>
    FuturePtr<std::vector<T>> WhenAllBeforeDeadline(std::vector<FuturePtr<T>> all,
                                                    TimePoint deadline) const;

private:
    friend class ThreadPool;
    explicit Executor(const std::shared_ptr<detail::Scheduler>& scheduler) noexcept
        : scheduler_(scheduler) {
    }
    std::weak_ptr<detail::Scheduler> scheduler_;
};

template <typename T>
FuturePtr<T> Executor::Invoke(std::function<T()> fn) const {
    auto future_ptr = std::make_shared<Future<T>>(std::move(fn));
    Submit(future_ptr);
    return future_ptr;
}

template <typename Y, typename T>
FuturePtr<Y> Executor::Then(FuturePtr<T> input, std::function<Y()> fn) const {
    auto future_ptr = std::make_shared<Future<Y>>(std::move(fn));
    future_ptr->AddDependency(input);
    Submit(future_ptr);
    return future_ptr;
}

template <class T>
FuturePtr<std::vector<T>> Executor::WhenAll(std::vector<FuturePtr<T>> all) const {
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
FuturePtr<T> Executor::WhenFirst(std::vector<FuturePtr<T>> all) const {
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
                                                          TimePoint deadline) const {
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

#pragma once

#include <async/detail/callable_task.hpp>
#include <concepts>
#include <functional>
#include <memory>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>

namespace async {

namespace detail {

template <typename T>
concept Storable =
    std::is_move_constructible_v<std::decay_t<T>> && std::constructible_from<std::decay_t<T>, T&&>;

template <typename F, typename... Args>
using InvokeResult = StopResult<std::decay_t<F>, std::decay_t<Args>&&...>;

template <typename F, typename... Args>
concept FutureCallable = Storable<F> && (Storable<Args> && ...) && requires {
    typename InvokeResult<F, Args...>;
} && (std::is_object_v<InvokeResult<F, Args...>> || std::is_void_v<InvokeResult<F, Args...>>);

template <typename R, typename F, typename... Args>
concept CompatibleCall =
    FutureCallable<F, Args...> &&
    (std::same_as<R, DeduceResult> || std::is_void_v<R> ||
     (std::is_object_v<R> && std::convertible_to<InvokeResult<F, Args...>, R>));

template <class T>
using BatchResult = std::conditional_t<std::is_void_v<T>, void, std::vector<T>>;

template <class T, class Predicate>
BatchResult<T> Collect(const std::vector<FuturePtr<T>>& inputs, Predicate include) {
    if constexpr (std::is_void_v<T>) {
        for (const auto& input : inputs) {
            if (include(input)) {
                input->Get();  // Propagate cancellation and exceptions.
            }
        }
    } else {
        std::vector<T> results;
        results.reserve(inputs.size());
        for (const auto& input : inputs) {
            if (include(input)) {
                results.emplace_back(input->Get());
            }
        }
        return results;
    }
}
}  // namespace detail

class Executor {
public:
    void Submit(std::shared_ptr<Task> task) const;

    template <typename R = detail::DeduceResult, typename F, typename... Args>
        requires detail::CompatibleCall<R, F, Args...>
    auto Invoke(F&& fn, Args&&... args) const;

    template <typename R = detail::DeduceResult, typename T, typename F>
        requires detail::CompatibleCall<R, F>
    auto Then(FuturePtr<T> input, F&& fn) const;

    template <class T>
    FuturePtr<detail::BatchResult<T>> WhenAll(std::vector<FuturePtr<T>> all) const;

    template <class T>
    FuturePtr<T> WhenFirst(std::vector<FuturePtr<T>> all) const;

    template <class T>
    FuturePtr<detail::BatchResult<T>> WhenAllBeforeDeadline(std::vector<FuturePtr<T>> all,
                                                            TimePoint deadline) const;

private:
    friend class ThreadPool;
    explicit Executor(const std::shared_ptr<detail::Scheduler>& scheduler) noexcept
        : scheduler_(scheduler) {
    }
    std::weak_ptr<detail::Scheduler> scheduler_;
};

template <typename R, typename F, typename... Args>
    requires detail::CompatibleCall<R, F, Args...>
auto Executor::Invoke(F&& fn, Args&&... args) const {
    auto wrapper = [func = std::forward<F>(fn), ... values = std::forward<Args>(args)](
                       std::stop_token token) mutable -> decltype(auto) {
        return detail::InvokeWithStop(std::move(token), func, std::move(values)...);
    };
    auto future_ptr = detail::MakeFuture<R>(std::move(wrapper));
    Submit(future_ptr);
    return future_ptr;
}

template <typename R, typename T, typename F>
    requires detail::CompatibleCall<R, F>
auto Executor::Then(FuturePtr<T> input, F&& fn) const {
    auto future_ptr = detail::MakeFuture<R>(std::forward<F>(fn));
    future_ptr->AddDependency(input);
    Submit(future_ptr);
    return future_ptr;
}

template <class T>
FuturePtr<detail::BatchResult<T>> Executor::WhenAll(std::vector<FuturePtr<T>> all) const {
    auto future_ptr = detail::MakeFuture(
        [all] { return detail::Collect(all, [](const auto&) { return true; }); });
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
    auto future_ptr = detail::MakeFuture([all] {
        TimePoint min_time = TimePoint::max();
        FuturePtr<T> min_time_task;
        for (auto& fut : all) {
            auto finished_at = fut->GetFinishedAt();
            if (finished_at && (!min_time_task || *finished_at < min_time)) {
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
FuturePtr<detail::BatchResult<T>> Executor::WhenAllBeforeDeadline(std::vector<FuturePtr<T>> all,
                                                                  TimePoint deadline) const {
    auto future_ptr = detail::MakeFuture([all, deadline] {
        return detail::Collect(all, [deadline](const auto& input) {
            auto finished = input->GetFinishedAt();
            return finished && *finished <= deadline;
        });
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

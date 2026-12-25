#pragma once

#include <async/future.hpp>
#include <concepts>
#include <functional>
#include <stop_token>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>

namespace async::detail {

// Prefer the token overload, matching std::jthread.
template <typename F, typename... Args>
    requires(std::invocable<F&, std::stop_token, Args...> || std::invocable<F&, Args...>)
decltype(auto) InvokeWithStop(std::stop_token token, F& fn, Args&&... args) {
    if constexpr (std::invocable<F&, std::stop_token, Args...>) {
        return std::invoke(fn, std::move(token), std::forward<Args>(args)...);
    } else {
        return std::invoke(fn, std::forward<Args>(args)...);
    }
}

template <typename F, typename... Args>
using StopResult = decltype(InvokeWithStop(std::declval<std::stop_token>(), std::declval<F&>(),
                                           std::declval<Args>()...));

template <typename T, typename F>
class CallableTask final : public Future<T> {
public:
    template <typename G>
    explicit CallableTask(G&& fn) : func_(std::in_place, std::forward<G>(fn)) {
    }

private:
    void Run() override {
        try {
            if constexpr (std::is_void_v<T>) {
                InvokeWithStop(this->GetStopToken(), func_.value());
            } else {
                this->result_.emplace(InvokeWithStop(this->GetStopToken(), func_.value()));
            }
        } catch (...) {
            func_.reset();
            throw;
        }

        func_.reset();
    }

    void OnCanceled() noexcept override {
        func_.reset();
    }

    std::optional<F> func_;
};

struct DeduceResult {};

template <typename T = DeduceResult, typename F>
auto MakeFuture(F&& fn) {
    using Callable = std::decay_t<F>;
    using Result = std::conditional_t<std::is_same_v<T, DeduceResult>, StopResult<Callable>, T>;
    return FuturePtr<Result>{std::make_shared<CallableTask<Result, Callable>>(std::forward<F>(fn))};
}

}  // namespace async::detail

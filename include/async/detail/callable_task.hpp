#pragma once

#include <async/future.hpp>
#include <functional>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>

namespace async::detail {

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
                std::invoke(func_.value());
            } else {
                this->result_.emplace(std::invoke(func_.value()));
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
    using Result =
        std::conditional_t<std::is_same_v<T, DeduceResult>, std::invoke_result_t<Callable&>, T>;
    return FuturePtr<Result>{std::make_shared<CallableTask<Result, Callable>>(std::forward<F>(fn))};
}

}  // namespace async::detail

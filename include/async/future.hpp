#pragma once

#include <async/task.hpp>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <utility>

namespace async {

template <class T>
class Future;

template <class T>
using FuturePtr = std::shared_ptr<Future<T>>;

// Used instead of void in generic code
struct Unit {};

template <class T>
class Future : public Task {
public:
    explicit Future(std::function<T()> fn);

    T Get();

    void Run() override;

private:
    void OnCanceled() noexcept final {
        func_ = nullptr;
    }
    std::function<T()> func_;
    std::optional<T> result_;
};

template <typename T>
Future<T>::Future(std::function<T()> fn) : func_(std::move(fn)) {
}

template <typename T>
void Future<T>::Run() {
    auto func = std::exchange(func_, nullptr);
    result_.emplace(func());
}

template <typename T>
T Future<T>::Get() {
    Wait();

    if (IsFailed()) {
        std::rethrow_exception(GetError());
    }

    if (IsCanceled()) {
        throw std::runtime_error{"Task was cancelled"};
    }

    return result_.value();
}

}  // namespace async

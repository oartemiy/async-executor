#pragma once

#include <async/task.hpp>
#include <async/detail/result_storage.hpp>
#include <memory>
#include <stdexcept>
#include <type_traits>

namespace async {

template <class T>
class Future;

template <class T>
using FuturePtr = std::shared_ptr<Future<T>>;

// Kept for callers that need an explicit unit value.
struct Unit {};

template <typename T>
class Future : public Task, protected detail::ResultStorage<T> {
public:
    T Get();
};

template <typename T>
T Future<T>::Get() {
    Wait();

    if (IsFailed()) {
        std::rethrow_exception(GetError());
    }

    if (IsCanceled()) {
        throw std::runtime_error{"Task was cancelled"};
    }

    if constexpr (!std::is_void_v<T>) {
        return this->result_.value();
    }
}

}  // namespace async

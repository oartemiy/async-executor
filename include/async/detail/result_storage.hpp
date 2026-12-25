#pragma once

#include <optional>

namespace async::detail {

template <typename T>
struct ResultStorage {
    std::optional<T> result_;
};

template <>
struct ResultStorage<void> {};

}  // namespace async::detail
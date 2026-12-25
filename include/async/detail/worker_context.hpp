#pragma once

#include <cstddef>

namespace async::detail {

class Scheduler;

struct WorkerContext {
    Scheduler* scheduler = nullptr;
    std::size_t index = 0;
};

}  // namespace async::detail
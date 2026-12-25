#pragma once

#include <cstddef>
#include <new>
#include <random>
#include "async/detail/work_stealing_queue.hpp"

namespace async::detail {

struct alignas(std::hardware_destructive_interference_size) WorkerState {
    WorkStealingQueue queue;
    std::minstd_rand random;
    std::size_t tasks_since_timer_check = 0;
};

}  // namespace async::detail
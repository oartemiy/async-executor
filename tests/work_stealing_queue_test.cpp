#include <async/detail/work_stealing_queue.hpp>
#include <async/task.hpp>
#include <gtest/gtest.h>

#include <atomic>
#include <barrier>
#include <memory>
#include <thread>
#include <vector>

namespace {
using async::detail::WorkStealingQueue;

struct Item final : async::Task {
    void Run() override {
    }
    std::atomic<int> removals{0};
};

TEST(WorkStealingQueue, EmptyQueue) {
    WorkStealingQueue queue;
    EXPECT_TRUE(queue.Empty());
    EXPECT_EQ(queue.TryPop(), nullptr);
    EXPECT_EQ(queue.TrySteal(), nullptr);
}

TEST(WorkStealingQueue, OwnerPopsLifo) {
    WorkStealingQueue queue;
    auto first = std::make_shared<Item>();
    auto last = std::make_shared<Item>();
    queue.Push(first);
    queue.Push(last);
    EXPECT_FALSE(queue.Empty());
    EXPECT_EQ(queue.TryPop(), last);
    EXPECT_EQ(queue.TryPop(), first);
    EXPECT_TRUE(queue.Empty());
}

TEST(WorkStealingQueue, ThiefStealsFifo) {
    WorkStealingQueue queue;
    auto first = std::make_shared<Item>();
    auto last = std::make_shared<Item>();
    queue.Push(first);
    queue.Push(last);
    EXPECT_EQ(queue.TrySteal(), first);
    EXPECT_EQ(queue.TrySteal(), last);
    EXPECT_TRUE(queue.Empty());
}

TEST(WorkStealingQueue, LastElementRace) {
    constexpr int kRounds = 10000;
    WorkStealingQueue queue;
    std::barrier phase(2);
    std::vector<std::shared_ptr<async::Task>> stolen(kRounds), local(kRounds), items(kRounds);
    std::jthread thief([&] {
        for (int i = 0; i < kRounds; ++i) {
            phase.arrive_and_wait();
            stolen[i] = queue.TrySteal();
            phase.arrive_and_wait();
        }
    });
    for (int i = 0; i < kRounds; ++i) {
        items[i] = std::make_shared<Item>();
        queue.Push(items[i]);
        phase.arrive_and_wait();
        local[i] = queue.TryPop();
        phase.arrive_and_wait();
        EXPECT_TRUE(queue.Empty());
    }
    thief.join();
    for (int i = 0; i < kRounds; ++i) {
        ASSERT_NE(bool(local[i]), bool(stolen[i])) << i;
        ASSERT_EQ(local[i] ? local[i] : stolen[i], items[i]) << i;
    }
}

void CheckRemovals(bool prefill, bool owner_pops) {
    constexpr int kThieves = 4;
    WorkStealingQueue queue;
    std::vector<std::shared_ptr<Item>> items(20000);
    for (auto& item : items) {
        item = std::make_shared<Item>();
        if (prefill) {
            queue.Push(item);
        }
    }
    auto record = [](const std::shared_ptr<async::Task>& task) {
        ++std::static_pointer_cast<Item>(task)->removals;
    };
    std::barrier start(kThieves + 1);
    std::atomic<bool> done{prefill};
    std::vector<std::jthread> thieves;
    for (int i = 0; i < kThieves; ++i) {
        thieves.emplace_back([&] {
            start.arrive_and_wait();
            // An empty queue is temporary until the producer finishes.
            while (!done.load()) {
                if (auto task = queue.TrySteal()) {
                    record(task);
                } else {
                    std::this_thread::yield();
                }
            }
            while (auto task = queue.TrySteal()) {
                record(task);
            }
        });
    }
    start.arrive_and_wait();
    if (!prefill) {
        for (auto& item : items) {
            queue.Push(item);
            if (owner_pops) {
                if (auto task = queue.TryPop()) {
                    record(task);
                }
            }
        }
        done = true;
    }
    for (auto& thief : thieves) {
        thief.join();
    }
    EXPECT_TRUE(queue.Empty());
    for (std::size_t i = 0; i < items.size(); ++i) {
        ASSERT_EQ(items[i]->removals.load(), 1) << i;
    }
}

TEST(WorkStealingQueue, MultipleThieves) {
    CheckRemovals(true, false);
}

TEST(WorkStealingQueue, ConcurrentPushAndSteal) {
    CheckRemovals(false, false);
}

TEST(WorkStealingQueue, ConcurrentPushPopAndSteal) {
    CheckRemovals(false, true);
}
}  // namespace

#include <async/thread_pool.hpp>
#include <gtest/gtest.h>

#include <atomic>
#include <barrier>
#include <chrono>
#include <future>
#include <thread>
#include <vector>

namespace {
using namespace std::chrono_literals;

TEST(WorkStealing, IdleWorkerStealsTask) {
    async::ThreadPool pool(2);
    auto executor = pool.GetExecutor();
    auto parent = executor.Invoke([executor] {
        auto signal = std::make_shared<std::promise<std::thread::id>>();
        auto done = signal->get_future();
        executor.Invoke([signal] { signal->set_value(std::this_thread::get_id()); });
        return done.wait_for(2s) == std::future_status::ready &&
               done.get() != std::this_thread::get_id();
    });
    EXPECT_TRUE(parent->Get());
}

TEST(WorkStealing, CrossPoolSubmission) {
    async::ThreadPool source(1);
    async::ThreadPool target(1);
    auto other = target.GetExecutor();
    auto expected = other.Invoke([] { return std::this_thread::get_id(); })->Get();
    auto parent = source.GetExecutor().Invoke(
        [other] { return other.Invoke([] { return std::this_thread::get_id(); }); });
    EXPECT_EQ(parent->Get()->Get(), expected);
}

struct Tree {
    static constexpr int kNodes = 4095;
    std::vector<std::atomic<int>> visits = std::vector<std::atomic<int>>(kNodes);
    std::atomic<int> remaining{kNodes};
    std::promise<void> finished;

    void Submit(async::Executor executor, int index) {
        executor.Invoke([this, executor, index] {
            if (++visits[index] != 1) {
                return;
            }
            if (2 * index + 2 < kNodes) {
                Submit(executor, 2 * index + 1);
                Submit(executor, 2 * index + 2);
            }
            if (--remaining == 0) {
                finished.set_value();
            }
        });
    }
};

TEST(WorkStealing, RecursiveSubmissionExecutesEachNodeOnce) {
    Tree tree;
    async::ThreadPool pool(4);
    auto done = tree.finished.get_future();
    tree.Submit(pool.GetExecutor(), 0);
    EXPECT_EQ(done.wait_for(5s), std::future_status::ready);
    pool.StartShutdown();
    pool.WaitShutdown();
    for (int i = 0; i < Tree::kNodes; ++i) {
        ASSERT_EQ(tree.visits[i].load(), 1) << i;
    }
}

TEST(WorkStealing, ShutdownDrainsLocalQueue) {
    std::atomic<int> runs{0};
    async::ThreadPool pool(1);
    auto executor = pool.GetExecutor();
    auto parent = executor.Invoke([&] {
        for (int i = 0; i < 1000; ++i) {
            executor.Invoke([&runs] { ++runs; });
        }
        pool.StartShutdown();
    });
    parent->Get();
    pool.WaitShutdown();
    EXPECT_EQ(runs.load(), 1000);
}

TEST(WorkStealing, ConcurrentSubmitAndShutdown) {
    constexpr int kCount = 256;
    for (int round = 0; round < 20; ++round) {
        std::barrier race(3);
        std::vector<std::atomic<int>> calls(kCount);
        std::vector<async::FuturePtr<void>> tasks(kCount);
        async::ThreadPool pool(2);
        auto executor = pool.GetExecutor();
        auto submit = [&](int start) {
            race.arrive_and_wait();
            for (int i = start; i < kCount; i += 2) {
                tasks[i] = executor.Invoke([&, i] { ++calls[i]; });
            }
        };
        auto internal = executor.Invoke([&] { submit(0); });
        std::jthread external(submit, 1);
        race.arrive_and_wait();
        pool.StartShutdown();
        external.join();
        pool.WaitShutdown();
        internal->Get();
        for (int i = 0; i < kCount; ++i) {
            ASSERT_TRUE(tasks[i]->IsCompleted() || tasks[i]->IsCanceled());
            ASSERT_EQ(calls[i].load(), tasks[i]->IsCompleted() ? 1 : 0);
        }
    }
}
}  // namespace

#include <async/executor.hpp>
#include <gtest/gtest.h>

TEST(Executor, ChainsOnSingleWorker) {
    async::Executor pool(1);
    auto first = pool.Invoke<int>([] { return 21; });
    auto second = pool.Then<int>(first, [first] { return first->Get() * 2; });
    EXPECT_EQ(second->Get(), 42);
}

TEST(Executor, ClosedPoolRejectsNewTasks) {
    async::Executor pool(2);
    pool.StartShutdown();
    auto rejected = pool.Invoke<int>([] { return 7; });
    EXPECT_TRUE(rejected->IsCanceled());
    pool.WaitShutdown();
    pool.WaitShutdown();
}

TEST(Executor, TimerReleasesTaskWithOutstandingDependency) {
    async::Executor pool(1);
    auto pending = std::make_shared<async::Future<int>>([] { return 5; });
    auto result = pool.WhenAllBeforeDeadline<int>({pending}, async::Clock::now() +
                                                                 std::chrono::milliseconds(5));
    EXPECT_TRUE(result->Get().empty());
    EXPECT_FALSE(pending->IsFinished());
}

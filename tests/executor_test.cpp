#include <async/thread_pool.hpp>
#include <gtest/gtest.h>

TEST(Executor, ChainsOnSingleWorker) {
    async::ThreadPool pool(1);
    auto first = pool.GetExecutor().Invoke<int>([] { return 21; });
    auto second = pool.GetExecutor().Then<int>(first, [first] { return first->Get() * 2; });
    EXPECT_EQ(second->Get(), 42);
}

TEST(Executor, ClosedPoolRejectsNewTasks) {
    async::ThreadPool pool(2);
    pool.StartShutdown();
    auto rejected = pool.GetExecutor().Invoke<int>([] { return 7; });
    EXPECT_TRUE(rejected->IsCanceled());
    pool.WaitShutdown();
    pool.WaitShutdown();
}

TEST(Executor, TimerReleasesTaskWithOutstandingDependency) {
    async::ThreadPool pool(1);
    auto pending = async::detail::MakeFuture([] { return 5; });
    auto result = pool.GetExecutor().WhenAllBeforeDeadline<int>(
        {pending}, async::Clock::now() + std::chrono::milliseconds(5));
    EXPECT_TRUE(result->Get().empty());
    EXPECT_FALSE(pending->IsFinished());
}

namespace {
template <typename F>
concept CanInvoke = requires(const async::Executor& executor, F&& fn) {
    executor.Invoke(std::forward<F>(fn));
};

struct RefQualified {
    int operator()() & { return 42; }
    double operator()() && { return 0.5; }
};

static_assert(CanInvoke<RefQualified>);
static_assert(!CanInvoke<int>);
static_assert(!CanInvoke<decltype([](int x) { return x; })>);
static_assert(CanInvoke<decltype([] {})>);
static_assert(CanInvoke<decltype([ptr = std::make_unique<int>(1)] { return *ptr; })>);

TEST(Executor, InvokeDeducesStoredCallableResult) {
    async::ThreadPool pool(1);
    auto result = pool.GetExecutor().Invoke(RefQualified{});
    static_assert(std::same_as<decltype(result), async::FuturePtr<int>>);
    EXPECT_EQ(result->Get(), 42);
}
}  // namespace

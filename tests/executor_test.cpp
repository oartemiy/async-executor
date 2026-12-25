#include <future>
#include <thread>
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

TEST(Executor, BusyLocalQueueYieldsToGlobalWorkAndTimers) {
    using namespace std::chrono_literals;
    int executed = 0;
    std::promise<void> release;
    auto gate = release.get_future();
    async::ThreadPool pool(1);
    auto executor = pool.GetExecutor();
    auto producer = executor.Invoke([&] {
        gate.wait();
        for (int i = 0; i < 128; ++i) {
            executor.Invoke([&] { ++executed; });
        }
    });
    auto global = executor.Invoke([&] { return executed; });
    auto timer = async::detail::MakeFuture([&] { return executed; });
    auto deadline = async::Clock::now() + 20ms;
    timer->SetTimeTrigger(deadline);
    executor.Submit(timer);
    std::this_thread::sleep_until(deadline);
    release.set_value();
    producer->Get();
    EXPECT_LE(global->Get(), 32);
    EXPECT_LE(timer->Get(), 64);
}

TEST(Executor, ExpiredTimersWakeAnotherWorker) {
    using namespace std::chrono_literals;
    std::promise<void> started;
    auto signal = started.get_future();
    async::ThreadPool pool(2);
    auto executor = pool.GetExecutor();
    auto first = async::detail::MakeFuture([&] {
        return signal.wait_for(2s) == std::future_status::ready;
    });
    auto second = async::detail::MakeFuture([&] { started.set_value(); });
    auto deadline = async::Clock::now() + 30ms;
    first->SetTimeTrigger(deadline);
    second->SetTimeTrigger(deadline + 10ms);
    executor.Submit(first);
    executor.Submit(second);
    EXPECT_TRUE(first->Get());
    second->Get();
}

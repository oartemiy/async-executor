#include <async/thread_pool.hpp>
#include <gtest/gtest.h>

#include <chrono>
#include <concepts>
#include <functional>
#include <memory>
#include <stdexcept>

namespace {
using namespace std::chrono_literals;
using VoidPtr = async::FuturePtr<void>;
struct VoidFuture : testing::Test {
    async::ThreadPool pool{1};
    async::Executor executor = pool.GetExecutor();
};

TEST_F(VoidFuture, MoveOnlyCallbackWithArguments) {
    int value = 0;
    auto f =
        executor.Invoke([p = std::make_unique<int>(42)](int& out) { out = *p; }, std::ref(value));
    static_assert(std::same_as<decltype(f), VoidPtr>);
    static_assert(std::same_as<decltype(f->Get()), void>);
    f->Get();
    f->Get();
    EXPECT_EQ(value, 42);
}

TEST_F(VoidFuture, ExplicitVoidDiscardsValues) {
    auto a = executor.Invoke<void>([] { return 1; });
    auto b = executor.Then<void>(a, [] { return 2; });
    static_assert(std::same_as<decltype(a), VoidPtr>);
    static_assert(std::same_as<decltype(b), VoidPtr>);
    b->Get();
    EXPECT_TRUE(a->IsCompleted());
}

TEST_F(VoidFuture, ContinuationsInBothDirections) {
    auto a = executor.Invoke([] { return 42; });
    auto b = executor.Then(a, [a] { EXPECT_EQ(a->Get(), 42); });
    auto c = executor.Then(b, [b] {
        b->Get();
        return 7;
    });
    static_assert(std::same_as<decltype(b), VoidPtr>);
    EXPECT_EQ(c->Get(), 7);
}

TEST_F(VoidFuture, AllWaitsForBoth) {
    auto a = async::detail::MakeFuture([] {});
    auto b = async::detail::MakeFuture([] {});
    auto both = executor.WhenAll<void>({a, b});
    static_assert(std::same_as<decltype(both), VoidPtr>);
    executor.Submit(a);
    executor.Invoke([] {})->Get();
    EXPECT_FALSE(both->IsFinished());
    executor.Submit(b);
    both->Get();
    EXPECT_TRUE(b->IsCompleted());
}

TEST_F(VoidFuture, ExceptionsPropagate) {
    auto bad = executor.Invoke([] { throw std::logic_error("failed"); });
    EXPECT_THROW(bad->Get(), std::logic_error);
    EXPECT_THROW(executor.WhenAll<void>({bad})->Get(), std::logic_error);
    EXPECT_THROW(executor.WhenAllBeforeDeadline<void>({bad}, async::Clock::now() + 1h)->Get(),
                 std::logic_error);
}

TEST_F(VoidFuture, FirstPropagatesCancellation) {
    auto pending = async::detail::MakeFuture([] {});
    auto canceled = async::detail::MakeFuture([] {});
    auto first = executor.WhenFirst<void>({pending, canceled});
    static_assert(std::same_as<decltype(first), VoidPtr>);
    canceled->Cancel();
    EXPECT_THROW(canceled->Get(), std::runtime_error);
    EXPECT_THROW(first->Get(), std::runtime_error);
    EXPECT_FALSE(pending->IsFinished());
}

TEST_F(VoidFuture, DeadlineSkipsUnfinishedInputs) {
    auto pending = async::detail::MakeFuture([] {});
    auto ready = executor.Invoke([] {});
    auto deadline = async::Clock::now() + 5ms;
    auto batch = executor.WhenAllBeforeDeadline<void>({ready, pending}, deadline);
    static_assert(std::same_as<decltype(batch), VoidPtr>);
    batch->Get();
    EXPECT_GE(async::Clock::now(), deadline);
    EXPECT_FALSE(pending->IsFinished());
}

TEST_F(VoidFuture, DeadlineIgnoresLateFailure) {
    auto deadline = async::Clock::now() - 1s;
    auto late = executor.Invoke([] { throw std::logic_error("late"); });
    late->Wait();
    executor.WhenAllBeforeDeadline<void>({late}, deadline)->Get();
}

TEST_F(VoidFuture, EmptyBatches) {
    executor.WhenAll<void>({})->Get();
    executor.WhenAllBeforeDeadline<void>({}, async::Clock::now() + 1h)->Get();
    EXPECT_THROW(executor.WhenFirst<void>({}), std::runtime_error);
}
}  // namespace

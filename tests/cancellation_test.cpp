#include <async/thread_pool.hpp>
#include <gtest/gtest.h>
#include <atomic>
#include <future>
#include <memory>
#include <stop_token>
#include <thread>
#include <vector>

namespace {
struct Cancellation : testing::Test {
    async::ThreadPool pool{1};
    async::Executor executor = pool.GetExecutor();
};

TEST_F(Cancellation, CancelPendingSkipsBody) {
    auto dep = async::detail::MakeFuture([] {});
    auto task = executor.Then(dep, [](std::stop_token) { ADD_FAILURE(); });
    auto token = task->GetStopToken();
    task->Cancel();
    task->Cancel();
    EXPECT_TRUE(token.stop_requested());
    EXPECT_THROW(task->Get(), async::TaskCancelled);
    EXPECT_TRUE(task->IsCanceled());
}

TEST_F(Cancellation, RequestDoesNotFinishRunningTask) {
    std::promise<void> started, release;
    auto task = executor.Invoke(
        [&](std::stop_token token, std::unique_ptr<int> n) {
            started.set_value();
            release.get_future().wait();
            return token.stop_requested() ? *n : -1;
        },
        std::make_unique<int>(42));
    started.get_future().wait();
    task->Cancel();
    EXPECT_TRUE(task->IsStopRequested());
    EXPECT_FALSE(task->IsFinished());
    release.set_value();
    EXPECT_EQ(task->Get(), 42);
    EXPECT_TRUE(task->IsCompleted());
}

TEST_F(Cancellation, ContinuationCanAcknowledgeStop) {
    std::promise<void> started, stop;
    auto input = executor.Invoke([] {});
    auto task = executor.Then(input, [&](std::stop_token token) {
        std::stop_callback callback(token, [&] { stop.set_value(); });
        started.set_value();
        stop.get_future().wait();
        throw async::TaskCancelled{};
    });
    auto next = executor.Then(task, [] { return 7; });
    started.get_future().wait();
    task->Cancel();
    EXPECT_THROW(task->Get(), async::TaskCancelled);
    EXPECT_TRUE(task->IsCanceled());
    EXPECT_FALSE(input->IsStopRequested());
    EXPECT_EQ(next->Get(), 7);
}

TEST_F(Cancellation, ConcurrentRequestsAndReentrantCallback) {
    std::promise<void> started, release;
    auto task = executor.Invoke([&] {
        started.set_value();
        release.get_future().wait();
        return 1;
    });
    started.get_future().wait();
    std::atomic<int> calls{0};
    std::stop_callback callback(task->GetStopToken(), [&] {
        ++calls;
        EXPECT_FALSE(task->IsFinished());
        task->Cancel();
    });
    {
        std::vector<std::jthread> callers;
        for (int i = 0; i < 8; ++i) {
            callers.emplace_back([task] { task->Cancel(); });
        }
    }
    release.set_value();
    EXPECT_EQ(task->Get(), 1);
    EXPECT_EQ(calls.load(), 1);
}

TEST_F(Cancellation, OrdinaryFailureAfterRequestIsStillFailure) {
    std::promise<void> started, release;
    auto task = executor.Invoke([&](std::stop_token) {
        started.set_value();
        release.get_future().wait();
        throw std::logic_error("failure");
    });
    started.get_future().wait();
    task->Cancel();
    release.set_value();
    EXPECT_THROW(task->Get(), std::logic_error);
    EXPECT_TRUE(task->IsFailed());
}

TEST_F(Cancellation, TokenPreferredAndScopedToTask) {
    struct Both {
        int operator()() const {
            return 0;
        }
        std::stop_token operator()(std::stop_token token) const {
            return token;
        }
    };
    auto a = executor.Invoke(Both{});
    auto b = executor.Invoke(Both{});
    EXPECT_EQ(a->Get(), a->GetStopToken());
    EXPECT_NE(a->Get(), b->Get());
    a->Cancel();
    EXPECT_FALSE(a->IsStopRequested());
}
}  // namespace

#include <async/executor.hpp>
#include <gtest/gtest.h>

#include <chrono>
#include <future>
#include <memory>
#include <stdexcept>

namespace {
using namespace std::chrono_literals;

TEST(ExecutorLifetime, ExternalDestructorJoinsWorkers) {
    std::promise<void> exited;
    auto done = exited.get_future();
    {
        async::Executor pool(1);
        pool.Invoke<int>([&] {
            exited.set_value_at_thread_exit();
            return 1;
        });
    }
    EXPECT_EQ(done.wait_for(0s), std::future_status::ready);
}

TEST(ExecutorLifetime, LastOwnerReleasedOnWorkerDrainsQueue) {
    auto pool = async::MakeThreadPoolExecutor(1);
    std::weak_ptr<async::Executor> weak = pool;
    std::promise<void> release;
    auto gate = release.get_future().share();
    auto exited = std::make_shared<std::promise<void>>();
    auto done = exited->get_future();

    auto first = pool->Invoke<int>([pool, gate, exited]() mutable {
        gate.wait();
        exited->set_value_at_thread_exit();
        pool.reset();
        return 1;
    });
    auto queued = pool->Invoke<bool>([weak] { return weak.expired(); });
    pool.reset();
    release.set_value();

    ASSERT_EQ(done.wait_for(5s), std::future_status::ready);
    EXPECT_EQ(first->Get(), 1);
    EXPECT_TRUE(queued->Get());
}

TEST(ExecutorLifetime, WorkerDestructionDoesNotJoinBlockedPeer) {
    auto pool = async::MakeThreadPoolExecutor(2);
    auto started = std::make_shared<std::promise<void>>();
    auto running = started->get_future();
    auto signal = std::make_shared<std::promise<void>>();
    auto gate = signal->get_future().share();
    auto peer_exit = std::make_shared<std::promise<void>>();
    auto owner_exit = std::make_shared<std::promise<void>>();
    auto peer_done = peer_exit->get_future();
    auto owner_done = owner_exit->get_future();

    auto peer = pool->Invoke<int>([started, gate, peer_exit] {
        peer_exit->set_value_at_thread_exit();
        started->set_value();
        gate.wait();
        return 2;
    });
    running.wait();
    std::promise<void> release;
    auto ready = release.get_future().share();
    auto owner = pool->Invoke<int>([pool, ready, signal, owner_exit]() mutable {
        owner_exit->set_value_at_thread_exit();
        ready.wait();
        pool.reset();
        signal->set_value();
        return 1;
    });
    pool.reset();
    release.set_value();

    ASSERT_EQ(owner_done.wait_for(5s), std::future_status::ready);
    ASSERT_EQ(peer_done.wait_for(5s), std::future_status::ready);
    EXPECT_EQ(owner->Get() + peer->Get(), 3);
}

TEST(ExecutorLifetime, WorkerCannotWaitForOwnPool) {
    async::Executor pool(1);
    auto task = pool.Invoke<int>([&pool] {
        pool.WaitShutdown();
        return 0;
    });
    EXPECT_THROW(task->Get(), std::logic_error);
    pool.StartShutdown();
    pool.WaitShutdown();
}

TEST(ExecutorLifetime, WorkerCanJoinAnotherPool) {
    async::Executor first(1);
    async::Executor second(1);
    auto task = first.Invoke<int>([&second] {
        second.StartShutdown();
        second.WaitShutdown();
        return 42;
    });
    EXPECT_EQ(task->Get(), 42);
}
}  // namespace

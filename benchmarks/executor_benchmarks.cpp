#include <async/thread_pool.hpp>
#include <benchmark/benchmark.h>

#include <algorithm>
#include <barrier>
#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;
constexpr int kBatch = 1024;

class EmptyTask final : public async::Task {
    void Run() override {
    }
};

void BM_CreateTask(benchmark::State& state) {
    for (auto _ : state) {
        auto task = std::make_shared<EmptyTask>();
        benchmark::DoNotOptimize(task);
    }
}
BENCHMARK(BM_CreateTask)->UseRealTime();

void BM_InvokeGet(benchmark::State& state) {
    async::ThreadPool pool(state.range(0));
    auto executor = pool.GetExecutor();
    for (auto _ : state) {
        auto value = executor.Invoke([] { return 42; })->Get();
        benchmark::DoNotOptimize(value);
    }
}
BENCHMARK(BM_InvokeGet)->Arg(1)->Arg(4)->UseRealTime();

// Time only the submission loop. Workers may consume tasks concurrently.
void BM_Submit(benchmark::State& state) {
    async::ThreadPool pool(state.range(0));
    auto executor = pool.GetExecutor();
    for (auto _ : state) {
        std::vector<std::shared_ptr<EmptyTask>> tasks;
        tasks.reserve(kBatch);
        for (int i = 0; i < kBatch; ++i) {
            tasks.push_back(std::make_shared<EmptyTask>());
        }
        const auto start = Clock::now();
        for (auto& task : tasks) {
            executor.Submit(task);
        }
        state.SetIterationTime(std::chrono::duration<double>(Clock::now() - start).count());
        for (auto& task : tasks) {
            task->Wait();
        }
    }
    state.SetItemsProcessed(state.iterations() * kBatch);
}
BENCHMARK(BM_Submit)->Arg(1)->Arg(2)->Arg(4)->Arg(8)->UseManualTime();

// Persistent producers share one executor. Each round processes exactly kBatch tasks.
void BM_Throughput(benchmark::State& state) {
    async::ThreadPool pool(state.range(0));
    auto executor = pool.GetExecutor();
    const int count = state.range(1);
    std::barrier start(count + 1), done(count + 1);
    bool quit = false;  // Published through the start barrier.
    std::vector<std::jthread> producers;
    for (int i = 0; i < count; ++i) {
        producers.emplace_back([&] {
            std::vector<async::FuturePtr<void>> tasks;
            tasks.reserve(kBatch / count);
            while (true) {
                start.arrive_and_wait();
                if (quit) {
                    return;
                }
                for (int j = 0; j < kBatch / count; ++j) {
                    tasks.push_back(executor.Invoke([] {}));
                }
                for (auto& task : tasks) {
                    task->Get();
                }
                tasks.clear();
                done.arrive_and_wait();
            }
        });
    }
    for (auto _ : state) {
        start.arrive_and_wait();
        done.arrive_and_wait();
    }
    quit = true;
    start.arrive_and_wait();
    state.SetItemsProcessed(state.iterations() * kBatch);
}
BENCHMARK(BM_Throughput)
    ->ArgsProduct({{1, 2, 4, 8}, {1, 4}})
    ->ArgNames({"workers", "producers"})
    ->UseRealTime();

std::uint64_t Compute(std::uint64_t x) {
    for (int i = 0; i < 8192; ++i) {
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
    }
    return x;
}

void BM_ComputeBatch(benchmark::State& state) {
    constexpr int size = 128;
    const int workers = state.range(0);
    auto pool = workers ? std::make_unique<async::ThreadPool>(workers) : nullptr;
    std::vector<async::FuturePtr<std::uint64_t>> tasks;
    tasks.reserve(size);
    std::uint64_t seed = 1;
    for (auto _ : state) {
        std::uint64_t sum = 0;
        if (!pool) {
            for (int i = 0; i < size; ++i) {
                sum += Compute(seed + i);
            }
        } else {
            auto executor = pool->GetExecutor();
            for (int i = 0; i < size; ++i) {
                tasks.push_back(executor.Invoke(Compute, seed + i));
            }
            for (auto& task : tasks) {
                sum += task->Get();
            }
            tasks.clear();
        }
        ++seed;
        benchmark::DoNotOptimize(sum);
    }
    state.SetItemsProcessed(state.iterations() * size);
}
BENCHMARK(BM_ComputeBatch)->Arg(0)->Arg(1)->Arg(2)->Arg(4)->Arg(8)->UseRealTime();

void BM_ThenChain(benchmark::State& state) {
    async::ThreadPool pool(4);
    auto executor = pool.GetExecutor();
    for (auto _ : state) {
        auto tail = executor.Invoke([] {});
        for (int i = 0; i < state.range(0); ++i) {
            tail = executor.Then(tail, [] {});
        }
        tail->Get();
    }
}
BENCHMARK(BM_ThenChain)->Arg(8)->Arg(64)->UseRealTime();

void ReportPercentiles(benchmark::State& state, std::vector<double>& samples) {
    if (samples.empty()) {
        return;
    }
    std::sort(samples.begin(), samples.end());
    for (int p : {50, 95, 99}) {
        state.counters["p" + std::to_string(p) + "_ns"] = samples[(samples.size() * p - 1) / 100];
    }
}

void BM_Latency(benchmark::State& state) {
    async::ThreadPool pool(1);
    auto executor = pool.GetExecutor();
    std::vector<double> samples;
    for (auto _ : state) {
        const auto target = Clock::now();
        auto task = executor.Invoke([] { return Clock::now(); });
        auto elapsed = task->Get() - target;
        samples.push_back(std::chrono::duration<double, std::nano>(elapsed).count());
        state.SetIterationTime(std::chrono::duration<double>(elapsed).count());
    }
    ReportPercentiles(state, samples);
}
BENCHMARK(BM_Latency)->Iterations(10000)->UseManualTime();

class TimedTask final : public async::Task {
public:
    async::TimePoint started;
    void Run() override {
        started = async::Clock::now();
    }
};

void BM_TimerLateness(benchmark::State& state) {
    async::ThreadPool pool(1);
    auto executor = pool.GetExecutor();
    std::vector<double> samples;
    for (auto _ : state) {
        auto task = std::make_shared<TimedTask>();
        const auto deadline = async::Clock::now() + std::chrono::microseconds(state.range(0));
        task->SetTimeTrigger(deadline);
        executor.Submit(task);
        task->Wait();
        if (task->started < deadline) {
            state.SkipWithError("Task started before deadline");
            return;
        }
        const auto late = task->started - deadline;
        samples.push_back(std::chrono::duration<double, std::nano>(late).count());
        state.SetIterationTime(std::chrono::duration<double>(late).count());
    }
    ReportPercentiles(state, samples);
}
BENCHMARK(BM_TimerLateness)
    ->ArgName("delay_us")
    ->Arg(100)
    ->Arg(1000)
    ->Iterations(500)
    ->UseManualTime();
}  // namespace

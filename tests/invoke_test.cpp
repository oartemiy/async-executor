#include <async/thread_pool.hpp>
#include <gtest/gtest.h>

#include <concepts>
#include <functional>
#include <future>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

namespace {
template <class F, class... Args>
concept SupportsInvoke = requires(const async::Executor& executor, F&& fn, Args&&... args) {
    executor.Invoke(std::forward<F>(fn), std::forward<Args>(args)...);
};

int Subtract(int a, int b) {
    return a - b;
}

int Increment(int& n) {
    return ++n;
}

static_assert(SupportsInvoke<decltype(Subtract), int, int>);
static_assert(!SupportsInvoke<decltype(Subtract), int>);
static_assert(!SupportsInvoke<decltype(Subtract), int, std::string>);
static_assert(!SupportsInvoke<decltype(Increment), int&>);
static_assert(SupportsInvoke<decltype(Increment), std::reference_wrapper<int>>);
static_assert(
    SupportsInvoke<decltype([](std::unique_ptr<int> p) { return *p; }), std::unique_ptr<int>>);

struct VariadicInvoke : testing::Test {
    async::ThreadPool pool{1};
    const async::Executor executor = pool.GetExecutor();
};

TEST_F(VariadicInvoke, PreservesFreeFunctionArgumentOrder) {
    auto result = executor.Invoke(Subtract, 50, 8);
    static_assert(std::same_as<decltype(result), async::FuturePtr<int>>);
    EXPECT_EQ(result->Get(), 42);
}

TEST_F(VariadicInvoke, AcceptsMixedArgumentTypes) {
    auto result = executor.Invoke(
        [](std::string text, char sep, int n) { return text + sep + std::to_string(n); }, "answer",
        '=', 42);
    static_assert(std::same_as<decltype(result), async::FuturePtr<std::string>>);
    EXPECT_EQ(result->Get(), "answer=42");
}

TEST_F(VariadicInvoke, CopiesLvaluesBeforeExecution) {
    std::promise<void> release;
    auto blocker = executor.Invoke([gate = release.get_future().share()] {
        gate.wait();
        return 0;
    });
    std::string input = "original";
    auto result = executor.Invoke([](std::string value) { return value; }, input);
    EXPECT_EQ(input, "original");
    input = "changed";
    release.set_value();
    EXPECT_EQ(result->Get(), "original");
}

TEST_F(VariadicInvoke, MutatesExplicitReference) {
    int value = 41;
    EXPECT_EQ(executor.Invoke(Increment, std::ref(value))->Get(), 42);
    EXPECT_EQ(value, 42);
}

TEST_F(VariadicInvoke, CallsMemberOnReferencedObject) {
    struct Counter {
        int value = 0;
        int Add(int n) & {
            return value += n;
        }
    } counter;
    EXPECT_EQ(executor.Invoke(&Counter::Add, std::ref(counter), 42)->Get(), 42);
    EXPECT_EQ(counter.value, 42);
}

TEST_F(VariadicInvoke, InvokesLvalueFunctorWithRvalueArgument) {
    struct Consume {
        int operator()(std::string&& s) & {
            return std::stoi(s);
        }
    };
    auto result = executor.Invoke(Consume{}, std::string("42"));
    EXPECT_EQ(result->Get(), 42);
}

TEST_F(VariadicInvoke, PropagatesException) {
    auto result =
        executor.Invoke([](int n) -> int { throw std::out_of_range(std::to_string(n)); }, 42);
    EXPECT_THROW(result->Get(), std::out_of_range);
}
}  // namespace

namespace {
TEST_F(VariadicInvoke, MoveOnlyCaptureAndContinuation) {
    auto first = executor.Invoke([p = std::make_unique<int>(40)] { return *p; });
    auto second =
        executor.Then(first, [first, p = std::make_unique<int>(2)] { return first->Get() + *p; });
    static_assert(std::same_as<decltype(second), async::FuturePtr<int>>);
    EXPECT_EQ(second->Get(), 42);
    EXPECT_EQ(second->Get(), 42);
}

TEST_F(VariadicInvoke, TransfersUniqueArgument) {
    auto ptr = std::make_unique<int>(42);
    auto result = executor.Invoke<int>([](std::unique_ptr<int> p) { return *p; }, std::move(ptr));
    EXPECT_FALSE(ptr);
    EXPECT_EQ(result->Get(), 42);
}

TEST_F(VariadicInvoke, ReleasesMoveOnlyCaptureOnSuccessAndFailure) {
    for (bool fail : {false, true}) {
        auto token = std::make_shared<int>(42);
        std::weak_ptr<int> weak = token;
        auto result =
            executor.Invoke([p = std::make_unique<std::shared_ptr<int>>(std::move(token)), fail] {
                if (fail) {
                    throw std::runtime_error("failure");
                }
                return **p;
            });
        result->Wait();
        EXPECT_TRUE(weak.expired());
        if (fail) {
            EXPECT_THROW(result->Get(), std::runtime_error);
        } else {
            EXPECT_EQ(result->Get(), 42);
        }
    }
}

TEST_F(VariadicInvoke, ReleasesMoveOnlyContinuationOnCancel) {
    auto pending = async::detail::MakeFuture([] { return 1; });
    auto token = std::make_shared<int>(42);
    std::weak_ptr<int> weak = token;
    auto result = executor.Then<int>(
        pending, [p = std::make_unique<std::shared_ptr<int>>(std::move(token))] { return **p; });
    EXPECT_FALSE(weak.expired());
    result->Cancel();
    EXPECT_TRUE(weak.expired());
}
}  // namespace

# async-executor

A C++20 thread pool with task dependencies, triggers, deadlines and composable futures.
This project grew out of a concurrency course assignment.

## Build and test

Requires CMake 3.24+, a C++20 compiler with std::jthread support and GoogleTest for tests.
Use -DBUILD_TESTING=OFF to build only the library.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

### Sanitizers

Use separate build directories for AddressSanitizer and ThreadSanitizer.
Both the library and tests are instrumented.

```sh
for mode in address thread; do
    cmake -S . -B "build-$mode" -DCMAKE_BUILD_TYPE=Debug -DASYNC_EXECUTOR_SANITIZER="$mode"
    cmake --build "build-$mode" --parallel
    ctest --test-dir "build-$mode" --output-on-failure
done
```

## Example

Link the CMake target `async::executor` after including this project with `add_subdirectory`.

```cpp
#include <async/thread_pool.hpp>
#include <iostream>

int main() {
    async::ThreadPool pool(2);
    auto executor = pool.GetExecutor();
    auto input = executor.Invoke<int>([] { return 21; });
    auto result = executor.Then<int>(input, [input] { return input->Get() * 2; });
    std::cout << result->Get() << '\n';
}
```

## Execution and lifetime

ThreadPool owns the workers and scheduler. GetExecutor returns a copyable submission
handle backed by a weak reference. Capture that handle by value in callbacks.
Capturing a shared owner of ThreadPool itself can create a cycle with pending work.
Submitting through a handle after shutdown or pool destruction cancels a new task.
Cancellation releases the callback of a future that has not started.

To migrate, replace `Executor pool(n)` or `MakeThreadPoolExecutor(n)` with
`ThreadPool pool(n)`. Use `pool.GetExecutor()` for submission and combinators.
Keep the pool alive for the duration of the work and call shutdown methods on it.

Configure dependencies, triggers and deadlines before submitting a task.
A task becomes runnable when all registered dependencies finish, any trigger finishes,
or its deadline arrives. Unconstrained tasks are immediately runnable.

StartShutdown rejects new submissions and cancels tasks still waiting for conditions.
Workers drain the ready queue. Calling WaitShutdown from a worker of the same pool
throws std::logic_error. External destruction joins all workers. If the last owner
is released on a worker, the destructor detaches the workers. They keep the scheduler
alive and may continue after the destructor returns. Keep data referenced by tasks
alive until the tasks finish.

## Move-only callbacks and arguments

Invoke and Then store callbacks directly in the task. Move an owning argument
into Invoke or capture it in a continuation. The task releases its callback on
completion, failure or cancellation.

```cpp
async::ThreadPool pool(2);
auto executor = pool.GetExecutor();
auto input = executor.Invoke([](std::unique_ptr<int> p) { return *p; },
                             std::make_unique<int>(40));
auto result = executor.Then(input, [input, delta = std::make_unique<int>(2)] {
    return input->Get() + *delta;
});
```

Get returns a copy for non-void futures. Use copyable result types.
For side effects, return void directly. Explicit Invoke<void> and Then<void>
discard the callback result. Unit remains available for compatibility.

## Void futures

```cpp
async::ThreadPool pool(2);
auto executor = pool.GetExecutor();
auto a = executor.Invoke([] { /* first operation */ });
auto b = executor.Invoke([] { /* second operation */ });
auto both = executor.WhenAll<void>({a, b});
auto next = executor.Then(both, [both] {
    both->Get();  // Propagate any failure before continuing.
    return 42;
});
```

Get on a void future waits and propagates exceptions or cancellation.
Then runs after the input finishes, including failure or cancellation.
All three combinators accept void inputs and return FuturePtr<void>.
WhenFirst propagates the first completion. WhenAll waits for every input.
WhenAllBeforeDeadline finishes when all inputs finish or the deadline arrives.
It propagates errors only from inputs finished by the deadline and leaves
unfinished work running. Empty batches finish without waiting for a timer.
WhenFirst requires at least one input.

## Cooperative cancellation

Invoke and Then pass a per-task std::stop_token as the first argument when
the callback accepts it. This overload wins if both forms are callable.
Custom Task subclasses can call GetStopToken() or IsStopRequested().

```cpp
async::ThreadPool pool(2);
auto work = pool.GetExecutor().Invoke([](std::stop_token token, int count) {
    for (int i = 0; i < count; ++i) {
        if (token.stop_requested()) {
            throw async::TaskCancelled{};
        }
        // Process one block here.
    }
}, 1000);
work->Cancel();
try {
    work->Get();
} catch (const async::TaskCancelled&) {
    // Canceled before starting or acknowledged by the callback.
}
```

Cancel prevents a pending task from starting. For running work it only requests
a stop. Wait and Get still wait for the callback to exit. Returning normally
publishes the result, including partial results. Throwing async::TaskCancelled
marks the task canceled, including when propagated from another future's Get.
Other exceptions mark it failed. Repeated requests are safe. Stop callbacks may
run synchronously inside Cancel. Do not wait for the same task in a stop callback.
Shutdown still drains ready tasks and does not interrupt running work.

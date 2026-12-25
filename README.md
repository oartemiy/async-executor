# async-executor

A C++20 thread pool with task dependencies, triggers, deadlines and composable futures.
This project grew out of a concurrency course assignment.

## Build and test

Requires CMake 3.20+, a C++20 compiler with std::jthread support and GoogleTest for tests.
Use -DBUILD_TESTING=OFF to build only the library.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

## Example

Link the CMake target `async::executor` after including this project with `add_subdirectory`.

```cpp
#include <async/executor.hpp>
#include <iostream>

int main() {
    async::Executor pool(2);
    auto input = pool.Invoke<int>([] { return 21; });
    auto result = pool.Then<int>(input, [input] { return input->Get() * 2; });
    std::cout << result->Get() << '\n';
}
```

## Execution and lifetime

Configure dependencies, triggers and deadlines before submitting a task.
A task becomes runnable when all registered dependencies finish, any trigger finishes,
or its deadline arrives. Unconstrained tasks are immediately runnable.

StartShutdown rejects new submissions and cancels tasks still waiting for conditions.
Workers drain the ready queue. Call WaitShutdown from outside the pool.
Keep the executor alive outside its workers until they finish. Releasing its last
shared owner on a worker can cause that worker to join itself.

cmake_minimum_required(VERSION 3.24)
project(async_executor VERSION 0.1.0 LANGUAGES CXX)

find_package(Threads REQUIRED)

add_library(async_executor
    src/executor.cpp
    src/task.cpp
    src/thread_pool.cpp
    src/detail/global_queue.cpp
    src/detail/scheduler.cpp
    src/detail/work_stealing_queue.cpp
)
add_library(async::executor ALIAS async_executor)

target_compile_features(async_executor PUBLIC cxx_std_20)
target_include_directories(async_executor PUBLIC include)
target_link_libraries(async_executor PUBLIC Threads::Threads)

if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
    include(CTest)
    if(BUILD_TESTING)
        find_package(GTest REQUIRED)
        add_executable(executor_tests
            tests/executor_test.cpp
            tests/cancellation_test.cpp
            tests/invoke_test.cpp
            tests/void_future_test.cpp
            tests/lifetime_test.cpp
            tests/test_executors.cpp
            tests/test_future.cpp
            tests/work_stealing_queue_test.cpp
            tests/work_stealing_test.cpp
        )
        target_link_libraries(executor_tests PRIVATE async::executor GTest::gtest_main)

        set(ASYNC_EXECUTOR_SANITIZER "none" CACHE STRING "Test instrumentation")
        set_property(CACHE ASYNC_EXECUTOR_SANITIZER PROPERTY STRINGS none address thread undefined)
        if(NOT ASYNC_EXECUTOR_SANITIZER STREQUAL "none")
            if(NOT ASYNC_EXECUTOR_SANITIZER MATCHES "^(address|thread|undefined)$")
                message(FATAL_ERROR "Choose one sanitizer: address, thread or undefined")
            endif()
            if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
                message(FATAL_ERROR "Sanitizer builds require Clang or GCC")
            endif()
            foreach(target async_executor executor_tests)
                target_compile_options(${target} PRIVATE
                    -fsanitize=${ASYNC_EXECUTOR_SANITIZER} -fno-sanitize-recover=undefined -fno-omit-frame-pointer -g)
                target_link_options(${target} PRIVATE -fsanitize=${ASYNC_EXECUTOR_SANITIZER})
            endforeach()
        endif()

        include(GoogleTest)
        gtest_discover_tests(executor_tests PROPERTIES TIMEOUT 10)
    endif()
endif()

option(ASYNC_EXECUTOR_BUILD_BENCHMARKS "Build Google Benchmark workloads" OFF)
if(ASYNC_EXECUTOR_BUILD_BENCHMARKS)
    find_package(benchmark CONFIG REQUIRED)
    add_executable(executor_benchmarks benchmarks/executor_benchmarks.cpp)
    target_link_libraries(executor_benchmarks PRIVATE async::executor benchmark::benchmark_main)
endif()

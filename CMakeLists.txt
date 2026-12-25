cmake_minimum_required(VERSION 3.24)
project(async_executor VERSION 0.1.0 LANGUAGES CXX)

find_package(Threads REQUIRED)

add_library(async_executor src/executor.cpp src/scheduler.cpp src/task.cpp)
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
            tests/test_executors.cpp
            tests/test_future.cpp
        )
        target_link_libraries(executor_tests PRIVATE async::executor GTest::gtest_main)
        include(GoogleTest)
        gtest_discover_tests(executor_tests PROPERTIES TIMEOUT 10)
    endif()
endif()

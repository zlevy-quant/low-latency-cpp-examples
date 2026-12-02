cmake_minimum_required(VERSION 3.16)
project(low_latency_examples CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

add_compile_options(-O2 -Wall -Wextra -march=native)
find_package(Threads REQUIRED)

add_executable(tick_to_trade tick_to_trade.cpp)
target_link_libraries(tick_to_trade PRIVATE Threads::Threads)

add_executable(queue_shootout queue_shootout.cpp)
target_link_libraries(queue_shootout PRIVATE Threads::Threads)

add_executable(fix_demo fix_demo.cpp)

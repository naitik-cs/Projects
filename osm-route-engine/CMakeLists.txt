cmake_minimum_required(VERSION 3.16)
project(osm_route_engine LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(router_lib src/algorithms.cpp)
target_include_directories(router_lib PUBLIC include)
target_compile_options(router_lib PRIVATE -O3 -Wall -Wextra)

add_executable(test_router tests/test_router.cpp)
target_link_libraries(test_router PRIVATE router_lib)

add_executable(bench_router benchmarks/bench_router.cpp)
target_link_libraries(bench_router PRIVATE router_lib)

enable_testing()
add_test(NAME router_unit_tests COMMAND test_router)

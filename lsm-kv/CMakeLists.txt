cmake_minimum_required(VERSION 3.16)
project(lsm_kv LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(lsm_kv_lib
  src/wal.cpp
  src/sstable.cpp
  src/lsm_db.cpp
)
target_include_directories(lsm_kv_lib PUBLIC include)
target_compile_options(lsm_kv_lib PRIVATE -O3 -Wall -Wextra)

add_executable(test_lsm tests/test_lsm.cpp)
target_link_libraries(test_lsm PRIVATE lsm_kv_lib)

add_executable(bench_lsm benchmarks/bench_lsm.cpp)
target_link_libraries(bench_lsm PRIVATE lsm_kv_lib)

enable_testing()
add_test(NAME lsm_kv_unit_tests COMMAND test_lsm)

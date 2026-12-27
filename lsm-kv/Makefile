CXX ?= clang++
CXXFLAGS ?= -std=c++17 -O3 -Wall -Wextra -Iinclude
SRCS = src/wal.cpp src/sstable.cpp src/lsm_db.cpp

.PHONY: all test bench clean

all: build/test_lsm build/bench_lsm

build:
	mkdir -p build

build/test_lsm: $(SRCS) tests/test_lsm.cpp | build
	$(CXX) $(CXXFLAGS) $(SRCS) tests/test_lsm.cpp -o $@

build/bench_lsm: $(SRCS) benchmarks/bench_lsm.cpp | build
	$(CXX) $(CXXFLAGS) $(SRCS) benchmarks/bench_lsm.cpp -o $@

test: build/test_lsm
	./build/test_lsm

bench: build/bench_lsm
	./build/bench_lsm benchmarks/results.json

clean:
	rm -rf build

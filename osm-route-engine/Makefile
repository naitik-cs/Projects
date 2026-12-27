CXX ?= g++
CXXFLAGS ?= -std=c++17 -O3 -Wall -Wextra -Iinclude
SRCS = src/algorithms.cpp

.PHONY: all test bench clean

all: build/test_router build/bench_router

build:
	mkdir -p build

build/test_router: $(SRCS) tests/test_router.cpp | build
	$(CXX) $(CXXFLAGS) $(SRCS) tests/test_router.cpp -o $@

build/bench_router: $(SRCS) benchmarks/bench_router.cpp | build
	$(CXX) $(CXXFLAGS) $(SRCS) benchmarks/bench_router.cpp -o $@

test: build/test_router
	./build/test_router

bench: build/bench_router
	./build/bench_router benchmarks/results.json data/udaipur_osm.graph

clean:
	rm -rf build

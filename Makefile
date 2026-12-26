CXX ?= g++
CXXFLAGS ?= -std=c++20 -O3 -march=native -ffast-math -Wall -Wextra

takibi: src/main.cpp $(wildcard src/*.hpp)
	$(CXX) $(CXXFLAGS) -o $@ src/main.cpp

.PHONY: run clean
run: takibi
	./takibi
clean:
	rm -f takibi

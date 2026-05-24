CXX := g++
CXXFLAGS := -O3 -std=c++17 -Wall -Wextra -pthread

SRCS := engine/board.cpp engine/movegen.cpp engine/eval.cpp engine/search.cpp engine/uci.cpp
OBJS := $(SRCS:.cpp=.o)

engine_bin: $(OBJS)
	$(CXX) $(CXXFLAGS) -o engine_bin $(OBJS)

%.o: %.cpp
	$(CXX) $(CXXFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) engine_bin

.PHONY: clean

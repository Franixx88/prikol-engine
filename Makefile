CXX := g++
CXXFLAGS := -O3 -std=c++17 -Wall -Wextra -pthread -march=native -mbmi2

CORE := engine/attacks.cpp engine/position.cpp engine/movegen.cpp engine/eval.cpp engine/search.cpp engine/nnue.cpp
CORE_OBJ := $(CORE:.cpp=.o)
SRCS := $(CORE) engine/uci.cpp
OBJS := $(SRCS:.cpp=.o)

engine_bin: $(OBJS)
	$(CXX) $(CXXFLAGS) -o engine_bin $(OBJS)

tuner: $(CORE_OBJ) engine/tuner.o
	$(CXX) $(CXXFLAGS) -o tuner $(CORE_OBJ) engine/tuner.o

%.o: %.cpp
	$(CXX) $(CXXFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) engine/tuner.o engine_bin tuner

.PHONY: clean tuner

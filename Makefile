CXX := g++
CXXFLAGS := -O3 -std=c++17 -Wall -Wextra -pthread -march=native -mbmi2

CORE := engine/attacks.cpp engine/position.cpp engine/movegen.cpp engine/eval.cpp engine/search.cpp engine/nnue.cpp
CORE_OBJ := $(CORE:.cpp=.o)
SRCS := $(CORE) engine/uci.cpp
OBJS := $(SRCS:.cpp=.o)

NEXT_CORE := engine-next/attacks.cpp engine-next/position.cpp engine-next/movegen.cpp engine-next/eval.cpp engine-next/search.cpp engine-next/nnue.cpp
NEXT_SRCS := $(NEXT_CORE) engine-next/uci.cpp
NEXT_OBJS := $(NEXT_SRCS:.cpp=.o)

engine_bin: $(OBJS)
	$(CXX) $(CXXFLAGS) -o engine_bin $(OBJS)

engine_next_bin: $(NEXT_OBJS)
	$(CXX) $(CXXFLAGS) -o engine_next_bin $(NEXT_OBJS)

# HalfKP Phase 2 test harness. Минимальный набор: чтение позиции + новый
# nnue_halfkp + утилита halfkp_test. NNUE plain (nnue.cpp) и eval.cpp не
# нужны — мы тестируем ТОЛЬКО HalfKP-оценку. Но position.cpp дёргает
# accumulator NnueAcc, поэтому всё-таки линкуем engine-next/nnue.cpp для
# заглушки.
HALFKP_OBJS := engine-next/attacks.o engine-next/position.o engine-next/movegen.o \
               engine-next/nnue.o engine-next/nnue_halfkp.o engine-next/halfkp_test.o

halfkp_test: $(HALFKP_OBJS)
	$(CXX) $(CXXFLAGS) -o halfkp_test $(HALFKP_OBJS)

tuner: $(CORE_OBJ) engine/tuner.o
	$(CXX) $(CXXFLAGS) -o tuner $(CORE_OBJ) engine/tuner.o

%.o: %.cpp
	$(CXX) $(CXXFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) engine/tuner.o engine_bin tuner

clean-next:
	rm -f $(NEXT_OBJS) engine_next_bin

.PHONY: clean clean-next tuner

CXX := g++
CXXFLAGS := -O3 -std=c++17 -Wall -Wextra -pthread -march=native -mbmi2
# -MMD -MP — авто-генерация зависимостей от заголовков. Без этого инкремент
# Makefile не пересобирает .o при изменении .h, что приводит к ODR-нарушениям
# через struct-layout drift между translation units.
CXXFLAGS += -MMD -MP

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
# HalfKP-инструменты собираются С -DUSE_HALFKP (через .hkp.o), т.к. поддержка
# аккумулятора в position.cpp теперь под этим макросом.
HALFKP_OBJS := engine-next/attacks.hkp.o engine-next/position.hkp.o engine-next/movegen.hkp.o \
               engine-next/nnue.hkp.o engine-next/nnue_halfkp.hkp.o engine-next/halfkp_test.hkp.o

halfkp_test: $(HALFKP_OBJS)
	$(CXX) $(CXXFLAGS) -DUSE_HALFKP -o halfkp_test $(HALFKP_OBJS)

# Phase 3 drift test: проверка инкрементального обновления аккумулятора.
HALFKP_DRIFT_OBJS := engine-next/attacks.hkp.o engine-next/position.hkp.o engine-next/movegen.hkp.o \
                    engine-next/nnue.hkp.o engine-next/nnue_halfkp.hkp.o \
                    engine-next/halfkp_drift_test.hkp.o

halfkp_drift_test: $(HALFKP_DRIFT_OBJS)
	$(CXX) $(CXXFLAGS) -DUSE_HALFKP -o halfkp_drift_test $(HALFKP_DRIFT_OBJS)

# Полноценный движок с HalfKP-eval (через -DUSE_HALFKP). Отдельная сборка в
# свою папку obj, чтобы не пересекаться с обычными engine-next/*.o.
HALFKP_ENG_SRCS := engine-next/attacks.cpp engine-next/position.cpp \
                  engine-next/movegen.cpp engine-next/eval.cpp \
                  engine-next/search.cpp engine-next/nnue.cpp \
                  engine-next/nnue_halfkp.cpp engine-next/uci.cpp
HALFKP_ENG_OBJS := $(HALFKP_ENG_SRCS:.cpp=.hkp.o)

%.hkp.o: %.cpp
	$(CXX) $(CXXFLAGS) -DUSE_HALFKP -c $< -o $@

engine_halfkp_bin: $(HALFKP_ENG_OBJS)
	$(CXX) $(CXXFLAGS) -DUSE_HALFKP -o engine_halfkp_bin $(HALFKP_ENG_OBJS)

clean-halfkp:
	# ВАЖНО: сносим именно *.hkp.o (а не *.o). Раньше тут перечислялись .o, из-за
	# чего halfkp_drift_test.hkp.o оставался стейлом и при смене layout HalfKPAcc
	# линковался со свежими объектами → ODR-порча памяти. Чистим всё .hkp.*.
	rm -f engine-next/*.hkp.o engine-next/*.hkp.d \
	      engine_halfkp_bin halfkp_test halfkp_drift_test

tuner: $(CORE_OBJ) engine/tuner.o
	$(CXX) $(CXXFLAGS) -o tuner $(CORE_OBJ) engine/tuner.o

%.o: %.cpp
	$(CXX) $(CXXFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) engine/tuner.o engine_bin tuner

clean-next:
	rm -f $(NEXT_OBJS) engine_next_bin

.PHONY: clean clean-next tuner openbench

# Подхватываем .d-файлы с авто-генерированными зависимостями. `-` чтобы не
# падать если их ещё нет.
# wildcard по *.hkp.d подхватывает зависимости ВСЕХ halfkp-объектов (включая
# halfkp_drift_test.hkp.o, которого не было в $(HALFKP_OBJS)) → смена заголовка
# nnue_halfkp.h пересобирает их все, без стейлов.
-include $(OBJS:.o=.d) $(NEXT_OBJS:.o=.d) $(HALFKP_OBJS:.o=.d) \
        $(wildcard engine-next/*.hkp.d) engine/tuner.d

# OpenBench: `make openbench EXE=имя` собирает NNUE-сборку под заданным именем.
EXE ?= prikolengine
openbench: $(NEXT_OBJS)
	$(CXX) $(CXXFLAGS) -o $(EXE) $(NEXT_OBJS)

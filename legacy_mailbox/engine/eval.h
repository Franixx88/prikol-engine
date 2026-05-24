#pragma once
#include "board.h"

namespace chess {

int evaluate(const Board& b);

// Базовые значения фигур (для MVV-LVA / SEE / отсечений).
constexpr int PIECE_VALUE[7] = { 0, 100, 320, 330, 500, 900, 20000 };

} // namespace chess

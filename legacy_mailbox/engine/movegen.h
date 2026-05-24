#pragma once
#include "board.h"
#include <vector>

namespace chess {

using MoveList = std::vector<Move>;

void generate_moves(const Board& b, MoveList& out, bool captures_only = false);
void generate_legal(Board& b, MoveList& out);
bool is_legal(Board& b, const Move& m); // assumes m is from pseudo-legal generator

} // namespace chess

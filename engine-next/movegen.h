#pragma once
#include "position.h"
#include <vector>

namespace chess {

using MoveList = std::vector<Move>;

void generate_pseudo(const Position& p, MoveList& out, bool captures_only = false);
void generate_legal(Position& p, MoveList& out);
bool is_legal(Position& p, const Move& m);

uint64_t perft(Position& p, int depth);

} // namespace chess

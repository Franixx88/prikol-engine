#pragma once
#include "types.h"
#include <array>
#include <vector>
#include <cstdint>
#include <string>

namespace chess {

// Castling rights bits
constexpr uint8_t CR_WK = 1, CR_WQ = 2, CR_BK = 4, CR_BQ = 8;

struct Undo {
    Move move;
    int captured;        // piece on `to` before move (or pawn for EP)
    int ep_sq;
    uint8_t castling;
    int halfmove;
    uint64_t key;
};

class Board {
public:
    int squares[64];
    Color stm = WHITE;
    uint8_t castling = 0;
    int ep_sq = NO_SQ;
    int halfmove = 0;
    int fullmove = 1;
    int king_sq[2] = {NO_SQ, NO_SQ};
    uint64_t key = 0;

    std::vector<Undo> history;

    void clear();
    void set_startpos();
    bool set_fen(const std::string& fen);
    std::string to_fen() const;

    void make_move(const Move& m);
    void unmake_move();
    void make_null_move();
    void unmake_null_move();
    bool has_non_pawn_material(Color c) const;

    bool sq_attacked(int sq, Color by) const;
    bool in_check() const;

    void compute_key();

private:
    void put(int sq, int piece);
    void remove(int sq);
};

extern uint64_t ZOB_PSQ[16][64];
extern uint64_t ZOB_CASTLE[16];
extern uint64_t ZOB_EP[8];
extern uint64_t ZOB_STM;
void init_zobrist();

} // namespace chess

#pragma once
#include "bitboard.h"
#include "attacks.h"
#include "nnue.h"
#include "nnue_halfkp.h"
#include <vector>
#include <string>

namespace chess {

constexpr uint8_t CR_WK = 1, CR_WQ = 2, CR_BK = 4, CR_BQ = 8;

struct Undo {
    Move move;
    Piece captured = NO_PIECE;
    int ep_sq = -1;
    uint8_t castling = 0;
    int halfmove = 0;
    uint64_t key = 0;
    // HalfKP: храним снапшот аккумулятора. ~2КБ на запись, но unmake тогда
    // выполняется за один memcpy и не требует логики реверса.
    HalfKPAcc halfkp_acc_snapshot;
};

class Position {
public:
    BB byType[PT_NB] = {};        // by piece type, ignoring color (PT_NONE unused)
    BB byColor[2] = {};
    BB occ_all = 0;
    Piece board[64] = {};         // mailbox-redundant for piece type lookup
    Color stm = WHITE;
    uint8_t castling = 0;
    int ep_sq = -1;
    int halfmove = 0;
    int fullmove = 1;
    int king_sq[2] = {-1, -1};
    uint64_t key = 0;
    NnueAcc accumulator;
    HalfKPAcc halfkp_acc;
    // Буфер piece-changes за текущий make_move. Заполняется put/remove_piece,
    // обрабатывается в конце make_move для инкрементальных HalfKP-апдейтов.
    // Максимум 6 изменений на ход (рокировка: 2 от/до королевских + 2 ладейных
    // = 4; en passant: 3 изменения; промо со взятием: 4; берём 8 с запасом).
    struct HalfKPChange { int sq; Piece piece; bool removed; };
    HalfKPChange halfkp_changes[8];
    int halfkp_n_changes = 0;
    std::vector<Undo> history;

    void clear();
    void set_startpos();
    bool set_fen(const std::string& fen);
    std::string to_fen() const;

    BB pieces(Color c, PieceType pt) const { return byType[pt] & byColor[c]; }
    BB pieces(PieceType pt) const { return byType[pt]; }

    bool sq_attacked(int sq, Color by) const;
    BB attackers_to(int sq, BB occ) const;
    bool in_check() const { return sq_attacked(king_sq[stm], ~stm); }

    void make_move(const Move& m);
    void unmake_move();
    void make_null_move();
    void unmake_null_move();
    bool has_non_pawn_material(Color c) const;

    void compute_key();
private:
    void put(int sq, Piece p);
    void remove_piece(int sq);
};

extern uint64_t ZOB_PSQ[16][64];
extern uint64_t ZOB_CASTLE[16];
extern uint64_t ZOB_EP[8];
extern uint64_t ZOB_STM;
void init_zobrist();

} // namespace chess

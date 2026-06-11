#pragma once
#include "bitboard.h"
#include <immintrin.h>

namespace chess {

extern BB KNIGHT_ATTACKS[64];
extern BB KING_ATTACKS[64];
extern BB PAWN_ATTACKS[2][64];

// PEXT bitboard tables (rook/bishop).
extern BB ROOK_MASKS[64];
extern BB BISHOP_MASKS[64];
extern BB* ROOK_ATTACKS[64];
extern BB* BISHOP_ATTACKS[64];

void init_attacks();

// Slider attacks — inlined в хедере, чтобы компилятор мог раскрыть вызов
// прямо в movegen/search/see и убрать function-call overhead (он был ~27% CPU
// до этой правки).
inline BB rook_attacks(int sq, BB occ) {
    return ROOK_ATTACKS[sq][_pext_u64(occ, ROOK_MASKS[sq])];
}
inline BB bishop_attacks(int sq, BB occ) {
    return BISHOP_ATTACKS[sq][_pext_u64(occ, BISHOP_MASKS[sq])];
}
inline BB queen_attacks(int sq, BB occ) { return rook_attacks(sq, occ) | bishop_attacks(sq, occ); }

// Attack of any piece type from sq (pure-attack pattern, occupancy for sliders).
inline BB attacks_from(PieceType pt, int sq, BB occ, Color c = WHITE) {
    switch (pt) {
        case PAWN:   return PAWN_ATTACKS[c][sq];
        case KNIGHT: return KNIGHT_ATTACKS[sq];
        case BISHOP: return bishop_attacks(sq, occ);
        case ROOK:   return rook_attacks(sq, occ);
        case QUEEN:  return queen_attacks(sq, occ);
        case KING:   return KING_ATTACKS[sq];
        default:     return 0;
    }
}

} // namespace chess

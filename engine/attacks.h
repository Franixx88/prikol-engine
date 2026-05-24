#pragma once
#include "bitboard.h"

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

BB rook_attacks(int sq, BB occ);
BB bishop_attacks(int sq, BB occ);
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

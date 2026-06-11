#pragma once
#include "types.h"
#include <cstdint>

namespace chess {

// Files / ranks.
constexpr BB FILE_A = 0x0101010101010101ULL;
constexpr BB FILE_B = FILE_A << 1;
constexpr BB FILE_C = FILE_A << 2;
constexpr BB FILE_D = FILE_A << 3;
constexpr BB FILE_E = FILE_A << 4;
constexpr BB FILE_F = FILE_A << 5;
constexpr BB FILE_G = FILE_A << 6;
constexpr BB FILE_H = FILE_A << 7;

constexpr BB RANK_1 = 0xFFULL;
constexpr BB RANK_2 = RANK_1 << 8;
constexpr BB RANK_3 = RANK_1 << 16;
constexpr BB RANK_4 = RANK_1 << 24;
constexpr BB RANK_5 = RANK_1 << 32;
constexpr BB RANK_6 = RANK_1 << 40;
constexpr BB RANK_7 = RANK_1 << 48;
constexpr BB RANK_8 = RANK_1 << 56;

constexpr BB NOT_FILE_A = ~FILE_A;
constexpr BB NOT_FILE_H = ~FILE_H;

inline BB sq_bb(int s) { return 1ULL << s; }

// Hardware intrinsics.
inline int popcount(BB b) { return __builtin_popcountll(b); }
inline int lsb(BB b) { return __builtin_ctzll(b); }
inline int msb(BB b) { return 63 - __builtin_clzll(b); }
inline int pop_lsb(BB& b) { int s = lsb(b); b &= b - 1; return s; }

// Directional shifts, masked to prevent file wrap.
inline BB shift_n(BB b)  { return b << 8; }
inline BB shift_s(BB b)  { return b >> 8; }
inline BB shift_e(BB b)  { return (b & NOT_FILE_H) << 1; }
inline BB shift_w(BB b)  { return (b & NOT_FILE_A) >> 1; }
inline BB shift_ne(BB b) { return (b & NOT_FILE_H) << 9; }
inline BB shift_nw(BB b) { return (b & NOT_FILE_A) << 7; }
inline BB shift_se(BB b) { return (b & NOT_FILE_H) >> 7; }
inline BB shift_sw(BB b) { return (b & NOT_FILE_A) >> 9; }

template<Color C> inline BB pawn_push(BB b)  { return C == WHITE ? shift_n(b) : shift_s(b); }
template<Color C> inline BB pawn_atts_l(BB b) { return C == WHITE ? shift_nw(b) : shift_sw(b); }
template<Color C> inline BB pawn_atts_r(BB b) { return C == WHITE ? shift_ne(b) : shift_se(b); }

constexpr BB FILE_BB[8] = { FILE_A, FILE_B, FILE_C, FILE_D, FILE_E, FILE_F, FILE_G, FILE_H };
constexpr BB RANK_BB[8] = { RANK_1, RANK_2, RANK_3, RANK_4, RANK_5, RANK_6, RANK_7, RANK_8 };

inline BB file_bb(int s)  { return FILE_BB[file_of(s)]; }
inline BB rank_bb(int s)  { return RANK_BB[rank_of(s)]; }

} // namespace chess

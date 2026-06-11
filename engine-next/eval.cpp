#include "eval.h"
#include "bitboard.h"
#include "attacks.h"
#include "nnue.h"
#include <cstring>

namespace chess {

// Пешечный хэш-кеш: pure pawn structure eval (passed/isolated/doubled/connected).
struct PawnEntry {
    uint64_t key = 0;
    int16_t mg = 0, eg = 0;
};
constexpr int PAWN_TT_SIZE = 1 << 14; // 16k entries
static thread_local PawnEntry pawn_tt[PAWN_TT_SIZE];

static inline uint64_t pawn_hash_key(BB wp, BB bp) {
    return wp ^ __builtin_bswap64(bp);
}

// Веса атакующих фигур для king safety v2.
constexpr int KS_ATTACK_WEIGHT[7] = { 0, 0, 20, 20, 40, 80, 0 };
// Нелинейная функция опасности: danger^2 / 32.

// Фазовая интерполяция: пешки=0, конь/слон=1, ладья=2, ферзь=4. Макс=24.
constexpr int PHASE_VAL[7] = { 0, 0, 1, 1, 2, 4, 0 };
constexpr int MAX_PHASE = 24;

// Тюнабельные веса (extern в eval.h). Tuned via Texel.
int MG_VAL[7] = { 0, 176, 383, 509, 647, 1189, 0 };
int EG_VAL[7] = { 0, 158, 333, 283, 667,  805, 0 };

// PST с точки зрения белых, a1=0 ... h8=63. Для чёрных — XOR 56.
static const int PST_MG_PAWN[64] = {
      0,   0,   0,   0,   0,   0,   0,   0,
    -35,  -1, -20, -23, -15,  24,  38, -22,
    -26,  -4,  -4, -10,   3,   3,  33, -12,
    -27,  -2,  -5,  12,  17,   6,  10, -25,
    -14,  13,   6,  21,  23,  12,  17, -23,
     -6,   7,  26,  31,  65,  56,  25, -20,
     98, 134,  61,  95,  68, 126,  34, -11,
      0,   0,   0,   0,   0,   0,   0,   0
};
static const int PST_EG_PAWN[64] = {
      0,   0,   0,   0,   0,   0,   0,   0,
     13,   8,   8,  10,  13,   0,   2,  -7,
      4,   7,  -6,   1,   0,  -5,  -1,  -8,
     13,   9,  -3,  -7,  -7,  -8,   3,  -1,
     32,  24,  13,   5,  -2,   4,  17,  17,
     94, 100,  85,  67,  56,  53,  82,  84,
    178, 173, 158, 134, 147, 132, 165, 187,
      0,   0,   0,   0,   0,   0,   0,   0
};
static const int PST_MG_KNIGHT[64] = {
   -105, -21, -58, -33, -17, -28, -19, -23,
    -29, -53, -12,  -3,  -1,  18, -14, -19,
    -23,  -9,  12,  10,  19,  17,  25, -16,
    -13,   4,  16,  13,  28,  19,  21,  -8,
     -9,  17,  19,  53,  37,  69,  18,  22,
    -47,  60,  37,  65,  84, 129,  73,  44,
    -73, -41,  72,  36,  23,  62,   7, -17,
   -167, -89, -34, -49,  61, -97, -15,-107
};
static const int PST_EG_KNIGHT[64] = {
    -29, -51, -23, -15, -22, -18, -50, -64,
    -42, -20, -10,  -5,  -2, -20, -23, -44,
    -23,  -3,  -1,  15,  10,  -3, -20, -22,
    -18,  -6,  16,  25,  16,  17,   4, -18,
    -17,   3,  22,  22,  22,  11,   8, -18,
    -24, -20,  10,   9,  -1,  -9, -19, -41,
    -25,  -8, -25,  -2,  -9, -25, -24, -52,
    -58, -38, -13, -28, -31, -27, -63, -99
};
static const int PST_MG_BISHOP[64] = {
    -33,  -3, -14, -21, -13, -12, -39, -21,
      4,  15,  16,   0,   7,  21,  33,   1,
      0,  15,  15,  15,  14,  27,  18,  10,
     -6,  13,  13,  26,  34,  12,  10,   4,
     -4,   5,  19,  50,  37,  37,   7,  -2,
    -16,  37,  43,  40,  35,  50,  37,  -2,
    -26,  16, -18, -13,  30,  59,  18, -47,
    -29,   4, -82, -37, -25, -42,   7,  -8
};
static const int PST_EG_BISHOP[64] = {
    -23,  -9, -23,  -5,  -9, -16,  -5, -17,
    -14, -18,  -7,  -1,   4,  -9, -15, -27,
    -12,  -3,   8,  10,  13,   3,  -7, -15,
     -6,   3,  13,  19,   7,  10,  -3,  -9,
     -3,   9,  12,   9,  14,  10,   3,   2,
      2,  -8,   0,  -1,  -2,   6,   0,   4,
     -8,  -4,   7, -12,  -3, -13,  -4, -14,
    -14, -21, -11,  -8,  -7,  -9, -17, -24
};
static const int PST_MG_ROOK[64] = {
    -19, -13,   1,  17,  16,   7, -37, -26,
    -44, -16, -20,  -9,  -1,  11,  -6, -71,
    -45, -25, -16, -17,   3,   0,  -5, -33,
    -36, -26, -12,  -1,   9,  -7,   6, -23,
    -24, -11,   7,  26,  24,  35,  -8, -20,
     -5,  19,  26,  36,  17,  45,  61,  16,
     27,  32,  58,  62,  80,  67,  26,  44,
     32,  42,  32,  51,  63,   9,  31,  43
};
static const int PST_EG_ROOK[64] = {
     -9,   2,   3,  -1,  -5, -13,   4, -20,
     -6,  -6,   0,   2,  -9,  -9, -11,  -3,
     -4,   0,  -5,  -1,  -7, -12,  -8, -16,
      3,   5,   8,   4,  -5,  -6,  -8, -11,
      4,   3,  13,   1,   2,   1,  -1,   2,
      7,   7,   7,   5,   4,  -3,  -5,  -3,
     11,  13,  13,  11,  -3,   3,   8,   3,
     13,  10,  18,  15,  12,  12,   8,   5
};
static const int PST_MG_QUEEN[64] = {
     -1, -18,  -9,  10, -15, -25, -31, -50,
    -35,  -8,  11,   2,   8,  15,  -3,   1,
    -14,   2, -11,  -2,  -5,   2,  14,   5,
     -9, -26,  -9, -10,  -2,  -4,   3,  -3,
    -27, -27, -16, -16,  -1,  17,  -2,   1,
    -13, -17,   7,   8,  29,  56,  47,  57,
    -24, -39,  -5,   1, -16,  57,  28,  54,
    -28,   0,  29,  12,  59,  44,  43,  45
};
static const int PST_EG_QUEEN[64] = {
    -33, -28, -22, -43,  -5, -32, -20, -41,
    -22, -23, -30, -16, -16, -23, -36, -32,
    -16, -27,  15,   6,   9,  17,  10,   5,
    -18,  28,  19,  47,  31,  34,  39,  23,
      3,  22,  24,  45,  57,  40,  57,  36,
    -20,   6,   9,  49,  47,  35,  19,   9,
    -17,  20,  32,  41,  58,  25,  30,   0,
     -9,  22,  22,  27,  27,  19,  10,  20
};
static const int PST_MG_KING[64] = {
    -15,  36,  12, -54,   8, -28,  24,  14,
      1,   7,  -8, -64, -43, -16,   9,   8,
    -14, -14, -22, -46, -44, -30, -15, -27,
    -49,  -1, -27, -39, -46, -44, -33, -51,
    -17, -20, -12, -27, -30, -25, -14, -36,
     -9,  24,   2, -16, -20,   6,  22, -22,
     29,  -1, -20,  -7,  -8,  -4, -38, -29,
    -65,  23,  16, -15, -56, -34,   2,  13
};
static const int PST_EG_KING[64] = {
    -53, -34, -21, -11, -28, -14, -24, -43,
    -27, -11,   4,  13,  14,   4,  -5, -17,
    -19,  -3,  11,  21,  23,  16,   7,  -9,
    -18,  -4,  21,  24,  27,  23,   9, -11,
     -8,  22,  24,  27,  26,  33,  26,   3,
     10,  17,  23,  15,  20,  45,  44,  13,
    -12,  17,  14,  17,  17,  38,  23,  11,
    -74, -35, -18, -18, -11,  15,   4, -17
};

static const int* PST_MG[7] = { nullptr, PST_MG_PAWN, PST_MG_KNIGHT, PST_MG_BISHOP, PST_MG_ROOK, PST_MG_QUEEN, PST_MG_KING };
static const int* PST_EG[7] = { nullptr, PST_EG_PAWN, PST_EG_KNIGHT, PST_EG_BISHOP, PST_EG_ROOK, PST_EG_QUEEN, PST_EG_KING };

// Бонусы за проходные пешки (по относительному рангу). Tuned via Texel.
int PASSED_MG[8] = { 0, -176, -26, -19, -58, 227,  48, 0 };
int PASSED_EG[8] = { 0,   51, -56,  62,  55,  19,  64, 0 };

// Бонусы мобильности.
static const int MOB_KNIGHT_MG[9] = { -62, -53, -12, -4, 3, 13, 22, 28, 33 };
static const int MOB_KNIGHT_EG[9] = { -81, -56, -31, -16, 5, 11, 17, 20, 25 };
static const int MOB_BISHOP_MG[14] = { -48, -20, 16, 26, 38, 51, 55, 63, 63, 68, 81, 81, 91, 98 };
static const int MOB_BISHOP_EG[14] = { -59, -23, -3, 13, 24, 42, 54, 57, 65, 73, 78, 86, 88, 97 };
static const int MOB_ROOK_MG[15] = { -60, -20, 2, 3, 3, 11, 22, 31, 40, 40, 41, 48, 57, 57, 62 };
static const int MOB_ROOK_EG[15] = { -78, -17, 23, 39, 70, 99, 103, 121, 134, 139, 158, 164, 168, 169, 172 };
static const int MOB_QUEEN_MG[28] = { -39,-21,1,2,14,22,28,41,43,48,56,60,60,66,67,68,69,71,72,74,79,83,84,86,88,90,92,94 };
static const int MOB_QUEEN_EG[28] = { -36,-15,-13,0,3,10,18,22,29,36,41,45,52,55,57,62,68,73,80,82,84,89,93,97,98,100,102,104 };

// Маски проходных пешек: для каждой клетки маска "впереди по своему + соседним файлам".
static BB PASSED_MASK[2][64];
static BB FILE_FRONT_MASK[2][64]; // только свой файл впереди
static BB ADJ_FILES_MASK[8];
struct PMInit {
    PMInit() {
        for (int f = 0; f < 8; ++f) {
            ADJ_FILES_MASK[f] = 0;
            if (f > 0) ADJ_FILES_MASK[f] |= FILE_BB[f - 1];
            if (f < 7) ADJ_FILES_MASK[f] |= FILE_BB[f + 1];
        }
        for (int s = 0; s < 64; ++s) {
            int f = file_of(s), r = rank_of(s);
            BB w_blocker = 0, b_blocker = 0;
            BB w_front = 0, b_front = 0;
            for (int rr = r + 1; rr < 8; ++rr) {
                w_front |= 1ULL << (rr * 8 + f);
                w_blocker |= 1ULL << (rr * 8 + f);
                if (f > 0) w_blocker |= 1ULL << (rr * 8 + f - 1);
                if (f < 7) w_blocker |= 1ULL << (rr * 8 + f + 1);
            }
            for (int rr = r - 1; rr >= 0; --rr) {
                b_front |= 1ULL << (rr * 8 + f);
                b_blocker |= 1ULL << (rr * 8 + f);
                if (f > 0) b_blocker |= 1ULL << (rr * 8 + f - 1);
                if (f < 7) b_blocker |= 1ULL << (rr * 8 + f + 1);
            }
            PASSED_MASK[WHITE][s] = w_blocker;
            PASSED_MASK[BLACK][s] = b_blocker;
            FILE_FRONT_MASK[WHITE][s] = w_front;
            FILE_FRONT_MASK[BLACK][s] = b_front;
        }
    }
} _pm_init;

// Чистая HCE-часть (white-POV), без NNUE-бленда. Вынесена отдельно для
// UCI-команды `eval` (отладка/книга) и читаемости.
int evaluate_hce_white(const Position& p) {
    int mg = 0, eg = 0, phase = 0;

    BB occ = p.occ_all;
    BB white_pawns = p.pieces(WHITE, PAWN);
    BB black_pawns = p.pieces(BLACK, PAWN);
    BB pawns_color[2] = { white_pawns, black_pawns };
    int king_w = p.king_sq[WHITE];
    int king_b = p.king_sq[BLACK];

    // Зоны короля (3x3 вокруг).
    BB king_zone[2] = { KING_ATTACKS[king_w] | sq_bb(king_w), KING_ATTACKS[king_b] | sq_bb(king_b) };
    int king_attackers_n[2] = {0, 0}; // сколько разных фигур атакует зону
    int king_danger[2] = {0, 0};      // сумма весов атакующих
    // Битмаски атак каждой стороны (для threats).
    BB attacks_by[2] = {0, 0};
    BB attacks_pawn[2] = {
        (pawn_atts_l<WHITE>(white_pawns) | pawn_atts_r<WHITE>(white_pawns)),
        (pawn_atts_l<BLACK>(black_pawns) | pawn_atts_r<BLACK>(black_pawns))
    };
    attacks_by[WHITE] |= attacks_pawn[WHITE];
    attacks_by[BLACK] |= attacks_pawn[BLACK];

    int bishop_count[2] = {0, 0};

    // Проход по фигурам.
    for (int c = 0; c < 2; ++c) {
        Color me = (Color)c;
        Color them = (Color)(c ^ 1);
        int sign = (c == 0) ? 1 : -1;
        BB own_pieces = p.byColor[me];

        for (int pt = PAWN; pt <= KING; ++pt) {
            BB bb = p.pieces(me, (PieceType)pt);
            while (bb) {
                int s = pop_lsb(bb);
                int psq = (me == WHITE) ? s : flip_v(s);
                mg += sign * (MG_VAL[pt] + PST_MG[pt][psq]);
                eg += sign * (EG_VAL[pt] + PST_EG[pt][psq]);
                phase += PHASE_VAL[pt];

                if (pt == BISHOP) bishop_count[me]++;

                // Мобильность + атаки на зону короля противника.
                BB att = 0;
                if (pt == KNIGHT) {
                    att = KNIGHT_ATTACKS[s];
                    int m = popcount(att & ~own_pieces);
                    if (m > 8) m = 8;
                    mg += sign * MOB_KNIGHT_MG[m];
                    eg += sign * MOB_KNIGHT_EG[m];
                } else if (pt == BISHOP) {
                    att = bishop_attacks(s, occ);
                    int m = popcount(att & ~own_pieces);
                    if (m > 13) m = 13;
                    mg += sign * MOB_BISHOP_MG[m];
                    eg += sign * MOB_BISHOP_EG[m];
                } else if (pt == ROOK) {
                    att = rook_attacks(s, occ);
                    int m = popcount(att & ~own_pieces);
                    if (m > 14) m = 14;
                    mg += sign * MOB_ROOK_MG[m];
                    eg += sign * MOB_ROOK_EG[m];
                    BB own_pawns_on_file = pawns_color[me] & file_bb(s);
                    BB their_pawns_on_file = pawns_color[them] & file_bb(s);
                    if (!own_pawns_on_file) {
                        if (!their_pawns_on_file) { mg += sign * 25; eg += sign * 10; }
                        else { mg += sign * 12; eg += sign * 5; }
                    }
                    int rel_rank = (me == WHITE) ? rank_of(s) : (7 - rank_of(s));
                    if (rel_rank == 6) {
                        BB their_pawns_r7 = pawns_color[them] & (me == WHITE ? RANK_7 : RANK_2);
                        int their_king_rel = (me == WHITE) ? rank_of(p.king_sq[them]) : (7 - rank_of(p.king_sq[them]));
                        if (their_pawns_r7 || their_king_rel == 7) {
                            mg += sign * 20; eg += sign * 30;
                        }
                    }
                } else if (pt == QUEEN) {
                    att = queen_attacks(s, occ);
                    int m = popcount(att & ~own_pieces);
                    if (m > 27) m = 27;
                    mg += sign * MOB_QUEEN_MG[m];
                    eg += sign * MOB_QUEEN_EG[m];
                }
                if (att) {
                    attacks_by[me] |= att;
                    BB zone_att = att & king_zone[them];
                    if (zone_att) {
                        king_attackers_n[them]++;
                        king_danger[them] += KS_ATTACK_WEIGHT[pt] * popcount(zone_att);
                    }
                }

                // Knight outposts.
                if (pt == KNIGHT) {
                    int rel_rank = (me == WHITE) ? rank_of(s) : (7 - rank_of(s));
                    if (rel_rank >= 3 && rel_rank <= 5) {
                        // Защищён своей пешкой?
                        BB defenders = PAWN_ATTACKS[them][s] & pawns_color[me];
                        if (defenders) {
                            // Нет вражеских пешек, которые могут его сбить с file±1 спереди.
                            BB threat = 0;
                            int f = file_of(s);
                            int r = rank_of(s);
                            if (me == WHITE) {
                                for (int rr = r + 1; rr < 8; ++rr) {
                                    if (f > 0) threat |= 1ULL << (rr * 8 + f - 1);
                                    if (f < 7) threat |= 1ULL << (rr * 8 + f + 1);
                                }
                            } else {
                                for (int rr = r - 1; rr >= 0; --rr) {
                                    if (f > 0) threat |= 1ULL << (rr * 8 + f - 1);
                                    if (f < 7) threat |= 1ULL << (rr * 8 + f + 1);
                                }
                            }
                            if (!(pawns_color[them] & threat)) {
                                mg += sign * 30; eg += sign * 20;
                            }
                        }
                    }
                }
            }
        }
    }

    // Пешечная структура — с кешем.
    uint64_t pkey = pawn_hash_key(white_pawns, black_pawns);
    PawnEntry& pent = pawn_tt[pkey & (PAWN_TT_SIZE - 1)];
    int pawn_mg = 0, pawn_eg = 0;
    if (pent.key == pkey) {
        pawn_mg = pent.mg; pawn_eg = pent.eg;
    } else {
        for (int c = 0; c < 2; ++c) {
            Color me = (Color)c;
            Color them = (Color)(c ^ 1);
            int sign = (c == 0) ? 1 : -1;
            BB own = pawns_color[me];
            BB their = pawns_color[them];
            BB bb = own;
            while (bb) {
                int s = pop_lsb(bb);
                int f = file_of(s);
                int r = rank_of(s);
                if ((own & FILE_BB[f]) & ~sq_bb(s)) {
                    pawn_mg += sign * -10; pawn_eg += sign * -20;
                }
                if (!(own & ADJ_FILES_MASK[f])) {
                    pawn_mg += sign * -15; pawn_eg += sign * -10;
                }
                if (!(their & PASSED_MASK[me][s])) {
                    int rel_rank = (me == WHITE) ? r : (7 - r);
                    pawn_mg += sign * PASSED_MG[rel_rank];
                    pawn_eg += sign * PASSED_EG[rel_rank];
                }
                BB defenders = PAWN_ATTACKS[them][s] & own;
                if (defenders) {
                    int rel_rank = (me == WHITE) ? r : (7 - r);
                    pawn_mg += sign * (4 + rel_rank * 2);
                    pawn_eg += sign * (2 + rel_rank * 3);
                }
            }
        }
        pent.key = pkey;
        pent.mg = (int16_t)pawn_mg;
        pent.eg = (int16_t)pawn_eg;
    }
    mg += pawn_mg;
    eg += pawn_eg;

    // Пара слонов.
    if (bishop_count[WHITE] >= 2) { mg += 30; eg += 50; }
    if (bishop_count[BLACK] >= 2) { mg -= 30; eg -= 50; }

    // Пешечный щит короля (только в миттельшпиле).
    auto shield = [&](Color c) {
        int ksq = p.king_sq[c];
        int kf = file_of(ksq), kr = rank_of(ksq);
        int dir = (c == WHITE) ? 1 : -1;
        int home = (c == WHITE) ? 0 : 7;
        if (kr != home && kr != home + dir) return 0;
        BB own = pawns_color[c];
        int s = 0;
        for (int df = -1; df <= 1; ++df) {
            int f = kf + df;
            if (f < 0 || f > 7) continue;
            int near_r = kr + dir;
            int far_r = kr + 2 * dir;
            BB nfile = (near_r >= 0 && near_r < 8) ? (1ULL << (near_r * 8 + f)) : 0;
            BB ffile = (far_r >= 0 && far_r < 8) ? (1ULL << (far_r * 8 + f)) : 0;
            if (own & nfile) s += 12;
            else if (own & ffile) s += 6;
            else s -= 15;
        }
        return s;
    };
    mg += shield(WHITE);
    mg -= shield(BLACK);

    // King safety v2: нелинейная функция от суммы весов атакующих.
    // Применяется только если ≥2 разных типа атакующих в зоне.
    for (int c = 0; c < 2; ++c) {
        if (king_attackers_n[c] >= 2) {
            int d = king_danger[c];
            int penalty = (d * d) / 32;
            if (penalty > 600) penalty = 600;
            if (c == WHITE) mg -= penalty;
            else mg += penalty;
        }
    }

    // Threats: висячие/недооценённые фигуры противника, на которые мы нападаем.
    // Считаем что фигура «висит», если мы её атакуем, а её защитников меньше.
    // Простая версия: бонус за атаку нашими меньшими фигурами на их большие.
    for (int c = 0; c < 2; ++c) {
        Color me = (Color)c;
        Color them = (Color)(c ^ 1);
        int sign = (c == 0) ? 1 : -1;
        BB our_pawn_atts = attacks_pawn[me];
        BB their_minors = p.pieces(them, KNIGHT) | p.pieces(them, BISHOP);
        BB their_majors = p.pieces(them, ROOK) | p.pieces(them, QUEEN);
        // Пешки атакуют фигуры.
        int n = popcount(our_pawn_atts & their_minors);
        if (n) { mg += sign * 50 * n; eg += sign * 40 * n; }
        n = popcount(our_pawn_atts & their_majors);
        if (n) { mg += sign * 65 * n; eg += sign * 50 * n; }
        // Все наши фигуры (кроме пешек) атакуют незащищённые фигуры.
        BB safe_for_us = attacks_by[me] & ~attacks_by[them];
        BB hung_minors = their_minors & safe_for_us;
        BB hung_majors = their_majors & safe_for_us;
        BB hung_queen = p.pieces(them, QUEEN) & safe_for_us;
        if (hung_minors) { int k = popcount(hung_minors); mg += sign * 30 * k; eg += sign * 25 * k; }
        if (hung_majors) { int k = popcount(hung_majors); mg += sign * 45 * k; eg += sign * 35 * k; }
        if (hung_queen)  { int k = popcount(hung_queen);  mg += sign * 50 * k; eg += sign * 40 * k; }
    }

    if (phase > MAX_PHASE) phase = MAX_PHASE;
    // tapered-интерполяция; результат с точки зрения white
    // (mg/eg накапливаются с sign).
    return (mg * phase + eg * (MAX_PHASE - phase)) / MAX_PHASE;
}

int evaluate(const Position& p) {
    int hc_score_white = evaluate_hce_white(p);
    int final_white;
#ifdef USE_HALFKP
    // HalfKP-сборка: 80% HalfKP + 20% HCE — тот же рецепт что в NEXT 0.2.
    // Чистый HalfKP на 10M lichess слеп к материалу (sigmoid-компрессия
    // больших перевесов); HCE-доля возвращает материальную опору и резко
    // улучшает отсечения в поиске.
    if (halfkp_available()) {
        int hkp_stm = halfkp_eval_from_acc(p.halfkp_acc, p.stm);
        int hkp_white = (p.stm == WHITE) ? hkp_stm : -hkp_stm;
        final_white = (8 * hkp_white + 2 * hc_score_white) / 10;
        return (p.stm == WHITE) ? final_white : -final_white;
    }
#endif
    if (nnue_available()) {
        int nn_score_white = nnue_eval(p);
        // NEXT: пока NNUE не превзойдёт HCE в одиночку — оставляем тот же
        // блендинг 20/80, что и в 0.2. Меняем архитектуру и датасет, а не
        // долю — иначе теряем ~700 Эло (замерено на 70/30).
        final_white = (8 * nn_score_white + 2 * hc_score_white) / 10;
    } else {
        final_white = hc_score_white;
    }
    return (p.stm == WHITE) ? final_white : -final_white;
}

} // namespace chess

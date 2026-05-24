#include "eval.h"

namespace chess {

// Tapered eval: middlegame и endgame значения интерполируются по фазе.
// Фаза: пешки=0, кони/слоны=1, ладьи=2, ферзи=4. Максимум = 24.
constexpr int PHASE_VAL[7] = { 0, 0, 1, 1, 2, 4, 0 };
constexpr int MAX_PHASE = 24;

// Материал (mg/eg).
constexpr int MG_VAL[7] = { 0, 82, 337, 365, 477, 1025, 0 };
constexpr int EG_VAL[7] = { 0, 94, 281, 297, 512,  936, 0 };

// PST с точки зрения белых (a1 = индекс 0, h8 = 63).
// Зеркалятся для чёрных через XOR 56.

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

// Битмаски файлов / соседних файлов.
static uint64_t FILE_BB[8];
static uint64_t ADJ_FILES[8];
struct PawnMasksInit {
    PawnMasksInit() {
        for (int f = 0; f < 8; ++f) {
            uint64_t fb = 0;
            for (int r = 0; r < 8; ++r) fb |= 1ULL << (r * 8 + f);
            FILE_BB[f] = fb;
        }
        for (int f = 0; f < 8; ++f) {
            ADJ_FILES[f] = 0;
            if (f > 0) ADJ_FILES[f] |= FILE_BB[f - 1];
            if (f < 7) ADJ_FILES[f] |= FILE_BB[f + 1];
        }
    }
} _pmask_init;

// Зона короля: 3x3 вокруг + ряд впереди.
static int KING_ZONE_DR[2] = { 1, -1 };

static int sq_mirror(int sq, Color c) { return c == WHITE ? sq : (sq ^ 56); }

// Псевдо-мобильность: количество клеток, на которые может пойти фигура
// (с проверкой границ, не учитывая шахи).
static const int KNIGHT_DR_E[8] = {2,1,-1,-2,-2,-1,1,2};
static const int KNIGHT_DF_E[8] = {1,2,2,1,-1,-2,-2,-1};
static const int BISH_DR_E[4] = {-1,-1,1,1};
static const int BISH_DF_E[4] = {-1,1,-1,1};
static const int ROOK_DR_E[4] = {-1,1,0,0};
static const int ROOK_DF_E[4] = {0,0,-1,1};

static int knight_mobility(const Board& b, int sq, Color us) {
    int sr = sq >> 3, sf = sq & 7, c = 0;
    for (int i = 0; i < 8; ++i) {
        int r = sr + KNIGHT_DR_E[i], f = sf + KNIGHT_DF_E[i];
        if (r < 0 || r > 7 || f < 0 || f > 7) continue;
        int p = b.squares[r * 8 + f];
        if (!p || color_of(p) != us) c++;
    }
    return c;
}

static int slider_mobility(const Board& b, int sq, Color us, const int* DR, const int* DF, int N) {
    int sr = sq >> 3, sf = sq & 7, c = 0;
    for (int d = 0; d < N; ++d) {
        int r = sr + DR[d], f = sf + DF[d];
        while (r >= 0 && r < 8 && f >= 0 && f < 8) {
            int p = b.squares[r * 8 + f];
            if (!p) { c++; r += DR[d]; f += DF[d]; continue; }
            if (color_of(p) != us) c++;
            break;
        }
    }
    return c;
}

// Бонусы мобильности (mg/eg). Индекс = число доступных клеток.
static const int MOB_KNIGHT_MG[9] = { -62, -53, -12, -4, 3, 13, 22, 28, 33 };
static const int MOB_KNIGHT_EG[9] = { -81, -56, -31, -16, 5, 11, 17, 20, 25 };
static const int MOB_BISHOP_MG[14] = { -48, -20, 16, 26, 38, 51, 55, 63, 63, 68, 81, 81, 91, 98 };
static const int MOB_BISHOP_EG[14] = { -59, -23, -3, 13, 24, 42, 54, 57, 65, 73, 78, 86, 88, 97 };
static const int MOB_ROOK_MG[15] = { -60, -20, 2, 3, 3, 11, 22, 31, 40, 40, 41, 48, 57, 57, 62 };
static const int MOB_ROOK_EG[15] = { -78, -17, 23, 39, 70, 99, 103, 121, 134, 139, 158, 164, 168, 169, 172 };

// Бонусы за проходные пешки по рангу (от своей стороны, ранг 0 = старт).
static const int PASSED_MG[8] = { 0, -11, -16, -22, 27, 79, 175, 0 };
static const int PASSED_EG[8] = { 0,  21,  16,  35, 70, 165, 244, 0 };

int evaluate(const Board& b) {
    int mg = 0, eg = 0, phase = 0;

    uint64_t pawns_w = 0, pawns_b = 0;
    int king_w = b.king_sq[WHITE], king_b = b.king_sq[BLACK];

    // Сначала пройдём один раз чтобы собрать пешечные битборды.
    for (int s = 0; s < 64; ++s) {
        int p = b.squares[s];
        if (!p) continue;
        if (type_of(p) == PT_PAWN) {
            if (color_of(p) == WHITE) pawns_w |= 1ULL << s;
            else pawns_b |= 1ULL << s;
        }
    }

    // Основной проход.
    int bishop_count[2] = {0, 0};
    int king_attackers_mg[2] = {0, 0};

    // Зона короля (3x3 + впередистоящие).
    auto king_zone = [&](int ksq) {
        uint64_t bb = 0;
        int kr = ksq >> 3, kf = ksq & 7;
        for (int dr = -1; dr <= 1; ++dr)
            for (int df = -1; df <= 1; ++df) {
                int r = kr + dr, f = kf + df;
                if (r >= 0 && r < 8 && f >= 0 && f < 8) bb |= 1ULL << (r * 8 + f);
            }
        return bb;
    };
    uint64_t zone[2] = { king_zone(king_w), king_zone(king_b) };

    for (int s = 0; s < 64; ++s) {
        int p = b.squares[s];
        if (!p) continue;
        PieceType pt = type_of(p);
        Color c = color_of(p);
        int sign = (c == WHITE) ? 1 : -1;
        int psq = sq_mirror(s, c);

        mg += sign * (MG_VAL[pt] + PST_MG[pt][psq]);
        eg += sign * (EG_VAL[pt] + PST_EG[pt][psq]);
        phase += PHASE_VAL[pt];

        if (pt == PT_BISHOP) bishop_count[c]++;

        // Мобильность + атаки на зону короля противника.
        Color them = (Color)(c ^ 1);
        uint64_t enemy_zone = zone[them];

        if (pt == PT_KNIGHT) {
            int m = knight_mobility(b, s, c);
            mg += sign * MOB_KNIGHT_MG[m];
            eg += sign * MOB_KNIGHT_EG[m];
            // Атаки на зону врага
            int sr = s >> 3, sf = s & 7;
            for (int i = 0; i < 8; ++i) {
                int r = sr + KNIGHT_DR_E[i], f = sf + KNIGHT_DF_E[i];
                if (r < 0 || r > 7 || f < 0 || f > 7) continue;
                if (enemy_zone & (1ULL << (r * 8 + f))) { king_attackers_mg[them] += 20; break; }
            }
        } else if (pt == PT_BISHOP) {
            int m = slider_mobility(b, s, c, BISH_DR_E, BISH_DF_E, 4);
            if (m > 13) m = 13;
            mg += sign * MOB_BISHOP_MG[m];
            eg += sign * MOB_BISHOP_EG[m];
        } else if (pt == PT_ROOK) {
            int m = slider_mobility(b, s, c, ROOK_DR_E, ROOK_DF_E, 4);
            if (m > 14) m = 14;
            mg += sign * MOB_ROOK_MG[m];
            eg += sign * MOB_ROOK_EG[m];
            // Открытая / полуоткрытая линия.
            int file = s & 7;
            uint64_t own_pawns = (c == WHITE) ? pawns_w : pawns_b;
            uint64_t their_pawns = (c == WHITE) ? pawns_b : pawns_w;
            if (!(FILE_BB[file] & own_pawns)) {
                if (!(FILE_BB[file] & their_pawns)) { mg += sign * 25; eg += sign * 10; } // open
                else { mg += sign * 12; eg += sign * 5; } // semi-open
            }
        }

        // Пешечные структурные оценки.
        if (pt == PT_PAWN) {
            int file = s & 7;
            int rank = s >> 3;
            uint64_t own_pawns = (c == WHITE) ? pawns_w : pawns_b;
            uint64_t their_pawns = (c == WHITE) ? pawns_b : pawns_w;

            // Сдвоенная: ещё одна своя пешка на этом же файле.
            if ((own_pawns & FILE_BB[file]) & ~(1ULL << s)) {
                mg += sign * -10; eg += sign * -20;
            }
            // Изолированная: нет своих на соседних файлах.
            if (!(own_pawns & ADJ_FILES[file])) {
                mg += sign * -15; eg += sign * -10;
            }
            // Проходная: ни одной вражеской впереди на своём + соседних файлах.
            uint64_t front_mask = 0;
            if (c == WHITE) {
                for (int r = rank + 1; r < 8; ++r) front_mask |= (uint64_t)1 << (r * 8);
            } else {
                for (int r = rank - 1; r >= 0; --r) front_mask |= (uint64_t)1 << (r * 8);
            }
            // Развернём в полную маску по 3 файлам (file-1, file, file+1).
            uint64_t blocker_mask = 0;
            for (int df = -1; df <= 1; ++df) {
                int ff = file + df;
                if (ff < 0 || ff > 7) continue;
                if (c == WHITE) {
                    for (int r = rank + 1; r < 8; ++r) blocker_mask |= 1ULL << (r * 8 + ff);
                } else {
                    for (int r = rank - 1; r >= 0; --r) blocker_mask |= 1ULL << (r * 8 + ff);
                }
            }
            if (!(their_pawns & blocker_mask)) {
                int relative_rank = (c == WHITE) ? rank : (7 - rank);
                mg += sign * PASSED_MG[relative_rank];
                eg += sign * PASSED_EG[relative_rank];
            }
        }
    }

    // Пара слонов.
    if (bishop_count[WHITE] >= 2) { mg += 30; eg += 50; }
    if (bishop_count[BLACK] >= 2) { mg -= 30; eg -= 50; }

    // Knight outposts: конь на 4-6 ряду, защищён своей пешкой,
    // и нет вражеской пешки, способной его сбить (на соседних файлах впереди).
    for (int s = 0; s < 64; ++s) {
        int p = b.squares[s];
        if (!p || type_of(p) != PT_KNIGHT) continue;
        Color c = color_of(p);
        int sign = (c == WHITE) ? 1 : -1;
        int rank = s >> 3;
        int file = s & 7;
        int relative_rank = (c == WHITE) ? rank : (7 - rank);
        if (relative_rank < 3 || relative_rank > 5) continue;
        // защищён пешкой?
        int pawn_dir = (c == WHITE) ? -1 : 1;
        int pr = rank + pawn_dir;
        bool defended = false;
        if (pr >= 0 && pr < 8) {
            for (int df : {-1, 1}) {
                int pf = file + df;
                if (pf < 0 || pf > 7) continue;
                int sq2 = pr * 8 + pf;
                int p2 = b.squares[sq2];
                if (p2 && color_of(p2) == c && type_of(p2) == PT_PAWN) { defended = true; break; }
            }
        }
        if (!defended) continue;
        // нет вражеской пешки, способной его атаковать (file±1, спереди).
        uint64_t their_pawns = (c == WHITE) ? pawns_b : pawns_w;
        uint64_t threat_mask = 0;
        for (int df = -1; df <= 1; df += 2) {
            int ff = file + df;
            if (ff < 0 || ff > 7) continue;
            if (c == WHITE) {
                for (int r = rank + 1; r < 8; ++r) threat_mask |= 1ULL << (r * 8 + ff);
            } else {
                for (int r = rank - 1; r >= 0; --r) threat_mask |= 1ULL << (r * 8 + ff);
            }
        }
        if (!(their_pawns & threat_mask)) {
            mg += sign * 30; eg += sign * 20;
        }
    }

    // Ладья на 7-й (для белых) / 2-й (для чёрных) горизонтали.
    for (int s = 0; s < 64; ++s) {
        int p = b.squares[s];
        if (!p || type_of(p) != PT_ROOK) continue;
        Color c = color_of(p);
        int sign = (c == WHITE) ? 1 : -1;
        int rank = s >> 3;
        int relative_rank = (c == WHITE) ? rank : (7 - rank);
        if (relative_rank != 6) continue;
        // Бонус если вражеский король на последней или есть вражеские пешки на 7-й
        Color them = (Color)(c ^ 1);
        int king_their_rank = b.king_sq[them] >> 3;
        int king_relative = (c == WHITE) ? king_their_rank : (7 - king_their_rank);
        uint64_t their_pawns = (c == WHITE) ? pawns_b : pawns_w;
        uint64_t rank7 = 0;
        for (int f = 0; f < 8; ++f) rank7 |= 1ULL << ((c == WHITE ? 6 : 1) * 8 + f);
        if (king_relative == 7 || (their_pawns & rank7)) {
            mg += sign * 20; eg += sign * 30;
        }
    }

    // Связанные пешки (рядом по диагонали = поддержка).
    auto connected_bonus = [&](Color c) {
        uint64_t own = (c == WHITE) ? pawns_w : pawns_b;
        int bonus_mg = 0, bonus_eg = 0;
        for (uint64_t bb = own; bb; bb &= bb - 1) {
            int s = __builtin_ctzll(bb);
            int file = s & 7;
            int rank = s >> 3;
            // Защитник: пешка по соседнему файлу на 1 ряд ниже (с точки зрения цвета).
            int pawn_dir = (c == WHITE) ? -1 : 1;
            int pr = rank + pawn_dir;
            if (pr < 0 || pr > 7) continue;
            bool connected = false;
            for (int df = -1; df <= 1; df += 2) {
                int pf = file + df;
                if (pf < 0 || pf > 7) continue;
                if (own & (1ULL << (pr * 8 + pf))) { connected = true; break; }
            }
            if (connected) {
                int relative_rank = (c == WHITE) ? rank : (7 - rank);
                bonus_mg += 4 + relative_rank * 2;
                bonus_eg += 2 + relative_rank * 3;
            }
        }
        return std::pair<int,int>{bonus_mg, bonus_eg};
    };
    auto cw = connected_bonus(WHITE);
    auto cb = connected_bonus(BLACK);
    mg += cw.first - cb.first;
    eg += cw.second - cb.second;

    // Безопасность короля: пешечный щит (только в миттельшпиле).
    auto pawn_shield = [&](int ksq, Color c) {
        int kf = ksq & 7;
        int kr = ksq >> 3;
        int dir = (c == WHITE) ? 1 : -1;
        // Не считаем щит если король не на 1-2 ряду (для белых).
        int home = (c == WHITE) ? 0 : 7;
        if (kr != home && kr != home + dir) return 0;
        uint64_t own = (c == WHITE) ? pawns_w : pawns_b;
        int score = 0;
        for (int df = -1; df <= 1; ++df) {
            int f = kf + df;
            if (f < 0 || f > 7) continue;
            // Ближайший ряд впереди
            int near_r = kr + dir;
            int far_r = kr + 2 * dir;
            if (near_r >= 0 && near_r < 8 && (own & (1ULL << (near_r * 8 + f)))) score += 12;
            else if (far_r >= 0 && far_r < 8 && (own & (1ULL << (far_r * 8 + f)))) score += 6;
            else score -= 15;
        }
        return score;
    };
    mg += pawn_shield(king_w, WHITE);
    mg -= pawn_shield(king_b, BLACK);

    // Штраф за атакующих в зоне короля.
    mg -= king_attackers_mg[WHITE]; // больше атакующих по белому королю — хуже белым
    mg += king_attackers_mg[BLACK];

    if (phase > MAX_PHASE) phase = MAX_PHASE;
    int score = (mg * phase + eg * (MAX_PHASE - phase)) / MAX_PHASE;
    return (b.stm == WHITE) ? score : -score;
}

} // namespace chess

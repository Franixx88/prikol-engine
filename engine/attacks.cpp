#include "attacks.h"
#include <x86intrin.h>
#include <vector>
#include <cstring>

namespace chess {

BB KNIGHT_ATTACKS[64];
BB KING_ATTACKS[64];
BB PAWN_ATTACKS[2][64];
BB ROOK_MASKS[64];
BB BISHOP_MASKS[64];
BB* ROOK_ATTACKS[64];
BB* BISHOP_ATTACKS[64];

static std::vector<BB> rook_pool;
static std::vector<BB> bishop_pool;

// Slow ray attacks (для инициализации только).
static BB slide_attacks(int sq, BB occ, const int* dr, const int* df, int N) {
    BB result = 0;
    int sr = sq >> 3, sf = sq & 7;
    for (int d = 0; d < N; ++d) {
        int r = sr + dr[d], f = sf + df[d];
        while (r >= 0 && r < 8 && f >= 0 && f < 8) {
            int t = r * 8 + f;
            result |= 1ULL << t;
            if (occ & (1ULL << t)) break;
            r += dr[d]; f += df[d];
        }
    }
    return result;
}

// Маска "релевантной оккупации" — без краёв доски.
static BB slide_mask(int sq, const int* dr, const int* df, int N) {
    BB result = 0;
    int sr = sq >> 3, sf = sq & 7;
    for (int d = 0; d < N; ++d) {
        int r = sr + dr[d], f = sf + df[d];
        // Стоп ДО последней клетки на этой линии (она не влияет на атаку).
        while (true) {
            int nr = r + dr[d], nf = f + df[d];
            if (nr < 0 || nr > 7 || nf < 0 || nf > 7) break;
            result |= 1ULL << (r * 8 + f);
            r = nr; f = nf;
        }
    }
    return result;
}

void init_attacks() {
    // Knight
    static const int KDR[8] = {2,1,-1,-2,-2,-1,1,2};
    static const int KDF[8] = {1,2,2,1,-1,-2,-2,-1};
    for (int s = 0; s < 64; ++s) {
        BB att = 0;
        int sr = s >> 3, sf = s & 7;
        for (int i = 0; i < 8; ++i) {
            int r = sr + KDR[i], f = sf + KDF[i];
            if (r >= 0 && r < 8 && f >= 0 && f < 8) att |= 1ULL << (r * 8 + f);
        }
        KNIGHT_ATTACKS[s] = att;
    }
    // King
    for (int s = 0; s < 64; ++s) {
        BB att = 0;
        int sr = s >> 3, sf = s & 7;
        for (int dr = -1; dr <= 1; ++dr)
            for (int df = -1; df <= 1; ++df) {
                if (!dr && !df) continue;
                int r = sr + dr, f = sf + df;
                if (r >= 0 && r < 8 && f >= 0 && f < 8) att |= 1ULL << (r * 8 + f);
            }
        KING_ATTACKS[s] = att;
    }
    // Pawn attacks
    for (int s = 0; s < 64; ++s) {
        BB w = 0, b = 0;
        int sr = s >> 3, sf = s & 7;
        if (sr + 1 < 8) {
            if (sf - 1 >= 0) w |= 1ULL << ((sr + 1) * 8 + (sf - 1));
            if (sf + 1 < 8) w |= 1ULL << ((sr + 1) * 8 + (sf + 1));
        }
        if (sr - 1 >= 0) {
            if (sf - 1 >= 0) b |= 1ULL << ((sr - 1) * 8 + (sf - 1));
            if (sf + 1 < 8) b |= 1ULL << ((sr - 1) * 8 + (sf + 1));
        }
        PAWN_ATTACKS[WHITE][s] = w;
        PAWN_ATTACKS[BLACK][s] = b;
    }
    // Sliders via PEXT
    static const int RDR[4] = {-1,1,0,0};
    static const int RDF[4] = {0,0,-1,1};
    static const int BDR[4] = {-1,-1,1,1};
    static const int BDF[4] = {-1,1,-1,1};

    rook_pool.clear();
    bishop_pool.clear();
    // Грубые оценки размеров (~4096*64 для ладей, ~512*64 для слонов).
    rook_pool.reserve(64 * 4096);
    bishop_pool.reserve(64 * 512);

    for (int s = 0; s < 64; ++s) {
        // Rook
        BB rmask = slide_mask(s, RDR, RDF, 4);
        ROOK_MASKS[s] = rmask;
        int rbits = popcount(rmask);
        int rsize = 1 << rbits;
        size_t roff = rook_pool.size();
        rook_pool.resize(roff + rsize);
        ROOK_ATTACKS[s] = rook_pool.data() + roff;
        for (int i = 0; i < rsize; ++i) {
            BB occ = _pdep_u64((BB)i, rmask);
            ROOK_ATTACKS[s][i] = slide_attacks(s, occ, RDR, RDF, 4);
        }
        // Bishop
        BB bmask = slide_mask(s, BDR, BDF, 4);
        BISHOP_MASKS[s] = bmask;
        int bbits = popcount(bmask);
        int bsize = 1 << bbits;
        size_t boff = bishop_pool.size();
        bishop_pool.resize(boff + bsize);
        BISHOP_ATTACKS[s] = bishop_pool.data() + boff;
        for (int i = 0; i < bsize; ++i) {
            BB occ = _pdep_u64((BB)i, bmask);
            BISHOP_ATTACKS[s][i] = slide_attacks(s, occ, BDR, BDF, 4);
        }
    }
    // После resize данные стабильны (pool больше не растёт).
    // Перепривяжем указатели на финальный data() — vector::data может смещаться при resize.
    {
        size_t off = 0;
        for (int s = 0; s < 64; ++s) {
            int n = 1 << popcount(ROOK_MASKS[s]);
            ROOK_ATTACKS[s] = rook_pool.data() + off;
            off += n;
        }
    }
    {
        size_t off = 0;
        for (int s = 0; s < 64; ++s) {
            int n = 1 << popcount(BISHOP_MASKS[s]);
            BISHOP_ATTACKS[s] = bishop_pool.data() + off;
            off += n;
        }
    }
}

BB rook_attacks(int sq, BB occ) {
    return ROOK_ATTACKS[sq][_pext_u64(occ, ROOK_MASKS[sq])];
}

BB bishop_attacks(int sq, BB occ) {
    return BISHOP_ATTACKS[sq][_pext_u64(occ, BISHOP_MASKS[sq])];
}

} // namespace chess

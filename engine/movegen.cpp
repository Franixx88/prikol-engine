#include "movegen.h"

namespace chess {

static inline void add(MoveList& out, int from, int to, uint8_t flag) {
    out.emplace_back(from, to, flag);
}

static inline void add_promos(MoveList& out, int from, int to, bool capture, bool captures_only) {
    uint8_t base = capture ? MF_PROMO_NC : MF_PROMO_N;
    add(out, from, to, (uint8_t)(base + 3)); // Q
    if (!captures_only) {
        add(out, from, to, (uint8_t)(base + 0)); // N
        add(out, from, to, (uint8_t)(base + 1)); // B
        add(out, from, to, (uint8_t)(base + 2)); // R
    }
}

template<Color Us>
static void gen_pawn_moves(const Position& p, MoveList& out, bool captures_only) {
    constexpr Color Them = Us == WHITE ? BLACK : WHITE;
    constexpr BB RANK_PROMO = Us == WHITE ? RANK_8 : RANK_1;
    constexpr BB RANK_3REL = Us == WHITE ? RANK_3 : RANK_6;
    constexpr int Up = Us == WHITE ? NORTH : SOUTH;
    constexpr int UpUp = 2 * Up;
    constexpr int UpL = Us == WHITE ? NORTH_WEST : SOUTH_WEST;
    constexpr int UpR = Us == WHITE ? NORTH_EAST : SOUTH_EAST;

    BB pawns = p.pieces(Us, PAWN);
    BB empty = ~p.occ_all;
    BB enemies = p.byColor[Them];

    // Single push (non-promo)
    BB pawns_no_promo = pawns & ~(Us == WHITE ? RANK_7 : RANK_2);
    BB pawns_to_promo = pawns & (Us == WHITE ? RANK_7 : RANK_2);

    if (!captures_only) {
        BB push1 = pawn_push<Us>(pawns_no_promo) & empty;
        BB tmp = push1;
        while (tmp) {
            int to = pop_lsb(tmp);
            add(out, to - Up, to, MF_QUIET);
        }
        // Double push
        BB push2 = pawn_push<Us>(push1 & RANK_3REL) & empty;
        while (push2) {
            int to = pop_lsb(push2);
            add(out, to - UpUp, to, MF_DPP);
        }
    }

    // Captures (non-promo)
    BB cap_l = pawn_atts_l<Us>(pawns_no_promo) & enemies;
    while (cap_l) {
        int to = pop_lsb(cap_l);
        add(out, to - UpL, to, MF_CAPTURE);
    }
    BB cap_r = pawn_atts_r<Us>(pawns_no_promo) & enemies;
    while (cap_r) {
        int to = pop_lsb(cap_r);
        add(out, to - UpR, to, MF_CAPTURE);
    }

    // Promotions
    if (pawns_to_promo) {
        BB push_p = pawn_push<Us>(pawns_to_promo) & empty;
        while (push_p) {
            int to = pop_lsb(push_p);
            add_promos(out, to - Up, to, false, captures_only);
        }
        BB capl_p = pawn_atts_l<Us>(pawns_to_promo) & enemies;
        while (capl_p) {
            int to = pop_lsb(capl_p);
            add_promos(out, to - UpL, to, true, captures_only);
        }
        BB capr_p = pawn_atts_r<Us>(pawns_to_promo) & enemies;
        while (capr_p) {
            int to = pop_lsb(capr_p);
            add_promos(out, to - UpR, to, true, captures_only);
        }
    }

    // En passant
    if (p.ep_sq >= 0) {
        BB epbb = sq_bb(p.ep_sq);
        BB ep_attackers = pawns & PAWN_ATTACKS[Them][p.ep_sq];
        while (ep_attackers) {
            int from = pop_lsb(ep_attackers);
            (void)epbb;
            add(out, from, p.ep_sq, MF_EP);
        }
    }
    (void)RANK_PROMO;
}

template<Color Us>
static void gen_piece_moves(const Position& p, MoveList& out, bool captures_only) {
    constexpr Color Them = Us == WHITE ? BLACK : WHITE;
    BB our = p.byColor[Us];
    BB their = p.byColor[Them];
    BB occ = p.occ_all;
    BB targets = captures_only ? their : ~our;

    // Knights
    BB knights = p.pieces(Us, KNIGHT);
    while (knights) {
        int from = pop_lsb(knights);
        BB atts = KNIGHT_ATTACKS[from] & targets;
        while (atts) {
            int to = pop_lsb(atts);
            bool cap = their & sq_bb(to);
            add(out, from, to, cap ? MF_CAPTURE : MF_QUIET);
        }
    }
    // Bishops
    BB bishops = p.pieces(Us, BISHOP);
    while (bishops) {
        int from = pop_lsb(bishops);
        BB atts = bishop_attacks(from, occ) & targets;
        while (atts) {
            int to = pop_lsb(atts);
            bool cap = their & sq_bb(to);
            add(out, from, to, cap ? MF_CAPTURE : MF_QUIET);
        }
    }
    // Rooks
    BB rooks = p.pieces(Us, ROOK);
    while (rooks) {
        int from = pop_lsb(rooks);
        BB atts = rook_attacks(from, occ) & targets;
        while (atts) {
            int to = pop_lsb(atts);
            bool cap = their & sq_bb(to);
            add(out, from, to, cap ? MF_CAPTURE : MF_QUIET);
        }
    }
    // Queens
    BB queens = p.pieces(Us, QUEEN);
    while (queens) {
        int from = pop_lsb(queens);
        BB atts = (rook_attacks(from, occ) | bishop_attacks(from, occ)) & targets;
        while (atts) {
            int to = pop_lsb(atts);
            bool cap = their & sq_bb(to);
            add(out, from, to, cap ? MF_CAPTURE : MF_QUIET);
        }
    }
    // King moves
    int ksq = p.king_sq[Us];
    if (ksq >= 0) {
        BB atts = KING_ATTACKS[ksq] & targets;
        while (atts) {
            int to = pop_lsb(atts);
            bool cap = their & sq_bb(to);
            add(out, ksq, to, cap ? MF_CAPTURE : MF_QUIET);
        }
        // Castling
        if (!captures_only) {
            uint8_t kc = (Us == WHITE) ? CR_WK : CR_BK;
            uint8_t qc = (Us == WHITE) ? CR_WQ : CR_BQ;
            int home = (Us == WHITE) ? 4 : 60;
            if (ksq == home) {
                if ((p.castling & kc)
                    && !(occ & ((sq_bb(home + 1)) | sq_bb(home + 2)))
                    && !p.sq_attacked(home, Them)
                    && !p.sq_attacked(home + 1, Them)
                    && !p.sq_attacked(home + 2, Them))
                    add(out, ksq, home + 2, MF_KCASTLE);
                if ((p.castling & qc)
                    && !(occ & (sq_bb(home - 1) | sq_bb(home - 2) | sq_bb(home - 3)))
                    && !p.sq_attacked(home, Them)
                    && !p.sq_attacked(home - 1, Them)
                    && !p.sq_attacked(home - 2, Them))
                    add(out, ksq, home - 2, MF_QCASTLE);
            }
        }
    }
}

void generate_pseudo(const Position& p, MoveList& out, bool captures_only) {
    if (p.stm == WHITE) {
        gen_pawn_moves<WHITE>(p, out, captures_only);
        gen_piece_moves<WHITE>(p, out, captures_only);
    } else {
        gen_pawn_moves<BLACK>(p, out, captures_only);
        gen_piece_moves<BLACK>(p, out, captures_only);
    }
}

bool is_legal(Position& p, const Move& m) {
    Color us = p.stm;
    p.make_move(m);
    bool ok = !p.sq_attacked(p.king_sq[us], p.stm);
    p.unmake_move();
    return ok;
}

void generate_legal(Position& p, MoveList& out) {
    MoveList pseudo;
    pseudo.reserve(64);
    generate_pseudo(p, pseudo, false);
    for (auto& m : pseudo) if (is_legal(p, m)) out.push_back(m);
}

uint64_t perft(Position& p, int depth) {
    if (depth == 0) return 1;
    MoveList moves;
    moves.reserve(64);
    generate_pseudo(p, moves, false);
    if (depth == 1) {
        uint64_t cnt = 0;
        for (auto& m : moves) if (is_legal(p, m)) cnt++;
        return cnt;
    }
    uint64_t cnt = 0;
    Color us = p.stm;
    for (auto& m : moves) {
        p.make_move(m);
        if (!p.sq_attacked(p.king_sq[us], p.stm)) cnt += perft(p, depth - 1);
        p.unmake_move();
    }
    return cnt;
}

} // namespace chess

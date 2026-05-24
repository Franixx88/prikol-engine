#include "movegen.h"

namespace chess {

static inline void add_move(MoveList& out, int from, int to, uint8_t flag) {
    Move m; m.from = from; m.to = to; m.flag = flag; m.score = 0;
    out.push_back(m);
}

static void add_pawn_moves(const Board& b, MoveList& out, int from, int to, bool capture, bool captures_only) {
    int tr = to >> 3;
    bool promo = (tr == 0 || tr == 7);
    if (promo) {
        uint8_t base = capture ? MF_PROMO_NC : MF_PROMO_N;
        // Always include promotions (queen capture is loud)
        add_move(out, from, to, (uint8_t)(base + 3)); // Q
        if (!captures_only) {
            add_move(out, from, to, (uint8_t)(base + 0)); // N
            add_move(out, from, to, (uint8_t)(base + 1)); // B
            add_move(out, from, to, (uint8_t)(base + 2)); // R
        }
    } else {
        add_move(out, from, to, capture ? MF_CAPTURE : MF_QUIET);
    }
}

static const int KNIGHT_DR[8] = {2,1,-1,-2,-2,-1,1,2};
static const int KNIGHT_DF[8] = {1,2,2,1,-1,-2,-2,-1};
static const int KING_DR[8] = {-1,-1,-1,0,0,1,1,1};
static const int KING_DF[8] = {-1,0,1,-1,1,-1,0,1};
static const int ROOK_DR[4] = {-1,1,0,0};
static const int ROOK_DF[4] = {0,0,-1,1};
static const int BISH_DR[4] = {-1,-1,1,1};
static const int BISH_DF[4] = {-1,1,-1,1};

void generate_moves(const Board& b, MoveList& out, bool captures_only) {
    Color us = b.stm;
    Color them = (Color)(us ^ 1);
    int pawn_dir = (us == WHITE) ? 1 : -1;
    int start_rank = (us == WHITE) ? 1 : 6;

    for (int sq = 0; sq < 64; ++sq) {
        int piece = b.squares[sq];
        if (!piece || color_of(piece) != us) continue;
        PieceType pt = type_of(piece);
        int sr = sq >> 3, sf = sq & 7;

        if (pt == PT_PAWN) {
            int one = sq + pawn_dir * 8;
            if (one >= 0 && one < 64 && !b.squares[one]) {
                if (!captures_only)
                    add_pawn_moves(b, out, sq, one, false, false);
                else if ((one >> 3) == 0 || (one >> 3) == 7)
                    add_pawn_moves(b, out, sq, one, false, true); // promo even if no capture
                if (sr == start_rank && !captures_only) {
                    int two = sq + pawn_dir * 16;
                    if (!b.squares[two])
                        add_move(out, sq, two, MF_DPP);
                }
            }
            for (int df : {-1, 1}) {
                int tf = sf + df;
                if (tf < 0 || tf > 7) continue;
                int tsq = one + df;
                int target = b.squares[tsq];
                if (target && color_of(target) == them)
                    add_pawn_moves(b, out, sq, tsq, true, captures_only);
                if (b.ep_sq == tsq)
                    add_move(out, sq, tsq, MF_EP);
            }
        } else if (pt == PT_KNIGHT) {
            for (int i = 0; i < 8; ++i) {
                int r = sr + KNIGHT_DR[i], f = sf + KNIGHT_DF[i];
                if (r < 0 || r > 7 || f < 0 || f > 7) continue;
                int tsq = r * 8 + f;
                int tp = b.squares[tsq];
                if (!tp) {
                    if (!captures_only) add_move(out, sq, tsq, MF_QUIET);
                } else if (color_of(tp) == them) {
                    add_move(out, sq, tsq, MF_CAPTURE);
                }
            }
        } else if (pt == PT_KING) {
            for (int i = 0; i < 8; ++i) {
                int r = sr + KING_DR[i], f = sf + KING_DF[i];
                if (r < 0 || r > 7 || f < 0 || f > 7) continue;
                int tsq = r * 8 + f;
                int tp = b.squares[tsq];
                if (!tp) {
                    if (!captures_only) add_move(out, sq, tsq, MF_QUIET);
                } else if (color_of(tp) == them) {
                    add_move(out, sq, tsq, MF_CAPTURE);
                }
            }
            if (!captures_only) {
                // Castling
                uint8_t kc = (us == WHITE) ? CR_WK : CR_BK;
                uint8_t qc = (us == WHITE) ? CR_WQ : CR_BQ;
                int home = (us == WHITE) ? 4 : 60;
                if (sq == home) {
                    if ((b.castling & kc) && !b.squares[home + 1] && !b.squares[home + 2]
                        && !b.sq_attacked(home, them) && !b.sq_attacked(home + 1, them)
                        && !b.sq_attacked(home + 2, them))
                        add_move(out, sq, home + 2, MF_KCASTLE);
                    if ((b.castling & qc) && !b.squares[home - 1] && !b.squares[home - 2] && !b.squares[home - 3]
                        && !b.sq_attacked(home, them) && !b.sq_attacked(home - 1, them)
                        && !b.sq_attacked(home - 2, them))
                        add_move(out, sq, home - 2, MF_QCASTLE);
                }
            }
        } else {
            const int* DR; const int* DF; int N;
            if (pt == PT_BISHOP) { DR = BISH_DR; DF = BISH_DF; N = 4; }
            else if (pt == PT_ROOK) { DR = ROOK_DR; DF = ROOK_DF; N = 4; }
            else { // QUEEN - do both
                for (int i = 0; i < 8; ++i) {
                    int dr = (i < 4) ? ROOK_DR[i] : BISH_DR[i - 4];
                    int df = (i < 4) ? ROOK_DF[i] : BISH_DF[i - 4];
                    int r = sr + dr, f = sf + df;
                    while (r >= 0 && r < 8 && f >= 0 && f < 8) {
                        int tsq = r * 8 + f;
                        int tp = b.squares[tsq];
                        if (!tp) {
                            if (!captures_only) add_move(out, sq, tsq, MF_QUIET);
                        } else {
                            if (color_of(tp) == them) add_move(out, sq, tsq, MF_CAPTURE);
                            break;
                        }
                        r += dr; f += df;
                    }
                }
                continue;
            }
            for (int i = 0; i < N; ++i) {
                int r = sr + DR[i], f = sf + DF[i];
                while (r >= 0 && r < 8 && f >= 0 && f < 8) {
                    int tsq = r * 8 + f;
                    int tp = b.squares[tsq];
                    if (!tp) {
                        if (!captures_only) add_move(out, sq, tsq, MF_QUIET);
                    } else {
                        if (color_of(tp) == them) add_move(out, sq, tsq, MF_CAPTURE);
                        break;
                    }
                    r += DR[i]; f += DF[i];
                }
            }
        }
    }
}

bool is_legal(Board& b, const Move& m) {
    Color us = b.stm;
    b.make_move(m);
    bool ok = !b.sq_attacked(b.king_sq[us], b.stm);
    b.unmake_move();
    return ok;
}

void generate_legal(Board& b, MoveList& out) {
    MoveList pseudo;
    pseudo.reserve(64);
    generate_moves(b, pseudo, false);
    for (auto& m : pseudo) if (is_legal(b, m)) out.push_back(m);
}

} // namespace chess

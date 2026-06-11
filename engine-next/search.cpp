#include "search.h"
#include "eval.h"
#include "attacks.h"
#include "bitboard.h"
#include <algorithm>
#include <cstring>
#include <iostream>

namespace chess {

constexpr int INF_SCORE = 30000;
constexpr int MATE_SCORE = 29000;

Searcher::Searcher() : tt(TT_DEFAULT_ENTRIES) {
    for (int i = 0; i < 128; ++i) { killers[i][0] = killers[i][1] = Move{}; }
    std::memset(history_h, 0, sizeof(history_h));
    for (int i = 0; i < 64; ++i) for (int j = 0; j < 64; ++j) counter_moves[i][j] = Move{};
    for (int i = 0; i < 256; ++i) prev_move_stack[i] = Move{};
}

void Searcher::set_hash_mb(int mb) {
    if (mb < 1) mb = 1;
    size_t bytes = (size_t)mb * 1024 * 1024;
    size_t entries = 1;
    while (entries * 2 * sizeof(TTEntry) <= bytes) entries *= 2;
    tt.assign(entries, TTEntry{});
    tt_mask = entries - 1;
    tt_age = 0;
}

bool Searcher::time_up() {
    if (stop_flag.load()) return true;
    if (time_budget_ms <= 0) return false;
    if ((nodes & 2047) != 0) return false;
    auto now = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - start_time).count();
    return elapsed >= time_budget_ms;
}

int Searcher::see(const Position& p, const Move& m) {
    int from = m.from(), to = m.to();
    int attacker_pt = type_of(p.board[from]);
    int victim_pt;
    if (m.flag() == MF_EP) victim_pt = PAWN;
    else victim_pt = type_of(p.board[to]);
    if (!victim_pt && !m.is_promo()) return 0;

    int gain[32];
    int d = 0;
    gain[0] = PIECE_VALUE[victim_pt];
    if (m.is_promo()) {
        gain[0] += PIECE_VALUE[m.promo_type()] - PIECE_VALUE[PAWN];
        attacker_pt = m.promo_type();
    }

    BB occ = p.occ_all ^ sq_bb(from);
    if (m.flag() == MF_EP) {
        int cap_sq = (p.stm == WHITE) ? to - 8 : to + 8;
        occ ^= sq_bb(cap_sq);
    }

    BB non_slider_atts =
          (PAWN_ATTACKS[BLACK][to] & p.pieces(WHITE, PAWN))
        | (PAWN_ATTACKS[WHITE][to] & p.pieces(BLACK, PAWN))
        | (KNIGHT_ATTACKS[to] & p.byType[KNIGHT])
        | (KING_ATTACKS[to] & p.byType[KING]);
    BB diag_sliders = p.byType[BISHOP] | p.byType[QUEEN];
    BB orth_sliders = p.byType[ROOK] | p.byType[QUEEN];

    auto current_attackers = [&](BB cur_occ) {
        return (non_slider_atts
              | (bishop_attacks(to, cur_occ) & diag_sliders)
              | (rook_attacks(to, cur_occ) & orth_sliders)) & cur_occ;
    };

    BB attackers = current_attackers(occ);
    Color side = ~p.stm;
    int curr_piece = attacker_pt;

    while (true) {
        d++;
        gain[d] = PIECE_VALUE[curr_piece] - gain[d - 1];
        if (std::max(-gain[d - 1], gain[d]) < 0) break;
        BB side_atts = attackers & p.byColor[side];
        if (!side_atts) break;
        int pt = PT_NONE, from_sq = -1;
        for (int try_pt = PAWN; try_pt <= KING; ++try_pt) {
            BB cands = side_atts & p.byType[try_pt];
            if (cands) { from_sq = lsb(cands); pt = try_pt; break; }
        }
        if (pt == PT_NONE) break;
        occ ^= sq_bb(from_sq);
        attackers = current_attackers(occ);
        curr_piece = pt;
        side = ~side;
    }
    while (--d) gain[d - 1] = -std::max(-gain[d - 1], gain[d]);
    return gain[0];
}

void Searcher::score_moves(Position& p, MoveList& moves, const Move& tt_move, int ply, const Move& counter) {
    for (auto& m : moves) {
        if (m == tt_move) { m.score = 1000000; continue; }
        if (m.is_capture()) {
            int victim_pt;
            int attacker_pt = type_of(p.board[m.from()]);
            if (m.flag() == MF_EP) victim_pt = PAWN;
            else victim_pt = type_of(p.board[m.to()]);
            int mvv_lva = PIECE_VALUE[victim_pt] * 10 - attacker_pt;
            int see_v = see(p, m);
            m.score = (see_v >= 0 ? 500000 : 100000) + mvv_lva;
        } else if (m.is_promo()) {
            m.score = 450000 + PIECE_VALUE[m.promo_type()];
        } else if (killers[ply][0] == m) m.score = 400000;
        else if (killers[ply][1] == m) m.score = 390000;
        else if (!counter.is_null() && m == counter) m.score = 380000;
        else {
            Piece pc = p.board[m.from()];
            m.score = std::min(370000, history_h[pc][m.to()]);
        }
    }
}

void Searcher::pick_move(MoveList& moves, int start) {
    int best = start;
    for (int i = start + 1; i < (int)moves.size(); ++i)
        if (moves[i].score > moves[best].score) best = i;
    if (best != start) std::swap(moves[start], moves[best]);
}

int Searcher::quiesce(Position& p, int alpha, int beta, int ply) {
    nodes++;
    if (time_up()) { stopped = true; return 0; }

    int stand = evaluate(p);
    if (stand >= beta) return beta;
    if (stand + PIECE_VALUE[QUEEN] + 200 < alpha) return alpha;
    if (alpha < stand) alpha = stand;

    MoveList moves;
    moves.reserve(32);
    generate_pseudo(p, moves, true);
    Move dummy, no_counter;
    score_moves(p, moves, dummy, ply, no_counter);

    for (int i = 0; i < (int)moves.size(); ++i) {
        pick_move(moves, i);
        Move m = moves[i];
        if (m.is_capture() && !m.is_promo()) {
            if (see(p, m) < 0) continue;
            int victim_pt = (m.flag() == MF_EP) ? PAWN : type_of(p.board[m.to()]);
            if (stand + PIECE_VALUE[victim_pt] + 200 < alpha) continue;
        }
        if (!is_legal(p, m)) continue;
        p.make_move(m);
        int score = -quiesce(p, -beta, -alpha, ply + 1);
        p.unmake_move();
        if (stopped) return 0;
        if (score >= beta) return beta;
        if (score > alpha) alpha = score;
    }
    return alpha;
}

int Searcher::negamax(Position& p, int depth, int ply, int alpha, int beta, Move excluded) {
    nodes++;
    if (time_up()) { stopped = true; return 0; }

    if (ply > 0) {
        if (p.halfmove >= 100) return 0;
        // Правило 3-кратного повторения по FIDE — нужны 2 ПРЕДЫДУЩИХ появления
        // позиции (текущее + 2 = 3 раза). НО внутри текущего поиска одного
        // повторения уже достаточно, потому что в реальной игре сторона,
        // которой ничья нужна, всегда сможет добиться 3-fold. Различаем по
        // root_history_size: позиции до старта поиска — из game history,
        // после — из текущего search path.
        int reps = 0;
        int hist_size = (int)p.history.size();
        int min_i = std::max(0, hist_size - p.halfmove);
        for (int i = hist_size - 2; i >= min_i; i -= 2) {
            if (p.history[i].key == p.key) {
                reps++;
                if (i >= root_history_size) return 0;  // повтор внутри поиска
                if (reps >= 2) return 0;               // строгая 3-fold из game history
            }
        }
    }

    if (depth <= 0) return quiesce(p, alpha, beta, ply);

    bool is_singular_search = !excluded.is_null();

    uint64_t idx = p.key & tt_mask;
    TTEntry& entry = tt[idx];
    Move tt_move;
    int16_t tt_eval = EVAL_NONE;
    int tt_score = 0; uint8_t tt_flag = TT_NONE; uint8_t tt_depth = 0;
    bool tt_hit = false;
    if (!is_singular_search && entry.key == p.key) {
        tt_hit = true;
        tt_move = entry.best;
        tt_eval = entry.eval;
        tt_score = entry.score;
        tt_flag = entry.flag;
        tt_depth = entry.depth;
        if (entry.depth >= depth && ply > 0) {
            int s = entry.score;
            if (entry.flag == TT_EXACT) return s;
            if (entry.flag == TT_LOWER && s >= beta) return s;
            if (entry.flag == TT_UPPER && s <= alpha) return s;
        }
    }

    bool in_check = p.in_check();
    if (in_check) depth++;

    bool pv_node = (beta - alpha) > 1;

    int static_eval = 0;
    bool have_eval = false;
    if (!in_check) {
        if (tt_eval != EVAL_NONE) { static_eval = tt_eval; have_eval = true; }
        else { static_eval = evaluate(p); have_eval = true; }
    }

    // Reverse futility pruning
    if (!pv_node && !in_check && ply > 0 && depth <= 6) {
        int margin = 85 * depth;
        if (static_eval - margin >= beta) return static_eval - margin;
    }

    // Null-move pruning (R зависит от глубины и от того насколько мы выше beta)
    if (!pv_node && !in_check && depth >= 3 && ply > 0
        && p.has_non_pawn_material(p.stm) && static_eval >= beta) {
        int R = 3 + depth / 3 + std::min((static_eval - beta) / 200, 3);
        p.make_null_move();
        prev_move_stack[ply] = Move{};
        int null_score = -negamax(p, depth - 1 - R, ply + 1, -beta, -beta + 1);
        p.unmake_null_move();
        if (stopped) return 0;
        if (null_score >= beta) {
            if (null_score >= MATE_SCORE - 100) null_score = beta;
            return null_score;
        }
    }

    // IID: на PV-узле глубины ≥6 без TT-хода делаем mini-поиск чтобы заполнить TT.
    if (pv_node && tt_move.is_null() && depth >= 6) {
        negamax(p, depth - 2, ply, alpha, beta);
        if (stopped) return 0;
        if (entry.key == p.key) tt_move = entry.best;
    }

    Move counter;
    if (ply > 0) {
        const Move& prev = prev_move_stack[ply - 1];
        if (!prev.is_null()) counter = counter_moves[prev.from()][prev.to()];
    }

    MoveList moves;
    moves.reserve(64);
    generate_pseudo(p, moves, false);
    score_moves(p, moves, tt_move, ply, counter);

    int orig_alpha = alpha;
    int best_score = -INF_SCORE;
    Move best_move;
    int legal = 0;
    int quiet_count = 0;
    Move tried_quiets[64];
    int tried_quiet_n = 0;

    for (int i = 0; i < (int)moves.size(); ++i) {
        pick_move(moves, i);
        Move m = moves[i];
        if (m == excluded) continue;
        bool is_quiet = !m.is_capture() && !m.is_promo();

        // Singular extensions: если TT-ход на достаточной глубине и с LOWER-bound оценкой,
        // ищем остальные ходы при урезанной beta. Если все ниже — TT-ход уникален, +1 к глубине.
        int extension = 0;
        if (!is_singular_search && m == tt_move && depth >= 8 && ply > 0
            && tt_hit && tt_depth >= depth - 3
            && (tt_flag == TT_LOWER || tt_flag == TT_EXACT)
            && std::abs(tt_score) < MATE_SCORE - 100) {
            int sBeta = tt_score - 2 * depth;
            int sDepth = (depth - 1) / 2;
            int sScore = negamax(p, sDepth, ply, sBeta - 1, sBeta, m);
            if (stopped) return 0;
            if (sScore < sBeta) extension = 1;
        }

        // LMP
        if (!pv_node && !in_check && depth <= 3 && legal >= 1 && is_quiet) {
            int lmp_limit = 5 + depth * depth * 2;
            if (quiet_count >= lmp_limit) continue;
        }
        // Futility
        if (!pv_node && !in_check && depth <= 3 && legal >= 1 && is_quiet) {
            int margin[4] = { 0, 150, 300, 500 };
            if (static_eval + margin[depth] <= alpha) continue;
        }

        if (!is_legal(p, m)) continue;
        legal++;
        if (is_quiet) {
            quiet_count++;
            if (tried_quiet_n < 64) tried_quiets[tried_quiet_n++] = m;
        }

        prev_move_stack[ply] = m;
        p.make_move(m);
        int score;
        bool gives_check = p.in_check();
        int new_depth = depth - 1 + extension;

        bool can_reduce = (legal >= 4) && (depth >= 3) && !in_check && !gives_check && is_quiet
                          && extension == 0;
        if (can_reduce) {
            int R = 1 + (legal >= 4 ? 1 : 0)
                      + (legal >= 12 ? 1 : 0)
                      + (depth >= 7 ? 1 : 0);
            if (R >= new_depth) R = new_depth - 1;
            score = -negamax(p, new_depth - R, ply + 1, -alpha - 1, -alpha);
            if (score > alpha)
                score = -negamax(p, new_depth, ply + 1, -beta, -alpha);
        } else if (legal == 1) {
            score = -negamax(p, new_depth, ply + 1, -beta, -alpha);
        } else {
            score = -negamax(p, new_depth, ply + 1, -alpha - 1, -alpha);
            if (score > alpha && score < beta)
                score = -negamax(p, new_depth, ply + 1, -beta, -alpha);
        }
        p.unmake_move();
        if (stopped) return 0;

        if (score > best_score) {
            best_score = score;
            best_move = m;
            if (score > alpha) {
                alpha = score;
                if (alpha >= beta) {
                    if (is_quiet) {
                        if (!(killers[ply][0] == m)) {
                            killers[ply][1] = killers[ply][0];
                            killers[ply][0] = m;
                        }
                        // Bonus главному ходу.
                        const int HIST_MAX = 16000;
                        int bonus = depth * depth;
                        Piece pc = p.board[m.from()];
                        int& h = history_h[pc][m.to()];
                        h += bonus - h * std::abs(bonus) / HIST_MAX;
                        // Malus тем тихим ходам, которые мы пробовали, но не дали отсечения.
                        for (int j = 0; j < tried_quiet_n - 1; ++j) {
                            const Move& qm = tried_quiets[j];
                            Piece qp = p.board[qm.from()];
                            int& qh = history_h[qp][qm.to()];
                            qh += -bonus - qh * std::abs(bonus) / HIST_MAX;
                        }
                        if (ply > 0) {
                            const Move& prev = prev_move_stack[ply - 1];
                            if (!prev.is_null())
                                counter_moves[prev.from()][prev.to()] = m;
                        }
                    }
                    break;
                }
            }
        }
    }

    if (legal == 0) return is_singular_search ? alpha : (in_check ? -MATE_SCORE + ply : 0);

    if (is_singular_search) return best_score;

    bool replace = (entry.key != p.key) || (entry.depth <= depth) || (entry.age != tt_age);
    if (replace) {
        entry.key = p.key;
        entry.best = best_move;
        entry.score = (int16_t)best_score;
        entry.eval = have_eval ? (int16_t)static_eval : EVAL_NONE;
        entry.depth = (uint8_t)depth;
        entry.age = tt_age;
        if (best_score <= orig_alpha) entry.flag = TT_UPPER;
        else if (best_score >= beta) entry.flag = TT_LOWER;
        else entry.flag = TT_EXACT;
    }
    return best_score;
}

SearchResult Searcher::search(Position& p, const SearchLimits& lim) {
    nodes = 0; stopped = false; stop_flag = false;
    start_time = std::chrono::steady_clock::now();
    time_budget_ms = lim.infinite ? 0 : lim.max_time_ms;
    root_history_size = (int)p.history.size();
    for (int i = 0; i < 128; ++i) killers[i][0] = killers[i][1] = Move{};
    for (int i = 0; i < 256; ++i) prev_move_stack[i] = Move{};
    for (int pc = 0; pc < 16; ++pc) for (int s = 0; s < 64; ++s) history_h[pc][s] /= 2;
    tt_age++;

    SearchResult result;
    MoveList root;
    generate_legal(p, root);
    if (root.empty()) return result;
    result.best = root[0];

    int prev_score = 0;
    Move prev_best;
    int stable_iter = 0;
    for (int depth = 1; depth <= lim.max_depth; ++depth) {
        int alpha, beta, score;
        if (depth < 5) {
            alpha = -INF_SCORE; beta = INF_SCORE;
            score = negamax(p, depth, 0, alpha, beta);
        } else {
            int delta = 25;
            alpha = prev_score - delta;
            beta = prev_score + delta;
            while (true) {
                score = negamax(p, depth, 0, alpha, beta);
                if (stopped) break;
                if (score <= alpha) {
                    delta += delta / 2 + 10;
                    alpha = score - delta;
                    if (delta > 800) alpha = -INF_SCORE;
                } else if (score >= beta) {
                    delta += delta / 2 + 10;
                    beta = score + delta;
                    if (delta > 800) beta = INF_SCORE;
                } else break;
            }
        }
        if (stopped) break;
        prev_score = score;
        result.score = score;
        result.depth = depth;
        result.nodes = nodes;
        uint64_t idx = p.key & tt_mask;
        if (tt[idx].key == p.key) result.best = tt[idx].best;

        if (result.best == prev_best) stable_iter++;
        else { stable_iter = 0; prev_best = result.best; }

        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start_time).count();

        std::cout << "info depth " << depth
                  << " score cp " << score
                  << " nodes " << nodes
                  << " time " << elapsed;
        if (elapsed > 0)
            std::cout << " nps " << (nodes * 1000 / elapsed);
        std::cout << " pv " << move_to_uci(result.best) << std::endl;

        if (score > MATE_SCORE - 100 || score < -MATE_SCORE + 100) break;
        if (!lim.infinite && time_budget_ms > 0) {
            int factor = stable_iter >= 3 ? 1 : 2;
            if (elapsed * factor > time_budget_ms) break;
        }
    }
    return result;
}

} // namespace chess

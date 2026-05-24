#include "search.h"
#include "eval.h"
#include <algorithm>
#include <cstring>
#include <iostream>

namespace chess {

constexpr int INF_SCORE = 30000;
constexpr int MATE_SCORE = 29000;

Searcher::Searcher() : tt(TT_SIZE) {
    std::memset(killers, 0, sizeof(killers));
    std::memset(history_h, 0, sizeof(history_h));
    std::memset(counter_moves, 0, sizeof(counter_moves));
    std::memset(prev_move_stack, 0, sizeof(prev_move_stack));
}

bool Searcher::time_up() {
    if (stop_flag.load()) return true;
    if (time_budget_ms <= 0) return false;
    if ((nodes & 2047) != 0) return false;
    auto now = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - start_time).count();
    return elapsed >= time_budget_ms;
}

// Поиск наименее ценного атакующего на клетку to со стороны side,
// при текущем occupancy. Возвращает тип фигуры или PT_NONE.
static int find_least_attacker(const Board& b, uint64_t occ, int to,
                               Color side, int& from_sq) {
    int tr = to >> 3, tf = to & 7;
    // Пешка
    int pdir = (side == WHITE) ? -1 : 1;
    int pr = tr + pdir;
    if (pr >= 0 && pr < 8) {
        for (int df : {-1, 1}) {
            int pf = tf + df;
            if (pf < 0 || pf > 7) continue;
            int sq = pr * 8 + pf;
            if (!(occ & (1ULL << sq))) continue;
            int p = b.squares[sq];
            if (p && color_of(p) == side && type_of(p) == PT_PAWN) {
                from_sq = sq; return PT_PAWN;
            }
        }
    }
    // Конь
    static const int KDR[8] = {2,1,-1,-2,-2,-1,1,2};
    static const int KDF[8] = {1,2,2,1,-1,-2,-2,-1};
    for (int i = 0; i < 8; ++i) {
        int r = tr + KDR[i], f = tf + KDF[i];
        if (r < 0 || r > 7 || f < 0 || f > 7) continue;
        int sq = r * 8 + f;
        if (!(occ & (1ULL << sq))) continue;
        int p = b.squares[sq];
        if (p && color_of(p) == side && type_of(p) == PT_KNIGHT) {
            from_sq = sq; return PT_KNIGHT;
        }
    }
    // Слайдеры — найдём ближайших по каждому направлению.
    static const int BDR[4] = {-1,-1,1,1};
    static const int BDF[4] = {-1,1,-1,1};
    int bishop_sq = -1, queen_diag_sq = -1;
    for (int d = 0; d < 4; ++d) {
        int r = tr + BDR[d], f = tf + BDF[d];
        while (r >= 0 && r < 8 && f >= 0 && f < 8) {
            int sq = r * 8 + f;
            if (occ & (1ULL << sq)) {
                int p = b.squares[sq];
                if (p && color_of(p) == side) {
                    if (type_of(p) == PT_BISHOP) { if (bishop_sq < 0) bishop_sq = sq; }
                    else if (type_of(p) == PT_QUEEN) { if (queen_diag_sq < 0) queen_diag_sq = sq; }
                }
                break;
            }
            r += BDR[d]; f += BDF[d];
        }
    }
    if (bishop_sq >= 0) { from_sq = bishop_sq; return PT_BISHOP; }

    static const int RDR[4] = {-1,1,0,0};
    static const int RDF[4] = {0,0,-1,1};
    int rook_sq = -1, queen_orth_sq = -1;
    for (int d = 0; d < 4; ++d) {
        int r = tr + RDR[d], f = tf + RDF[d];
        while (r >= 0 && r < 8 && f >= 0 && f < 8) {
            int sq = r * 8 + f;
            if (occ & (1ULL << sq)) {
                int p = b.squares[sq];
                if (p && color_of(p) == side) {
                    if (type_of(p) == PT_ROOK) { if (rook_sq < 0) rook_sq = sq; }
                    else if (type_of(p) == PT_QUEEN) { if (queen_orth_sq < 0) queen_orth_sq = sq; }
                }
                break;
            }
            r += RDR[d]; f += RDF[d];
        }
    }
    if (rook_sq >= 0) { from_sq = rook_sq; return PT_ROOK; }
    if (queen_diag_sq >= 0) { from_sq = queen_diag_sq; return PT_QUEEN; }
    if (queen_orth_sq >= 0) { from_sq = queen_orth_sq; return PT_QUEEN; }

    // Король
    for (int dr = -1; dr <= 1; ++dr)
        for (int df = -1; df <= 1; ++df) {
            if (!dr && !df) continue;
            int r = tr + dr, f = tf + df;
            if (r < 0 || r > 7 || f < 0 || f > 7) continue;
            int sq = r * 8 + f;
            if (!(occ & (1ULL << sq))) continue;
            int p = b.squares[sq];
            if (p && color_of(p) == side && type_of(p) == PT_KING) {
                from_sq = sq; return PT_KING;
            }
        }
    return PT_NONE;
}

int Searcher::see(const Board& b, const Move& m) {
    int from = m.from, to = m.to;
    int attacker = type_of(b.squares[from]);
    int victim;
    if (m.flag == MF_EP) victim = PT_PAWN;
    else victim = type_of(b.squares[to]);
    if (!victim && !m.is_promo()) return 0;

    int gain[32];
    int d = 0;
    gain[0] = PIECE_VALUE[victim];

    // Промо приносит дополнительный материал.
    if (m.is_promo()) {
        gain[0] += PIECE_VALUE[m.promo_type()] - PIECE_VALUE[PT_PAWN];
        attacker = m.promo_type();
    }

    uint64_t occ = 0;
    for (int s = 0; s < 64; ++s) if (b.squares[s]) occ |= 1ULL << s;
    occ ^= 1ULL << from;
    if (m.flag == MF_EP) {
        int cap_sq = (b.stm == WHITE) ? to - 8 : to + 8;
        occ ^= 1ULL << cap_sq;
    }

    Color side = (Color)(b.stm ^ 1);
    int curr_piece = attacker;

    while (true) {
        d++;
        gain[d] = PIECE_VALUE[curr_piece] - gain[d - 1];
        if (std::max(-gain[d - 1], gain[d]) < 0) break;
        int from_sq;
        int pt = find_least_attacker(b, occ, to, side, from_sq);
        if (pt == PT_NONE) break;
        occ ^= 1ULL << from_sq;
        curr_piece = pt;
        side = (Color)(side ^ 1);
    }
    while (--d) gain[d - 1] = -std::max(-gain[d - 1], gain[d]);
    return gain[0];
}

void Searcher::score_moves(Board& b, MoveList& moves, const Move& tt_move, int ply, const Move& counter) {
    for (auto& m : moves) {
        if (m == tt_move) { m.score = 60000; continue; }
        if (m.is_capture()) {
            int victim;
            int attacker = type_of(b.squares[m.from]);
            if (m.flag == MF_EP) victim = PT_PAWN;
            else victim = type_of(b.squares[m.to]);
            int mvv_lva = PIECE_VALUE[victim] * 10 - attacker;
            // SEE для разделения хороших/плохих взятий.
            int s = see(b, m);
            if (s >= 0) m.score = 50000 + mvv_lva;
            else m.score = 10000 + mvv_lva; // плохие взятия — после quiet
        } else if (m.is_promo()) {
            m.score = 45000 + PIECE_VALUE[m.promo_type()];
        } else if (killers[ply][0] == m) {
            m.score = 40000;
        } else if (killers[ply][1] == m) {
            m.score = 39000;
        } else if (counter.from || counter.to || counter.flag) {
            // counter — это уже Move, сравним полностью
            if (m == counter) m.score = 38000;
            else {
                int piece = b.squares[m.from];
                m.score = std::min(37000, history_h[piece][m.to]);
            }
        } else {
            int piece = b.squares[m.from];
            m.score = std::min(37000, history_h[piece][m.to]);
        }
    }
}

void Searcher::pick_move(MoveList& moves, int start) {
    int best = start;
    for (int i = start + 1; i < (int)moves.size(); ++i)
        if (moves[i].score > moves[best].score) best = i;
    if (best != start) std::swap(moves[start], moves[best]);
}

int Searcher::quiesce(Board& b, int alpha, int beta, int ply) {
    nodes++;
    if (time_up()) { stopped = true; return 0; }

    int stand = evaluate(b);
    if (stand >= beta) return beta;
    // Delta pruning: если даже взяв ферзя не дотянемся до alpha — отсекаем.
    if (stand + PIECE_VALUE[PT_QUEEN] + 200 < alpha) return alpha;
    if (alpha < stand) alpha = stand;

    MoveList moves;
    moves.reserve(32);
    generate_moves(b, moves, true);
    Move dummy, no_counter;
    score_moves(b, moves, dummy, ply, no_counter);

    for (int i = 0; i < (int)moves.size(); ++i) {
        pick_move(moves, i);
        Move m = moves[i];

        // Skip взятий с отрицательным SEE.
        if (m.is_capture() && !m.is_promo()) {
            if (see(b, m) < 0) continue;
            // Delta pruning per move: stand + victim + margin < alpha
            int victim_val = PIECE_VALUE[(m.flag == MF_EP) ? PT_PAWN : type_of(b.squares[m.to])];
            if (stand + victim_val + 200 < alpha) continue;
        }

        if (!is_legal(b, m)) continue;

        b.make_move(m);
        int score = -quiesce(b, -beta, -alpha, ply + 1);
        b.unmake_move();
        if (stopped) return 0;

        if (score >= beta) return beta;
        if (score > alpha) alpha = score;
    }
    return alpha;
}

int Searcher::negamax(Board& b, int depth, int ply, int alpha, int beta) {
    nodes++;
    if (time_up()) { stopped = true; return 0; }

    if (ply > 0) {
        if (b.halfmove >= 100) return 0;
        int reps = 0;
        for (int i = (int)b.history.size() - 2; i >= 0 && i >= (int)b.history.size() - b.halfmove; i -= 2) {
            if (b.history[i].key == b.key && ++reps >= 1) return 0;
        }
    }

    if (depth <= 0) return quiesce(b, alpha, beta, ply);

    uint64_t idx = b.key & (TT_SIZE - 1);
    TTEntry& entry = tt[idx];
    Move tt_move;
    int16_t tt_eval = EVAL_NONE;
    if (entry.key == b.key) {
        tt_move = entry.best;
        tt_eval = entry.eval;
        if (entry.depth >= depth && ply > 0) {
            int s = entry.score;
            if (entry.flag == TT_EXACT) return s;
            if (entry.flag == TT_LOWER && s >= beta) return s;
            if (entry.flag == TT_UPPER && s <= alpha) return s;
        }
    }

    bool in_check = b.in_check();
    if (in_check) depth++;

    bool pv_node = (beta - alpha) > 1;

    // Статическая оценка (используем кэш из TT если есть).
    int static_eval = 0;
    bool have_eval = false;
    if (!in_check) {
        if (tt_eval != EVAL_NONE) { static_eval = tt_eval; have_eval = true; }
        else { static_eval = evaluate(b); have_eval = true; }
    }

    // Reverse futility pruning.
    if (!pv_node && !in_check && ply > 0 && depth <= 6) {
        int margin = 85 * depth;
        if (static_eval - margin >= beta) return static_eval - margin;
    }

    // Null-move pruning.
    if (!pv_node && !in_check && depth >= 3 && ply > 0
        && b.has_non_pawn_material(b.stm) && static_eval >= beta) {
        int R = 3 + depth / 4;
        b.make_null_move();
        prev_move_stack[ply] = Move{};
        int null_score = -negamax(b, depth - 1 - R, ply + 1, -beta, -beta + 1);
        b.unmake_null_move();
        if (stopped) return 0;
        if (null_score >= beta) {
            if (null_score >= MATE_SCORE - 100) null_score = beta;
            return null_score;
        }
    }

    // Получаем counter-move.
    Move counter;
    if (ply > 0) {
        const Move& prev = prev_move_stack[ply - 1];
        if (prev.from || prev.to || prev.flag)
            counter = counter_moves[prev.from][prev.to];
    }

    MoveList moves;
    moves.reserve(64);
    generate_moves(b, moves, false);
    score_moves(b, moves, tt_move, ply, counter);

    int orig_alpha = alpha;
    int best_score = -INF_SCORE;
    Move best_move;
    int legal = 0;
    int quiet_count = 0;

    for (int i = 0; i < (int)moves.size(); ++i) {
        pick_move(moves, i);
        Move m = moves[i];
        bool is_quiet = !m.is_capture() && !m.is_promo();

        // Late Move Pruning: на малых глубинах после N тихих ходов отсекаем.
        // Менее агрессивно — только при depth <= 3.
        if (!pv_node && !in_check && depth <= 3 && legal >= 1 && is_quiet) {
            int lmp_limit = 5 + depth * depth * 2;
            if (quiet_count >= lmp_limit) continue;
        }

        // Futility pruning при низкой глубине — тихие ходы со статикой ниже alpha-margin.
        if (!pv_node && !in_check && depth <= 3 && legal >= 1 && is_quiet) {
            int margin[4] = { 0, 150, 300, 500 };
            if (static_eval + margin[depth] <= alpha) continue;
        }

        if (!is_legal(b, m)) continue;
        legal++;
        if (is_quiet) quiet_count++;

        prev_move_stack[ply] = m;
        b.make_move(m);
        int score;
        bool gives_check = b.in_check();

        // LMR
        bool can_reduce = (legal >= 4) && (depth >= 3) && !in_check && !gives_check
                          && is_quiet;
        if (can_reduce) {
            int R = 1 + (legal >= 8 ? 1 : 0);
            if (R >= depth) R = depth - 1;
            score = -negamax(b, depth - 1 - R, ply + 1, -alpha - 1, -alpha);
            if (score > alpha) {
                score = -negamax(b, depth - 1, ply + 1, -beta, -alpha);
            }
        } else if (legal == 1) {
            score = -negamax(b, depth - 1, ply + 1, -beta, -alpha);
        } else {
            score = -negamax(b, depth - 1, ply + 1, -alpha - 1, -alpha);
            if (score > alpha && score < beta)
                score = -negamax(b, depth - 1, ply + 1, -beta, -alpha);
        }
        b.unmake_move();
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
                        int piece = b.squares[m.from];
                        history_h[piece][m.to] += depth * depth;
                        // Counter-move
                        if (ply > 0) {
                            const Move& prev = prev_move_stack[ply - 1];
                            if (prev.from || prev.to || prev.flag)
                                counter_moves[prev.from][prev.to] = m;
                        }
                    }
                    break;
                }
            }
        }
    }

    if (legal == 0) {
        return in_check ? -MATE_SCORE + ply : 0;
    }

    // TT store (depth-preferred + age).
    bool replace = (entry.key != b.key) || (entry.depth <= depth) || (entry.age != tt_age);
    if (replace) {
        entry.key = b.key;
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

SearchResult Searcher::search(Board& b, const SearchLimits& lim) {
    nodes = 0; stopped = false; stop_flag = false;
    start_time = std::chrono::steady_clock::now();
    time_budget_ms = lim.infinite ? 0 : lim.max_time_ms;
    std::memset(killers, 0, sizeof(killers));
    std::memset(prev_move_stack, 0, sizeof(prev_move_stack));
    for (int p = 0; p < 16; ++p) for (int s = 0; s < 64; ++s) history_h[p][s] /= 2;
    tt_age++;

    SearchResult result;
    MoveList root;
    generate_legal(b, root);
    if (root.empty()) return result;
    result.best = root[0];

    int prev_score = 0;
    Move prev_best;
    int stable_iterations = 0;
    for (int depth = 1; depth <= lim.max_depth; ++depth) {
        int alpha, beta, score;
        if (depth < 5) {
            alpha = -INF_SCORE; beta = INF_SCORE;
            score = negamax(b, depth, 0, alpha, beta);
        } else {
            int delta = 25;
            alpha = prev_score - delta;
            beta = prev_score + delta;
            while (true) {
                score = negamax(b, depth, 0, alpha, beta);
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
        uint64_t idx = b.key & (TT_SIZE - 1);
        if (tt[idx].key == b.key) result.best = tt[idx].best;

        // Стабильность лучшего хода — для управления временем.
        if (result.best == prev_best) stable_iterations++;
        else { stable_iterations = 0; prev_best = result.best; }

        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start_time).count();

        std::cout << "info depth " << depth
                  << " score cp " << score
                  << " nodes " << nodes
                  << " time " << elapsed
                  << " pv " << move_to_uci(result.best) << std::endl;

        if (score > MATE_SCORE - 100 || score < -MATE_SCORE + 100) break;

        if (!lim.infinite && time_budget_ms > 0) {
            // Если ход стабилен — досрочно завершаем.
            int factor = stable_iterations >= 3 ? 1 : 2;
            if (elapsed * factor > time_budget_ms) break;
        }
    }
    return result;
}

} // namespace chess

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

static void td_init_tables(ThreadData& td) {
    for (int i = 0; i < 128; ++i) { td.killers[i][0] = td.killers[i][1] = Move{}; }
    std::memset(td.history_h, 0, sizeof(td.history_h));
    for (int i = 0; i < 64; ++i) for (int j = 0; j < 64; ++j) td.counter_moves[i][j] = Move{};
    for (int i = 0; i < 256; ++i) td.prev_move_stack[i] = Move{};
    for (int i = 0; i < 256; ++i) td.eval_stack[i] = 0;
    for (int i = 0; i < 256; ++i) td.cont_idx_stack[i] = -1;
}

// Обновление истории (history/continuation) с насыщением: тянет к ±HIST_MAX,
// большие значения растут медленнее (gravity). e — int16-ячейка.
static inline void hist_update(int16_t& e, int bonus) {
    const int HIST_MAX = 16000;
    int v = (int)e + bonus - (int)e * std::abs(bonus) / HIST_MAX;
    if (v > HIST_MAX) v = HIST_MAX; else if (v < -HIST_MAX) v = -HIST_MAX;
    e = (int16_t)v;
}

Searcher::Searcher() : tt(TT_DEFAULT_ENTRIES) {
    td_init_tables(main_td);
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

void Searcher::set_threads(int n) {
    num_threads = (n < 1) ? 1 : n;
}

bool Searcher::time_up(ThreadData& td) {
    if (stop_flag.load(std::memory_order_relaxed)) return true;
    if (time_budget_ms <= 0) return false;
    if ((td.nodes & 2047) != 0) return false;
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

void Searcher::score_moves(ThreadData& td, MoveList& moves, const Move& tt_move, int ply, const Move& counter) {
    Position& p = td.pos;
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
        } else if (td.killers[ply][0] == m) m.score = 400000;
        else if (td.killers[ply][1] == m) m.score = 390000;
        else if (!counter.is_null() && m == counter) m.score = 380000;
        else {
            Piece pc = p.board[m.from()];
            int h = td.history_h[pc][m.to()];
            int prev1 = (ply >= 1) ? td.cont_idx_stack[ply - 1] : -1;
            if (prev1 >= 0)
                h += cont_pool[td.id]->v[prev1][(int)pc * 64 + m.to()];
            m.score = std::min(370000, h);
        }
    }
}

void Searcher::pick_move(MoveList& moves, int start) {
    int best = start;
    for (int i = start + 1; i < (int)moves.size(); ++i)
        if (moves[i].score > moves[best].score) best = i;
    if (best != start) std::swap(moves[start], moves[best]);
}

int Searcher::quiesce(ThreadData& td, int alpha, int beta, int ply) {
    Position& p = td.pos;
    td.nodes++;
    if (time_up(td)) { td.stopped = true; return 0; }

    int stand = evaluate(p);
    if (stand >= beta) return beta;
    if (stand + PIECE_VALUE[QUEEN] + 200 < alpha) return alpha;
    if (alpha < stand) alpha = stand;

    MoveList moves;
    moves.reserve(32);
    generate_pseudo(p, moves, true);
    Move dummy, no_counter;
    score_moves(td, moves, dummy, ply, no_counter);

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
        int score = -quiesce(td, -beta, -alpha, ply + 1);
        p.unmake_move();
        if (td.stopped) return 0;
        if (score >= beta) return beta;
        if (score > alpha) alpha = score;
    }
    return alpha;
}

int Searcher::negamax(ThreadData& td, int depth, int ply, int alpha, int beta, Move excluded) {
    Position& p = td.pos;
    td.nodes++;
    if (time_up(td)) { td.stopped = true; return 0; }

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
                if (i >= td.root_history_size) return 0;  // повтор внутри поиска
                if (reps >= 2) return 0;                   // строгая 3-fold из game history
            }
        }
    }

    if (depth <= 0) return quiesce(td, alpha, beta, ply);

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
    td.eval_stack[ply] = have_eval ? static_eval : (int)EVAL_NONE;
    // improving: статическая оценка выросла относительно позиции 2 полухода назад
    // → ситуация улучшается, можно агрессивнее отсекать (меньше маржи / больше LMR).
    bool improving = (!in_check && ply >= 2 && td.eval_stack[ply - 2] != (int)EVAL_NONE
                      && static_eval > td.eval_stack[ply - 2]);

    // Reverse futility pruning (маржа меньше когда improving)
    if (!pv_node && !in_check && ply > 0 && depth <= 6) {
        int margin = (improving ? 70 : 90) * depth;
        if (static_eval - margin >= beta) return static_eval - margin;
    }

    // Null-move pruning (R зависит от глубины и от того насколько мы выше beta)
    if (!pv_node && !in_check && depth >= 3 && ply > 0
        && p.has_non_pawn_material(p.stm) && static_eval >= beta) {
        int R = 3 + depth / 3 + std::min((static_eval - beta) / 200, 3);
        p.make_null_move();
        td.prev_move_stack[ply] = Move{};
        td.cont_idx_stack[ply] = -1;        // у null-хода нет piece-to контекста
        int null_score = -negamax(td, depth - 1 - R, ply + 1, -beta, -beta + 1);
        p.unmake_null_move();
        if (td.stopped) return 0;
        if (null_score >= beta) {
            if (null_score >= MATE_SCORE - 100) null_score = beta;
            return null_score;
        }
    }

    // IID: на PV-узле глубины ≥6 без TT-хода делаем mini-поиск чтобы заполнить TT.
    if (pv_node && tt_move.is_null() && depth >= 6) {
        negamax(td, depth - 2, ply, alpha, beta);
        if (td.stopped) return 0;
        if (entry.key == p.key) tt_move = entry.best;
    }

    Move counter;
    if (ply > 0) {
        const Move& prev = td.prev_move_stack[ply - 1];
        if (!prev.is_null()) counter = td.counter_moves[prev.from()][prev.to()];
    }

    MoveList moves;
    moves.reserve(64);
    generate_pseudo(p, moves, false);
    score_moves(td, moves, tt_move, ply, counter);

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
            int sScore = negamax(td, sDepth, ply, sBeta - 1, sBeta, m);
            if (td.stopped) return 0;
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

        // История хода (для history-informed LMR) — берём ДО make_move.
        int move_hist = 0;
        if (is_quiet) { Piece mpc = p.board[m.from()]; move_hist = td.history_h[mpc][m.to()]; }

        td.prev_move_stack[ply] = m;
        td.cont_idx_stack[ply] = (int)p.board[m.from()] * 64 + m.to();  // ДО make_move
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
            if (!improving) R += 1;                     // не улучшаемся → режем сильнее
            R -= std::clamp(move_hist / 6000, -2, 2);   // хорошая история → режем меньше
            if (R < 1) R = 1;
            if (R >= new_depth) R = new_depth - 1;
            score = -negamax(td, new_depth - R, ply + 1, -alpha - 1, -alpha);
            if (score > alpha)
                score = -negamax(td, new_depth, ply + 1, -beta, -alpha);
        } else if (legal == 1) {
            score = -negamax(td, new_depth, ply + 1, -beta, -alpha);
        } else {
            score = -negamax(td, new_depth, ply + 1, -alpha - 1, -alpha);
            if (score > alpha && score < beta)
                score = -negamax(td, new_depth, ply + 1, -beta, -alpha);
        }
        p.unmake_move();
        if (td.stopped) return 0;

        if (score > best_score) {
            best_score = score;
            best_move = m;
            if (score > alpha) {
                alpha = score;
                if (alpha >= beta) {
                    if (is_quiet) {
                        if (!(td.killers[ply][0] == m)) {
                            td.killers[ply][1] = td.killers[ply][0];
                            td.killers[ply][0] = m;
                        }
                        // Bonus главному ходу.
                        const int HIST_MAX = 16000;
                        int bonus = depth * depth;
                        Piece pc = p.board[m.from()];
                        int& h = td.history_h[pc][m.to()];
                        h += bonus - h * std::abs(bonus) / HIST_MAX;
                        // Continuation history (1-ply): тот же бонус в контексте предыдущего хода.
                        int prev1 = (ply >= 1) ? td.cont_idx_stack[ply - 1] : -1;
                        ContHist* ch = cont_pool[td.id].get();
                        if (prev1 >= 0)
                            hist_update(ch->v[prev1][(int)pc * 64 + m.to()], bonus);
                        // Malus тем тихим ходам, которые мы пробовали, но не дали отсечения.
                        for (int j = 0; j < tried_quiet_n - 1; ++j) {
                            const Move& qm = tried_quiets[j];
                            Piece qp = p.board[qm.from()];
                            int& qh = td.history_h[qp][qm.to()];
                            qh += -bonus - qh * std::abs(bonus) / HIST_MAX;
                            if (prev1 >= 0)
                                hist_update(ch->v[prev1][(int)qp * 64 + qm.to()], -bonus);
                        }
                        if (ply > 0) {
                            const Move& prev = td.prev_move_stack[ply - 1];
                            if (!prev.is_null())
                                td.counter_moves[prev.from()][prev.to()] = m;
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

// Итеративное углубление одного потока. is_main управляет временем и печатает
// info; хелперы молча углубляются (делят TT) пока главный не выставит stop_flag.
void Searcher::iterative_deepening(ThreadData& td, bool is_main) {
    int prev_score = 0;
    Move prev_best;
    int stable_iter = 0;

    for (int depth = 1; depth <= limits.max_depth; ++depth) {
        int alpha, beta, score;
        if (depth < 5) {
            alpha = -INF_SCORE; beta = INF_SCORE;
            score = negamax(td, depth, 0, alpha, beta);
        } else {
            int delta = 25;
            alpha = prev_score - delta;
            beta = prev_score + delta;
            while (true) {
                score = negamax(td, depth, 0, alpha, beta);
                if (td.stopped) break;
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
        if (td.stopped) break;
        int score_drop = (depth > 1) ? (prev_score - score) : 0;  // >0 = стало хуже
        prev_score = score;
        td.best_score = score;
        td.completed_depth = depth;
        uint64_t idx = td.pos.key & tt_mask;
        if (tt[idx].key == td.pos.key) td.best_move = tt[idx].best;

        if (td.best_move == prev_best) stable_iter++;
        else { stable_iter = 0; prev_best = td.best_move; }

        if (is_main) {
            auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - start_time).count();
            // Агрегатные узлы по всем потокам (гоночное чтение — только для вывода).
            int64_t agg = td.nodes;
            if (helpers_ptr) for (auto& h : *helpers_ptr) agg += h.nodes;
            std::cout << "info depth " << depth
                      << " score cp " << score
                      << " nodes " << agg
                      << " time " << elapsed;
            if (elapsed > 0)
                std::cout << " nps " << (agg * 1000 / elapsed);
            std::cout << " pv " << move_to_uci(td.best_move) << std::endl;

            if (score > MATE_SCORE - 100 || score < -MATE_SCORE + 100) break;
            // Мягкий лимит, масштабируемый нестабильностью: ход только что
            // сменился → думаем дольше (позиция критична); долго стабилен →
            // экономим; оценка просела → ищем спасение. Жёсткий предел всё
            // равно прерывает мид-итерацию через time_up().
            if (!limits.infinite && limits.soft_time_ms > 0) {
                double f = 1.0;
                if (depth >= 5 && stable_iter == 0) f *= 1.6;
                else if (stable_iter >= 4) f *= 0.6;
                if (score_drop >= 30) f *= 1.3;
                int64_t eff = (int64_t)(limits.soft_time_ms * f);
                if (time_budget_ms > 0 && eff > time_budget_ms) eff = time_budget_ms;
                if (elapsed >= eff) break;
            }
        } else {
            if (score > MATE_SCORE - 100 || score < -MATE_SCORE + 100) break;
        }
    }
}

SearchResult Searcher::search(Position& p, const SearchLimits& lim) {
    stop_flag = false;
    start_time = std::chrono::steady_clock::now();
    time_budget_ms = lim.infinite ? 0 : lim.max_time_ms;
    limits = lim;
    tt_age++;

    SearchResult result;
    MoveList root;
    generate_legal(p, root);
    if (root.empty()) return result;
    result.best = root[0];

    // Главный поток: та же преамбула, что у старого одно-поточного Searcher —
    // killers/prev чистим, history делим на 2 (старение), counter_moves несём
    // дальше. Это сохраняет детерминизм bench при num_threads==1.
    main_td.nodes = 0;
    main_td.stopped = false;
    main_td.id = 0;
    main_td.pos = p;
    main_td.root_history_size = (int)p.history.size();
    main_td.best_move = root[0];
    main_td.best_score = 0;
    main_td.completed_depth = 0;
    for (int i = 0; i < 128; ++i) main_td.killers[i][0] = main_td.killers[i][1] = Move{};
    for (int i = 0; i < 256; ++i) main_td.prev_move_stack[i] = Move{};
    for (int pc = 0; pc < 16; ++pc) for (int s = 0; s < 64; ++s) main_td.history_h[pc][s] /= 2;

    int N = (num_threads < 1) ? 1 : num_threads;
    // Пул continuation history: по одному на поток (индекс td.id). Аллоцируем
    // лениво и НЕ пересоздаём — персистит между ходами (как history_h).
    while ((int)cont_pool.size() < N) cont_pool.push_back(std::make_unique<ContHist>());

    // Хелперы — копии главного (та же позиция/history/counter на старте), но со
    // своим id и своим счётчиком узлов. Их изменения в обратку не пишутся.
    std::vector<ThreadData> helpers;
    helpers.reserve(N - 1);
    for (int i = 1; i < N; ++i) {
        helpers.push_back(main_td);
        helpers.back().id = i;
        helpers.back().nodes = 0;
    }

    helpers_ptr = &helpers;               // для агрегатного счётчика узлов

    std::vector<std::thread> pool;
    pool.reserve(N - 1);
    for (int i = 0; i < N - 1; ++i)
        pool.emplace_back([this, &helpers, i]{ iterative_deepening(helpers[i], false); });

    iterative_deepening(main_td, true);   // главный: время + печать
    stop_flag = true;                     // сигнал хелперам завершиться
    for (auto& t : pool) t.join();
    helpers_ptr = nullptr;

    int64_t total = main_td.nodes;
    for (auto& h : helpers) total += h.nodes;

    result.best = main_td.best_move;
    result.score = main_td.best_score;
    result.depth = main_td.completed_depth;
    result.nodes = total;
    return result;
}

} // namespace chess

#pragma once
#include "board.h"
#include "movegen.h"
#include <atomic>
#include <chrono>

namespace chess {

struct SearchLimits {
    int max_depth = 64;
    int64_t max_time_ms = 2000;
    bool infinite = false;
};

struct SearchResult {
    Move best;
    int score = 0;
    int depth = 0;
    int64_t nodes = 0;
};

class Searcher {
public:
    Searcher();
    SearchResult search(Board& b, const SearchLimits& lim);
    std::atomic<bool> stop_flag{false};

private:
    int64_t nodes = 0;
    std::chrono::steady_clock::time_point start_time;
    int64_t time_budget_ms = 0;
    bool stopped = false;

    static constexpr int TT_SIZE = 1 << 20; // ~1M entries
    static constexpr int16_t EVAL_NONE = -32000;
    enum TTFlag : uint8_t { TT_NONE = 0, TT_EXACT = 1, TT_LOWER = 2, TT_UPPER = 3 };
    struct TTEntry {
        uint64_t key = 0;
        Move best;
        int16_t score = 0;
        int16_t eval = EVAL_NONE;
        uint8_t depth = 0;
        uint8_t flag = TT_NONE;
        uint8_t age = 0;
    };
    std::vector<TTEntry> tt;
    uint8_t tt_age = 0;

    Move killers[64][2];
    int history_h[16][64];
    Move counter_moves[64][64]; // [prev.from][prev.to] -> counter
    Move prev_move_stack[128];

    bool time_up();
    int negamax(Board& b, int depth, int ply, int alpha, int beta);
    int quiesce(Board& b, int alpha, int beta, int ply);
    void score_moves(Board& b, MoveList& moves, const Move& tt_move, int ply, const Move& counter);
    void pick_move(MoveList& moves, int start);
    int see(const Board& b, const Move& m);
};

} // namespace chess

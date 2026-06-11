// Phase 3 verification: drift test для инкрементального HalfKP-аккумулятора.
//
// Сценарий: проигрываем последовательность случайных лeгальных ходов
// из стартовой позиции. После каждого хода:
//   1) Берём halfkp_acc после инкрементального апдейта (это то что в Position).
//   2) Считаем fresh_acc = halfkp_refresh(pos) — независимый пересчёт.
//   3) Они должны совпасть BIT-EXACT. Любое расхождение → баг в make_move
//      или unmake_move incremental-логике.
//
// Также проверяется unmake_move: после серии make_move делаем обратные
// unmake_move и сверяем acc на каждом шаге.

#include "position.h"
#include "movegen.h"
#include "attacks.h"
#include "nnue_halfkp.h"
#include <iostream>
#include <random>
#include <cstring>

namespace chess {

static bool acc_equal(const HalfKPAcc& a, const HalfKPAcc& b) {
    return std::memcmp(a.w, b.w, sizeof(a.w)) == 0
        && std::memcmp(a.b, b.b, sizeof(a.b)) == 0;
}

static void print_acc_diff(const HalfKPAcc& got, const HalfKPAcc& expected) {
    int diffs_w = 0, diffs_b = 0;
    int first_diff_w = -1, first_diff_b = -1;
    for (int i = 0; i < NNUE_HKP_HIDDEN; ++i) {
        if (got.w[i] != expected.w[i]) {
            if (first_diff_w < 0) first_diff_w = i;
            diffs_w++;
        }
        if (got.b[i] != expected.b[i]) {
            if (first_diff_b < 0) first_diff_b = i;
            diffs_b++;
        }
    }
    std::cerr << "  White diff: " << diffs_w << " indices; first @" << first_diff_w;
    if (first_diff_w >= 0)
        std::cerr << " got=" << got.w[first_diff_w] << " exp=" << expected.w[first_diff_w];
    std::cerr << "\n";
    std::cerr << "  Black diff: " << diffs_b << " indices; first @" << first_diff_b;
    if (first_diff_b >= 0)
        std::cerr << " got=" << got.b[first_diff_b] << " exp=" << expected.b[first_diff_b];
    std::cerr << "\n";
}

} // namespace chess

int main(int argc, char** argv) {
    chess::init_attacks();
    if (!chess::halfkp_available()) {
        std::cerr << "ERROR: HalfKP веса не подключены.\n";
        return 2;
    }

    int n_moves = (argc > 1) ? std::atoi(argv[1]) : 50;
    unsigned seed = (argc > 2) ? std::atoi(argv[2]) : 42;
    std::mt19937 rng(seed);

    chess::Position pos;
    pos.set_startpos();

    // 1) FORWARD: серия make_move, проверка acc на каждом шаге.
    std::cerr << "=== Forward (" << n_moves << " ходов, seed=" << seed << ") ===\n";
    int fails = 0;
    for (int move_i = 1; move_i <= n_moves; ++move_i) {
        chess::MoveList moves;
        chess::generate_legal(pos, moves);
        if (moves.empty()) {
            std::cerr << "  Ход " << move_i << ": нет легальных ходов (мат/пат) — выходим\n";
            break;
        }
        chess::Move m = moves[std::uniform_int_distribution<size_t>(0, moves.size()-1)(rng)];
        pos.make_move(m);

        // Сверяем acc после инкрементального make_move с fresh refresh.
        chess::HalfKPAcc fresh;
        chess::halfkp_refresh(pos, fresh);
        if (!chess::acc_equal(pos.halfkp_acc, fresh)) {
            std::cerr << "  Ход " << move_i << " (from=" << m.from() << " to=" << m.to()
                      << " flag=" << (int)m.flag() << "): MISMATCH after make_move\n";
            chess::print_acc_diff(pos.halfkp_acc, fresh);
            fails++;
            if (fails >= 3) {
                std::cerr << "  ... прекращаем после 3 ошибок\n";
                break;
            }
        }
    }
    if (fails == 0) {
        std::cerr << "Forward: ВСЕ " << n_moves << " ходов корректны.\n";
    } else {
        std::cerr << "Forward FAILED: " << fails << " ошибок.\n";
        return 1;
    }

    // 2) BACKWARD: серия unmake_move, проверка acc.
    std::cerr << "\n=== Backward (unmake_move) ===\n";
    int n_unmakes = (int)pos.history.size();
    int back_fails = 0;
    for (int i = n_unmakes; i >= 1; --i) {
        pos.unmake_move();
        chess::HalfKPAcc fresh;
        chess::halfkp_refresh(pos, fresh);
        if (!chess::acc_equal(pos.halfkp_acc, fresh)) {
            std::cerr << "  Unmake шаг " << i << ": MISMATCH\n";
            chess::print_acc_diff(pos.halfkp_acc, fresh);
            back_fails++;
            if (back_fails >= 3) break;
        }
    }
    if (back_fails == 0) {
        std::cerr << "Backward: ВСЕ unmake'и корректны.\n";
    } else {
        std::cerr << "Backward FAILED: " << back_fails << " ошибок.\n";
        return 1;
    }

    std::cerr << "\nPhase 3 drift test PASSED.\n";
    return 0;
}

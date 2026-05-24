// Изолированный тул: perft с разбивкой по корневым ходам.
#include "position.h"
#include "movegen.h"
#include "attacks.h"
#include <iostream>

using namespace chess;

int main(int argc, char** argv) {
    init_zobrist();
    init_attacks();
    if (argc < 3) { std::cerr << "usage: perft_divide \"<fen>\" <depth>\n"; return 1; }
    Position p;
    if (!p.set_fen(argv[1])) { std::cerr << "bad fen\n"; return 1; }
    int depth = std::stoi(argv[2]);

    MoveList moves;
    generate_legal(p, moves);
    uint64_t total = 0;
    for (auto& m : moves) {
        p.make_move(m);
        uint64_t n = (depth <= 1) ? 1 : perft(p, depth - 1);
        p.unmake_move();
        total += n;
        std::cout << move_to_uci(m) << ": " << n << "\n";
    }
    std::cout << "Total: " << total << "\n";
    return 0;
}

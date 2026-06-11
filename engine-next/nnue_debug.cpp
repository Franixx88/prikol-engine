// Дебаг: печатает NNUE eval для нескольких позиций.
#include "position.h"
#include "attacks.h"
#include "nnue.h"
#include <iostream>
#include <string>

using namespace chess;

int main() {
    init_zobrist();
    init_attacks();
    std::cout << "nnue_available: " << nnue_available() << "\n";
    std::cout << "NNUE_HIDDEN: " << NNUE_HIDDEN << "\n\n";

    const char* fens[] = {
        "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",  // startpos
        "rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq e3 0 1",  // 1.e4
        "8/8/8/8/8/8/8/4K2k w - - 0 1",  // ничья (король vs король)
        "8/8/8/8/8/3Q4/8/4K2k w - - 0 1",  // KQK выиграно
        "8/8/8/8/8/3q4/8/4K2k w - - 0 1",  // KQK проиграно (нам)
    };
    for (auto fen : fens) {
        Position p;
        p.set_fen(fen);
        int cp_white = nnue_eval(p);
        // Печатнём первые 5 элементов аккумулятора
        std::cout << "FEN: " << fen << "\n";
        std::cout << "  NNUE eval (white pov): " << cp_white << " cp\n";
        std::cout << "  Accumulator[0..4]: ";
        for (int i = 0; i < 5; ++i) std::cout << p.accumulator.v[i] << " ";
        std::cout << "\n\n";
    }
    return 0;
}

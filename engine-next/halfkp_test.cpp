// Standalone-утилита: принимает FEN из stdin (по строке на запрос), печатает
// HalfKP-оценку в cp. Используется для верификации с PyTorch-выходом.
//
// Сборка через отдельную Makefile-цель `halfkp_test`. НЕ интегрировано в
// engine_next_bin — это инструмент верификации Phase 2.
#include "nnue_halfkp.h"
#include "position.h"
#include "attacks.h"
#include <iostream>
#include <string>
#include <iomanip>

int main() {
    chess::init_attacks();
    if (!chess::halfkp_available()) {
        std::cerr << "ERROR: HalfKP weights не подключены (nnue_weights_halfkp.h отсутствует).\n";
        return 2;
    }
    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.empty()) continue;
        chess::Position pos;
        if (!pos.set_fen(line)) {
            std::cout << "ERROR set_fen" << std::endl;
            continue;
        }
        // Печатаем активные фичи (для отладки) и финальную оценку.
        int wf[32], bf[32];
        int nw = 0, nb = 0;
        chess::halfkp_active_features(pos, wf, nw, bf, nb);
        std::cout << "stm=" << (pos.stm == chess::WHITE ? "W" : "B")
                  << " nfeat_w=" << nw << " nfeat_b=" << nb;
        int cp = chess::halfkp_eval(pos);
        std::cout << " cp=" << cp << std::endl;
    }
    return 0;
}

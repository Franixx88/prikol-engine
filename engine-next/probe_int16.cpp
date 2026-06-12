// Проба переполнения для int16-аккумулятора. Читает FEN из stdin (часть до
// первого '|'), делает halfkp_refresh и отслеживает глобальный max |acc|.
// Если max < 32768 с запасом — int16-аккумулятор безопасен и bit-exact.
#include "position.h"
#include "nnue_halfkp.h"
#include <iostream>
#include <string>
#include <cstdlib>

using namespace chess;

int main() {
    init_zobrist();
    init_attacks();
    Position pos;
    HalfKPAcc acc;
    std::string line;
    long n = 0;
    int max_abs = 0;
    std::string max_fen;
    long hist[5] = {0,0,0,0,0}; // <8k, <16k, <24k, <32k, >=32k
    while (std::getline(std::cin, line)) {
        size_t bar = line.find('|');
        std::string fen = (bar == std::string::npos) ? line : line.substr(0, bar);
        // trim trailing space
        while (!fen.empty() && fen.back() == ' ') fen.pop_back();
        if (fen.empty()) continue;
        if (!pos.set_fen(fen)) continue;
        halfkp_refresh(pos, acc);
        int local = 0;
        for (int i = 0; i < NNUE_HKP_HIDDEN; ++i) {
            int aw = std::abs(acc.w[i]);
            int ab = std::abs(acc.b[i]);
            if (aw > local) local = aw;
            if (ab > local) local = ab;
        }
        int bucket = local < 8000 ? 0 : local < 16000 ? 1 : local < 24000 ? 2 : local < 32000 ? 3 : 4;
        hist[bucket]++;
        if (local > max_abs) { max_abs = local; max_fen = fen; }
        if (++n % 1000000 == 0)
            std::cerr << n << " поз, текущий max|acc| = " << max_abs << "\n";
    }
    std::cout << "позиций: " << n << "\n";
    std::cout << "MAX |acc| = " << max_abs << "  (int16 предел 32767)\n";
    std::cout << "распределение: <8k=" << hist[0] << " <16k=" << hist[1]
              << " <24k=" << hist[2] << " <32k=" << hist[3]
              << " >=32k(ПЕРЕПОЛНЕНИЕ)=" << hist[4] << "\n";
    std::cout << "худший FEN: " << max_fen << "\n";
    std::cout << (max_abs < 32767 ? "ВЕРДИКТ: int16 БЕЗОПАСЕН" : "ВЕРДИКТ: ПЕРЕПОЛНЕНИЕ — int16 НЕЛЬЗЯ") << "\n";
    return 0;
}

// Texel-tuning через coordinate descent.
// Использование:  ./tuner dataset.epd
#include "position.h"
#include "movegen.h"
#include "attacks.h"
#include "eval.h"
#include <vector>
#include <fstream>
#include <iostream>
#include <cmath>
#include <chrono>

using namespace chess;

struct DataPoint {
    Position pos;
    float outcome;
};

static double sigmoid(double x, double K) {
    return 1.0 / (1.0 + std::exp(-x / K));
}

static double total_loss(std::vector<DataPoint>& data, double K) {
    double sum = 0.0;
    for (auto& d : data) {
        double e = (double)evaluate(d.pos);
        // evaluate возвращает score с точки зрения side-to-move; приведём к белым.
        if (d.pos.stm == BLACK) e = -e;
        double pred = sigmoid(e, K);
        double diff = d.outcome - pred;
        sum += diff * diff;
    }
    return sum / (double)data.size();
}

static void dump_params() {
    std::cout << "MG_VAL: { ";
    for (int i = 0; i < 7; ++i) std::cout << MG_VAL[i] << (i < 6 ? ", " : " }");
    std::cout << "\nEG_VAL: { ";
    for (int i = 0; i < 7; ++i) std::cout << EG_VAL[i] << (i < 6 ? ", " : " }");
    std::cout << "\nPASSED_MG: { ";
    for (int i = 0; i < 8; ++i) std::cout << PASSED_MG[i] << (i < 7 ? ", " : " }");
    std::cout << "\nPASSED_EG: { ";
    for (int i = 0; i < 8; ++i) std::cout << PASSED_EG[i] << (i < 7 ? ", " : " }");
    std::cout << "\n";
}

int main(int argc, char** argv) {
    if (argc < 2) { std::cerr << "usage: tuner dataset.epd\n"; return 1; }
    init_zobrist();
    init_attacks();

    std::vector<DataPoint> data;
    std::ifstream f(argv[1]);
    if (!f) { std::cerr << "не могу открыть " << argv[1] << "\n"; return 1; }
    std::string line;
    int bad = 0;
    while (std::getline(f, line)) {
        auto bar = line.find('|');
        if (bar == std::string::npos) continue;
        std::string fen = line.substr(0, bar);
        std::string out = line.substr(bar + 1);
        while (!fen.empty() && fen.back() == ' ') fen.pop_back();
        while (!out.empty() && (out.front() == ' ' || out.front() == '\t')) out.erase(0, 1);
        DataPoint dp;
        if (!dp.pos.set_fen(fen)) { bad++; continue; }
        if (out.size() >= 3 && out[0] == '0' && out[1] == '.' && out[2] == '5') dp.outcome = 0.5f;
        else if (out[0] == '1') dp.outcome = 1.0f;
        else if (out[0] == '0') dp.outcome = 0.0f;
        else { bad++; continue; }
        data.push_back(std::move(dp));
    }
    std::cout << "Загружено " << data.size() << " позиций (плохих: " << bad << ")\n";
    if (data.empty()) return 1;

    // Подберём K (масштаб сигмоиды) — крупным шагом.
    double bestK = 150.0, bestL = total_loss(data, bestK);
    for (double k = 50; k <= 500; k += 10) {
        double l = total_loss(data, k);
        if (l < bestL) { bestL = l; bestK = k; }
    }
    // Уточним мелким шагом.
    for (double k = std::max(10.0, bestK - 20); k <= bestK + 20; k += 1) {
        double l = total_loss(data, k);
        if (l < bestL) { bestL = l; bestK = k; }
    }
    double K = bestK;
    std::cout << "Optimal K = " << K << "  начальный loss = " << bestL << "\n";

    // Список тюнабельных параметров. Каждый указатель — на int.
    struct Param { int* ptr; const char* name; };
    std::vector<Param> params;
    // Material values (skip empty[0] and king[6]).
    for (int i = 1; i <= 5; ++i) params.push_back({ &MG_VAL[i], "MG_VAL" });
    for (int i = 1; i <= 5; ++i) params.push_back({ &EG_VAL[i], "EG_VAL" });
    for (int i = 1; i <= 6; ++i) params.push_back({ &PASSED_MG[i], "PASSED_MG" });
    for (int i = 1; i <= 6; ++i) params.push_back({ &PASSED_EG[i], "PASSED_EG" });

    std::cout << "Тюним " << params.size() << " параметров.\n";

    double cur_loss = bestL;
    auto t0 = std::chrono::steady_clock::now();

    for (int iter = 1; iter <= 8; ++iter) {
        bool improved = false;
        for (size_t i = 0; i < params.size(); ++i) {
            int orig = *params[i].ptr;

            // Пробуем +1
            *params[i].ptr = orig + 1;
            double l_plus = total_loss(data, K);
            *params[i].ptr = orig - 1;
            double l_minus = total_loss(data, K);
            *params[i].ptr = orig;

            int direction = 0;
            if (l_plus < cur_loss - 1e-12 && l_plus <= l_minus) direction = +1;
            else if (l_minus < cur_loss - 1e-12) direction = -1;
            if (direction == 0) continue;

            // Идём в этом направлении пока loss падает (макс шаг 60).
            int step = 1;
            double last_l = (direction == 1) ? l_plus : l_minus;
            while (step < 60) {
                *params[i].ptr = orig + direction * (step + 1);
                double l = total_loss(data, K);
                if (l < last_l - 1e-12) { last_l = l; step++; }
                else break;
            }
            *params[i].ptr = orig + direction * step;
            if (last_l < cur_loss) {
                cur_loss = last_l;
                improved = true;
            }
        }
        auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::steady_clock::now() - t0).count();
        std::cout << "Iter " << iter << "  loss=" << cur_loss << "  elapsed=" << elapsed << "s\n";
        if (!improved) { std::cout << "Сошлось.\n"; break; }
    }

    std::cout << "\n=== Финальные параметры ===\n";
    dump_params();
    std::cout << "\nЗамени соответствующие массивы в engine/eval.cpp и пересобери.\n";
    return 0;
}

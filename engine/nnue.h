#pragma once
#include "types.h"
#include <cstdint>

// nnue_weights.h сам открывает namespace chess { ... }, поэтому подключаем
// его ВНЕ нашего namespace-блока ниже.
#if __has_include("nnue_weights.h")
  #include "nnue_weights.h"
  #define NNUE_HAS_WEIGHTS 1
#else
  namespace chess { constexpr int NNUE_HIDDEN = 128; }
  #define NNUE_HAS_WEIGHTS 0
#endif

namespace chess {

// Аккумулятор: сумма столбцов W за все «активные» фичи позиции.
// Используем int32 чтобы исключить тихое переполнение при инкрементальных
// обновлениях (32 фигуры × int16-вес может вылезти за пределы int16).
// Clip до [0, SCALE1] делается в nnue_eval перед умножением на выходной слой.
struct alignas(64) NnueAcc {
    int32_t v[NNUE_HIDDEN];
    void clear();
    void add_feature(int feature_idx);
    void sub_feature(int feature_idx);
};

// Маппинг piece → index в features (0..11):
// 0=WP, 1=WN, 2=WB, 3=WR, 4=WQ, 5=WK, 6=BP, 7=BN, 8=BB, 9=BR, 10=BQ, 11=BK
inline int piece_to_feature_type(Piece p) {
    return ((int)color_of(p)) * 6 + ((int)type_of(p) - 1);
}

inline int piece_feature_idx(Piece p, int sq) {
    return piece_to_feature_type(p) * 64 + sq;
}

class Position; // fwd

int nnue_eval(const Position& pos);     // возвращает cp с точки зрения white
bool nnue_available();

} // namespace chess

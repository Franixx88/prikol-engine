#pragma once
#include "types.h"
#include <cstdint>

// HalfKP weights подключаются опционально. Если nnue_weights_halfkp.h
// присутствует — путь активирован.
#if __has_include("nnue_weights_halfkp.h")
  #include "nnue_weights_halfkp.h"
  #define NNUE_HKP_HAS_WEIGHTS 1
#else
  namespace chess {
    constexpr int NNUE_HKP_HIDDEN = 256;
    constexpr int NNUE_HKP_FEATURES = 49152;  // HalfKA: 64*12*64
    constexpr int NNUE_HKP_SCALE1 = 64;
    constexpr int NNUE_HKP_SCALE2 = 64;
    constexpr float NNUE_HKP_OUTPUT_SCALE = 200.0f;
  }
  #define NNUE_HKP_HAS_WEIGHTS 0
#endif

namespace chess {

// Аккумулятор HalfKP: две независимые суммы L1-выходов, по одной с каждой
// перспективы. Веса L1 общие, но активные фичи различаются (зеркало по рангу
// и инверсия "наш/чужой" для black POV).
// (Без alignas(64) — иначе std::vector<Undo> с HalfKPAcc внутри ломает heap
// под gcc на over-aligned типе. SIMD-ускорение пока не реализуем, выравнивание
// добавим позже точечно.)
struct HalfKPAcc {
    // int16: эмпирически проверено (проба на 5M позиций, max|acc|=2174 << 32767),
    // переполнения нет → clamp к [0,64] даёт те же значения, что и int32 (bit-exact),
    // но вдвое уже память (snapshot 1КБ вместо 2КБ) и вдвое шире SIMD.
    int16_t w[NNUE_HKP_HIDDEN];  // white perspective
    int16_t b[NNUE_HKP_HIDDEN];  // black perspective

    // Инкрементальные операции. Перспективу выбирает caller (через w_or_b).
    void add_idx(int feat_idx, bool perspective_white);
    void sub_idx(int feat_idx, bool perspective_white);
};

class Position; // fwd

// Полный пересчёт аккумулятора из позиции (Phase 2: только этот режим).
// Phase 3 добавит инкрементальные add/sub_feature и king-refresh.
void halfkp_refresh(const Position& pos, HalfKPAcc& acc);

// Извлечение списка активных фич для перспективы.
// out_w / out_b — заполняемые массивы размером >= 30 (макс. не-королевских фигур).
// Возвращает (n_white_features, n_black_features) через указатели.
void halfkp_active_features(const Position& pos,
                            int* out_w, int& n_w,
                            int* out_b, int& n_b);

// Конвертация (king_sq, piece_sq, piece_type 0..5, piece_color_rel 0/1) → idx.
// HalfKA: piece_type 0=P,1=N,2=B,3=R,4=Q,5=K (король — тоже фича); блок 768.
inline int halfkp_feature_idx(int king_sq, int piece_sq, int piece_type, int color_rel) {
    return king_sq * 768 + (piece_type * 2 + color_rel) * 64 + piece_sq;
}

// Оценка из готового аккумулятора. stm — сторона на ходу.
int halfkp_eval_from_acc(const HalfKPAcc& acc, Color stm);

// Удобная свёрнутая функция: refresh + eval из позиции (медленно, для тестов).
int halfkp_eval(const Position& pos);

bool halfkp_available();

// Helper для инкрементальных апдейтов из position.cpp.
// Считает w_idx и b_idx (под текущие king_sq) для заданной фигуры на квадрате.
// Если piece == KING — оба индекса = -1 (король не в фичах HalfKP, обновлять
// нечего на уровне feature space, только king_sq меняется).
void halfkp_piece_features(int wk_sq, int bk_sq, int sq, int piece_encoded,
                           int& out_w_idx, int& out_b_idx);

} // namespace chess

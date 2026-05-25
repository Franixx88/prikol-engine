#include "nnue.h"
#include "position.h"
#include <cstring>
#include <algorithm>

namespace chess {

void NnueAcc::clear() {
#if NNUE_HAS_WEIGHTS
    for (int i = 0; i < NNUE_HIDDEN; ++i) v[i] = (int32_t)NNUE_HIDDEN_BIAS[i];
#else
    std::memset(v, 0, sizeof(v));
#endif
}

void NnueAcc::add_feature(int feature_idx) {
#if NNUE_HAS_WEIGHTS
    // int32 += int16 — переполнение исключено.
    for (int i = 0; i < NNUE_HIDDEN; ++i)
        v[i] += (int32_t)NNUE_FEATURE_W[feature_idx][i];
#else
    (void)feature_idx;
#endif
}

void NnueAcc::sub_feature(int feature_idx) {
#if NNUE_HAS_WEIGHTS
    for (int i = 0; i < NNUE_HIDDEN; ++i)
        v[i] -= (int32_t)NNUE_FEATURE_W[feature_idx][i];
#else
    (void)feature_idx;
#endif
}

bool nnue_available() {
#if NNUE_HAS_WEIGHTS
    return true;
#else
    return false;
#endif
}

int nnue_eval(const Position& pos) {
#if NNUE_HAS_WEIGHTS
    // Forward через ClippedReLU. Clip приводит int32-аккумулятор к [0, SCALE1].
    int64_t sum = 0;
    for (int h = 0; h < NNUE_HIDDEN; ++h) {
        int32_t a = pos.accumulator.v[h];
        if (a < 0) a = 0;
        else if (a > NNUE_SCALE1) a = NNUE_SCALE1;
        sum += (int64_t)a * (int64_t)NNUE_OUTPUT_W[h];
    }
    // sum в шкале SCALE1*SCALE2. Прибавим bias в той же шкале.
    sum += (int64_t)(NNUE_OUTPUT_BIAS * NNUE_SCALE1 * NNUE_SCALE2);
    // pre-sigmoid logit ≈ sum / (SCALE1*SCALE2)
    // cp = logit * OUTPUT_SCALE
    int cp = (int)((sum * (int64_t)NNUE_OUTPUT_SCALE) / ((int64_t)NNUE_SCALE1 * NNUE_SCALE2));
    return cp;
#else
    (void)pos;
    return 0;
#endif
}

} // namespace chess

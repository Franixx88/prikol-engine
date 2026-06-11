#include "nnue.h"
#include "position.h"
#include <cstring>
#include <algorithm>

#if defined(__AVX2__)
  #include <immintrin.h>
  #define NNUE_USE_AVX2 1
#else
  #define NNUE_USE_AVX2 0
#endif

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
    const int16_t* W = NNUE_FEATURE_W[feature_idx];
  #if NNUE_USE_AVX2
    // 8 int32 за итерацию: грузим аккумулятор, грузим 8 int16-весов, расширяем
    // до int32, складываем. NNUE_HIDDEN кратен 8 для всех наших архитектур
    // (256/512/768/1024).
    static_assert(NNUE_HIDDEN % 8 == 0, "AVX2 path requires NNUE_HIDDEN % 8 == 0");
    for (int h = 0; h < NNUE_HIDDEN; h += 8) {
        __m256i a   = _mm256_load_si256((const __m256i*)&v[h]);
        __m128i w16 = _mm_loadu_si128((const __m128i*)&W[h]);
        __m256i w32 = _mm256_cvtepi16_epi32(w16);
        a = _mm256_add_epi32(a, w32);
        _mm256_store_si256((__m256i*)&v[h], a);
    }
  #else
    for (int i = 0; i < NNUE_HIDDEN; ++i)
        v[i] += (int32_t)W[i];
  #endif
#else
    (void)feature_idx;
#endif
}

void NnueAcc::sub_feature(int feature_idx) {
#if NNUE_HAS_WEIGHTS
    const int16_t* W = NNUE_FEATURE_W[feature_idx];
  #if NNUE_USE_AVX2
    static_assert(NNUE_HIDDEN % 8 == 0, "AVX2 path requires NNUE_HIDDEN % 8 == 0");
    for (int h = 0; h < NNUE_HIDDEN; h += 8) {
        __m256i a   = _mm256_load_si256((const __m256i*)&v[h]);
        __m128i w16 = _mm_loadu_si128((const __m128i*)&W[h]);
        __m256i w32 = _mm256_cvtepi16_epi32(w16);
        a = _mm256_sub_epi32(a, w32);
        _mm256_store_si256((__m256i*)&v[h], a);
    }
  #else
    for (int i = 0; i < NNUE_HIDDEN; ++i)
        v[i] -= (int32_t)W[i];
  #endif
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
  #if NNUE_USE_AVX2
    // ClippedReLU + dot product за один проход.
    // Произведение [0, SCALE1] × int16 влезает в int32, сумма 1024 произведений
    // тоже (макс ~64 × 32768 × 1024 ≈ 2^31, что на границе int32; на наших
    // размерах NNUE_HIDDEN ≤ 1024 гарантирован запас).
    static_assert(NNUE_HIDDEN % 8 == 0, "AVX2 path requires NNUE_HIDDEN % 8 == 0");
    const __m256i lo  = _mm256_setzero_si256();
    const __m256i hi  = _mm256_set1_epi32(NNUE_SCALE1);
    __m256i sum_v = _mm256_setzero_si256();

    for (int h = 0; h < NNUE_HIDDEN; h += 8) {
        __m256i a = _mm256_load_si256((const __m256i*)&pos.accumulator.v[h]);
        a = _mm256_max_epi32(a, lo);
        a = _mm256_min_epi32(a, hi);

        __m128i w16 = _mm_loadu_si128((const __m128i*)&NNUE_OUTPUT_W[h]);
        __m256i w32 = _mm256_cvtepi16_epi32(w16);

        __m256i prod = _mm256_mullo_epi32(a, w32);
        sum_v = _mm256_add_epi32(sum_v, prod);
    }

    // Горизонтальная сумма 8 int32 → int64
    alignas(32) int32_t tmp[8];
    _mm256_store_si256((__m256i*)tmp, sum_v);
    int64_t sum = (int64_t)tmp[0] + tmp[1] + tmp[2] + tmp[3]
                + tmp[4] + tmp[5] + tmp[6] + tmp[7];

    sum += (int64_t)(NNUE_OUTPUT_BIAS * NNUE_SCALE1 * NNUE_SCALE2);
    int cp = (int)((sum * (int64_t)NNUE_OUTPUT_SCALE) / ((int64_t)NNUE_SCALE1 * NNUE_SCALE2));
    return cp;
  #else
    int64_t sum = 0;
    for (int h = 0; h < NNUE_HIDDEN; ++h) {
        int32_t a = pos.accumulator.v[h];
        if (a < 0) a = 0;
        else if (a > NNUE_SCALE1) a = NNUE_SCALE1;
        sum += (int64_t)a * (int64_t)NNUE_OUTPUT_W[h];
    }
    sum += (int64_t)(NNUE_OUTPUT_BIAS * NNUE_SCALE1 * NNUE_SCALE2);
    int cp = (int)((sum * (int64_t)NNUE_OUTPUT_SCALE) / ((int64_t)NNUE_SCALE1 * NNUE_SCALE2));
    return cp;
  #endif
#else
    (void)pos;
    return 0;
#endif
}

} // namespace chess

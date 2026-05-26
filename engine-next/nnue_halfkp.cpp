#include "nnue_halfkp.h"
#include "position.h"
#include <cstring>
#include <algorithm>

namespace chess {

bool halfkp_available() {
#if NNUE_HKP_HAS_WEIGHTS
    return true;
#else
    return false;
#endif
}

void halfkp_active_features(const Position& pos,
                            int* out_w, int& n_w,
                            int* out_b, int& n_b) {
    n_w = 0;
    n_b = 0;
    int wk = pos.king_sq[WHITE];
    int bk = pos.king_sq[BLACK];
    if (wk < 0 || bk < 0) return;
    int bk_mirror = bk ^ 56;

    for (int sq = 0; sq < 64; ++sq) {
        Piece p = pos.board[sq];
        if (p == NO_PIECE) continue;
        PieceType pt = type_of(p);
        if (pt == KING) continue;
        int p_type = (int)pt - 1;  // 0=P..4=Q
        Color pc = color_of(p);

        // White POV: own = white. color_rel = 0 если piece белый.
        int w_color_rel = (pc == WHITE) ? 0 : 1;
        out_w[n_w++] = halfkp_feature_idx(wk, sq, p_type, w_color_rel);

        // Black POV: own = black. Зеркалим доску по рангу.
        int b_color_rel = (pc == BLACK) ? 0 : 1;
        out_b[n_b++] = halfkp_feature_idx(bk_mirror, sq ^ 56, p_type, b_color_rel);
    }
}

void halfkp_refresh(const Position& pos, HalfKPAcc& acc) {
#if NNUE_HKP_HAS_WEIGHTS
    // Инициализируем bias'ом
    for (int i = 0; i < NNUE_HKP_HIDDEN; ++i) {
        acc.w[i] = (int32_t)NNUE_HKP_L1_B[i];
        acc.b[i] = (int32_t)NNUE_HKP_L1_B[i];
    }
    int wf[32], bf[32];
    int nw = 0, nb = 0;
    halfkp_active_features(pos, wf, nw, bf, nb);
    for (int k = 0; k < nw; ++k) {
        const int16_t* row = NNUE_HKP_L1_W[wf[k]];
        for (int i = 0; i < NNUE_HKP_HIDDEN; ++i)
            acc.w[i] += (int32_t)row[i];
    }
    for (int k = 0; k < nb; ++k) {
        const int16_t* row = NNUE_HKP_L1_W[bf[k]];
        for (int i = 0; i < NNUE_HKP_HIDDEN; ++i)
            acc.b[i] += (int32_t)row[i];
    }
#else
    (void)pos;
    std::memset(&acc, 0, sizeof(acc));
#endif
}

int halfkp_eval_from_acc(const HalfKPAcc& acc, Color stm) {
#if NNUE_HKP_HAS_WEIGHTS
    // ClippedReLU + dot product со специальным OUT_W: первые HIDDEN — для "наших",
    // следующие HIDDEN — для "чужих". Порядок our/their зависит от stm.
    const int32_t* ours_acc   = (stm == WHITE) ? acc.w : acc.b;
    const int32_t* theirs_acc = (stm == WHITE) ? acc.b : acc.w;

    int64_t sum = 0;
    // ours
    for (int i = 0; i < NNUE_HKP_HIDDEN; ++i) {
        int32_t a = ours_acc[i];
        if (a < 0) a = 0;
        else if (a > NNUE_HKP_SCALE1) a = NNUE_HKP_SCALE1;
        sum += (int64_t)a * (int64_t)NNUE_HKP_OUT_W[i];
    }
    // theirs
    for (int i = 0; i < NNUE_HKP_HIDDEN; ++i) {
        int32_t a = theirs_acc[i];
        if (a < 0) a = 0;
        else if (a > NNUE_HKP_SCALE1) a = NNUE_HKP_SCALE1;
        sum += (int64_t)a * (int64_t)NNUE_HKP_OUT_W[NNUE_HKP_HIDDEN + i];
    }
    sum += (int64_t)(NNUE_HKP_OUT_B * NNUE_HKP_SCALE1 * NNUE_HKP_SCALE2);
    // Возвращаем cp с точки зрения side-to-move (как и старый nnue_eval, но
    // именно для stm — позднее в eval.cpp перевернём для white-POV если нужно).
    int cp = (int)((sum * (int64_t)NNUE_HKP_OUTPUT_SCALE) /
                   ((int64_t)NNUE_HKP_SCALE1 * NNUE_HKP_SCALE2));
    return cp;
#else
    (void)acc; (void)stm;
    return 0;
#endif
}

int halfkp_eval(const Position& pos) {
    HalfKPAcc acc;
    halfkp_refresh(pos, acc);
    return halfkp_eval_from_acc(acc, pos.stm);
}

} // namespace chess

#pragma once
#include "position.h"

namespace chess {

int evaluate(const Position& p);
int evaluate_hce_white(const Position& p);  // чистая HCE-компонента (white-POV), для UCI `eval`

constexpr int PIECE_VALUE[7] = { 0, 100, 320, 330, 500, 900, 20000 };

// Тюнабельные веса (используются eval). Объявлены extern чтобы tuner мог их менять.
extern int MG_VAL[7];
extern int EG_VAL[7];
extern int PASSED_MG[8];
extern int PASSED_EG[8];

} // namespace chess

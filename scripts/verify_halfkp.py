#!/usr/bin/env python3
"""Phase 2 verification: сравнить C++ HalfKP-eval с эталонной квантованной
эмуляцией на том же чекпойнте.

Берёт FEN из stdin, для каждого:
  1) запускает ./halfkp_test через subprocess → получает C++ cp
  2) делает эмуляцию КВАНТОВАННОЙ инференса на чекпойнте .pt (та же арифметика
     что в nnue_halfkp.cpp — int16 веса, int32 accumulator, ClippedReLU,
     int64 dot-product, делитель SCALE1*SCALE2, масштаб OUTPUT_SCALE)
  3) сравнивает. Они должны совпасть BIT-EXACT (один и тот же квантованный
     путь, разные ИХ реализации).

Любое расхождение = баг в C++ инференсе.
"""
import sys, subprocess
from pathlib import Path
import numpy as np
import torch
import chess

ROOT = Path(__file__).resolve().parent.parent
CHECKPOINT = ROOT / "nnue_halfkp.pt"
HALFKP_BIN = ROOT / "halfkp_test"

SCALE1 = 64
SCALE2 = 64
OUTPUT_SCALE = 200.0
N_FEATURES = 40960


def halfkp_features(board):
    """Та же логика что в train_nnue_halfkp.py."""
    wk = board.king(chess.WHITE)
    bk = board.king(chess.BLACK)
    bk_mirror = bk ^ 56
    pt_idx = {chess.PAWN: 0, chess.KNIGHT: 1, chess.BISHOP: 2, chess.ROOK: 3, chess.QUEEN: 4}
    w_feats, b_feats = [], []
    for sq, piece in board.piece_map().items():
        if piece.piece_type == chess.KING:
            continue
        pt = pt_idx[piece.piece_type]
        w_color_rel = 0 if piece.color == chess.WHITE else 1
        w_feats.append(wk * 640 + (pt * 2 + w_color_rel) * 64 + sq)
        b_color_rel = 0 if piece.color == chess.BLACK else 1
        b_feats.append(bk_mirror * 640 + (pt * 2 + b_color_rel) * 64 + (sq ^ 56))
    return w_feats, b_feats, (0 if board.turn == chess.WHITE else 1)


def quantized_eval(state, w_feats, b_feats, stm):
    """Воспроизводит квантованную арифметику nnue_halfkp.cpp в numpy.
    Должна давать ТОТ ЖЕ int cp что C++."""
    l1_w_f = state["l1.weight"].cpu().numpy().copy()   # (N_FEATURES, H) float
    # Тот же коалесценс факторизации что в экспорте (real += virtual[f%640]).
    if "l1_virtual.weight" in state:
        vw = state["l1_virtual.weight"].cpu().numpy()
        import numpy as _np
        l1_w_f += vw[_np.arange(l1_w_f.shape[0]) % vw.shape[0]]
    l1_b_f = state["l1_bias"].cpu().numpy()      # (H,)
    out_w_f = state["out.weight"].cpu().numpy()  # (1, 2H)
    out_b_f = float(state["out.bias"].cpu().numpy()[0])

    # Квантизация (та же что в export_weights_c)
    l1_w = np.clip(np.round(l1_w_f * SCALE1), -32768, 32767).astype(np.int16)
    l1_b = np.clip(np.round(l1_b_f * SCALE1), -32768, 32767).astype(np.int16)
    out_w = np.clip(np.round(out_w_f * SCALE2), -32768, 32767).astype(np.int16)[0]
    # out_b остаётся float, но мы перейдём к int64 сумме умножая на SCALE1*SCALE2

    H = l1_w.shape[1]

    # Аккумуляторы: int32, начальное значение = bias
    acc_w = l1_b.astype(np.int32).copy()
    acc_b = l1_b.astype(np.int32).copy()
    for f in w_feats:
        acc_w += l1_w[f].astype(np.int32)
    for f in b_feats:
        acc_b += l1_w[f].astype(np.int32)

    # ClippedReLU
    acc_w_clipped = np.clip(acc_w, 0, SCALE1)
    acc_b_clipped = np.clip(acc_b, 0, SCALE1)

    # Concat по stm: ours (первые H индексов в out_w), theirs (следующие H)
    if stm == 0:  # white
        ours, theirs = acc_w_clipped, acc_b_clipped
    else:
        ours, theirs = acc_b_clipped, acc_w_clipped

    sum64 = int(0)
    for i in range(H):
        sum64 += int(ours[i]) * int(out_w[i])
    for i in range(H):
        sum64 += int(theirs[i]) * int(out_w[H + i])

    sum64 += int(out_b_f * SCALE1 * SCALE2)

    # C++ делает (int)(int64/int64) — усечение К НУЛЮ. Python // округляет
    # вниз (к −∞), что даёт −1 на отрицательных. Воспроизводим усечение.
    num = sum64 * int(OUTPUT_SCALE)
    den = SCALE1 * SCALE2
    cp = num // den if num >= 0 else -((-num) // den)
    return cp


def cpp_eval(fen, proc):
    """Шлёт FEN в standalone halfkp_test, забирает строку с cp=NNN."""
    proc.stdin.write(fen + "\n")
    proc.stdin.flush()
    line = proc.stdout.readline().strip()
    # формат: "stm=W nfeat_w=30 nfeat_b=30 cp=134"
    parts = dict(p.split("=", 1) for p in line.split(" "))
    return int(parts["cp"]), int(parts["nfeat_w"]), int(parts["nfeat_b"])


def main():
    if not CHECKPOINT.exists():
        print(f"ERROR: {CHECKPOINT} не найден. Сначала запусти train_nnue_halfkp.py.")
        sys.exit(2)
    if not HALFKP_BIN.exists():
        print(f"ERROR: {HALFKP_BIN} не найден. Сначала: make halfkp_test")
        sys.exit(2)

    state = torch.load(CHECKPOINT, map_location="cpu", weights_only=True)
    print(f"Чекпойнт загружен. Ключи: {list(state.keys())}")

    proc = subprocess.Popen(
        [str(HALFKP_BIN)], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
        text=True, bufsize=1
    )

    test_fens = [
        "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",     # startpos
        "r1bqkbnr/pppp1ppp/2n5/4p3/4P3/5N2/PPPP1PPP/RNBQKB1R w KQkq - 2 3",  # Italian
        "rnbqkbnr/pp1ppppp/8/2p5/4P3/5N2/PPPP1PPP/RNBQKB1R b KQkq - 1 2",   # Sicilian, B to move
        "8/8/8/4k3/4P3/4K3/8/8 w - - 0 1",                              # KP endgame
        "r1bq1rk1/ppp2ppp/2np1n2/2b1p3/2B1P3/2NP1N2/PPP2PPP/R1BQ1RK1 w - - 0 7", # midgame
    ]

    print(f"\n{'FEN':<70} {'C++':>6} {'Py':>6} {'Δ':>4}")
    print("-" * 95)
    mismatches = 0
    for fen in test_fens:
        board = chess.Board(fen)
        wf, bf, stm = halfkp_features(board)
        py_cp = quantized_eval(state, wf, bf, stm)
        cpp_cp, nw, nb = cpp_eval(fen, proc)
        delta = cpp_cp - py_cp
        flag = "" if delta == 0 else "  MISMATCH"
        if delta != 0:
            mismatches += 1
        print(f"{fen[:70]:<70} {cpp_cp:>6} {py_cp:>6} {delta:>+4}{flag}")
        # Verify feature counts тоже совпадают
        if nw != len(wf) or nb != len(bf):
            print(f"  ВНИМАНИЕ: nfeat_w={nw} (C++) vs {len(wf)} (Py), "
                  f"nfeat_b={nb} (C++) vs {len(bf)} (Py)")

    proc.stdin.close()
    proc.wait()

    print()
    if mismatches == 0:
        print("ВСЕ ПОЗИЦИИ СОВПАДАЮТ — C++ инференс корректен. Phase 2 PASSED.")
    else:
        print(f"РАСХОЖДЕНИЯ В {mismatches} ПОЗИЦИЯХ. Phase 2 FAILED. Ищем баг.")
        sys.exit(1)


if __name__ == "__main__":
    main()

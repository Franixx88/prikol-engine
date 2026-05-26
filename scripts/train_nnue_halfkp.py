#!/usr/bin/env python3
"""Тренировка HalfKP-NNUE для PrikolEngine.

Архитектура:
    Фичи: (own_king_sq, piece_sq, piece_type, piece_color_rel) — 40960 на перспективу.
    Каждая позиция даёт ДВА разреженных вектора (white POV и black POV).
    Веса L1 ШАРЯТСЯ между перспективами (стандартный трюк HalfKP):
        для black POV доска зеркалится по рангу (sq ^ 56) и цвет инвертируется.
    Forward: concat(our_acc, their_acc) → Linear → 1, где our/their зависит от stm.

    40960 → 256 (×2 perspectives, shared) → concat 512 → 1

Loss: 0.8*sigmoid(score/400) + 0.2*outcome (Stockfish-trainer-style).

Использование:
    .venv/bin/python scripts/train_nnue_halfkp.py [dataset.epd] [epochs] [batch_size] [hidden] [out.h]

    NNUE_LAMBDA=0.8 NNUE_SCORE_SCALE=400 — настраиваются через env.
"""
import sys, time, os
from pathlib import Path
import numpy as np
import torch
import torch.nn as nn
import torch.nn.functional as F
import chess

ROOT = Path(__file__).resolve().parent.parent
DATASET = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "dataset_scored_40k.epd"
EPOCHS = int(sys.argv[2]) if len(sys.argv) > 2 else 50
BATCH = int(sys.argv[3]) if len(sys.argv) > 3 else 8192
HIDDEN = int(sys.argv[4]) if len(sys.argv) > 4 else 256
OUT_WEIGHTS_C = Path(sys.argv[5]) if len(sys.argv) > 5 else ROOT / "engine-next" / "nnue_weights_halfkp.h"
OUT_PT = ROOT / "nnue_halfkp.pt"

LAMBDA = float(os.environ.get("NNUE_LAMBDA", "0.8"))
SCORE_SCALE = float(os.environ.get("NNUE_SCORE_SCALE", "400.0"))

K_SCALE = 200.0   # cp шкала на выходе квантованной сети
N_FEATURES = 40960
N_PIECE_TYPES = 5  # PAWN..QUEEN, king не в фичах


# --- Извлечение HalfKP-фич ------------------------------------------------

def halfkp_features(board: chess.Board):
    """Возвращает (w_feat_list, b_feat_list, stm_int).

    Для каждой не-королевской фигуры строится по одной фиче с точки зрения
    белых и одной — с точки зрения чёрных. Веса L1 общие для перспектив,
    поэтому black POV получается через зеркалирование доски и инверсию цвета.
    """
    wk = board.king(chess.WHITE)
    bk = board.king(chess.BLACK)
    if wk is None or bk is None:
        return None, None, None
    bk_mirror = bk ^ 56  # mirror по рангу для black-POV

    pt_idx = {chess.PAWN: 0, chess.KNIGHT: 1, chess.BISHOP: 2, chess.ROOK: 3, chess.QUEEN: 4}

    w_feats = []
    b_feats = []
    for sq, piece in board.piece_map().items():
        if piece.piece_type == chess.KING:
            continue
        pt = pt_idx[piece.piece_type]
        # White POV: own = white pieces. p_color_rel = 0 если piece белого цвета.
        w_color_rel = 0 if piece.color == chess.WHITE else 1
        w_idx = wk * 640 + (pt * 2 + w_color_rel) * 64 + sq
        w_feats.append(w_idx)
        # Black POV: own = black pieces. Зеркалим доску.
        b_color_rel = 0 if piece.color == chess.BLACK else 1
        b_idx = bk_mirror * 640 + (pt * 2 + b_color_rel) * 64 + (sq ^ 56)
        b_feats.append(b_idx)

    stm = 0 if board.turn == chess.WHITE else 1
    return w_feats, b_feats, stm


def load_dataset(path):
    """Грузит EPD-формат 'FEN | outcome | score_cp', строит sparse-представление.

    Возвращает структуру:
        w_indices: int64 array (N_total_features_white_pov,)
        w_offsets: int64 array (N_positions + 1,) — кумулятивные офсеты в w_indices
        b_indices, b_offsets: то же для black POV
        outcomes, scores, has_score, stms: per-position
    """
    print(f"Загружаю {path}...")
    t0 = time.time()
    w_idx_buf = []
    w_off_buf = [0]
    b_idx_buf = []
    b_off_buf = [0]
    outs, scs, has_sc, stms = [], [], [], []

    n_lines = 0
    with open(path) as f:
        for line in f:
            n_lines += 1
            parts = [s.strip() for s in line.split('|')]
            if len(parts) < 2:
                continue
            try:
                board = chess.Board(parts[0])
                outcome = float(parts[1])
            except Exception:
                continue
            wf, bf, stm = halfkp_features(board)
            if wf is None:
                continue
            sc_val = float('nan')
            hsc = 0.0
            if len(parts) >= 3 and parts[2] and parts[2] != 'NA':
                try:
                    sc_val = float(parts[2])
                    hsc = 1.0
                except Exception:
                    pass

            w_idx_buf.extend(wf)
            w_off_buf.append(len(w_idx_buf))
            b_idx_buf.extend(bf)
            b_off_buf.append(len(b_idx_buf))
            outs.append(outcome)
            scs.append(sc_val)
            has_sc.append(hsc)
            stms.append(stm)

            if len(outs) % 50000 == 0:
                print(f"  {len(outs)} позиций за {time.time()-t0:.0f}s")

    w_indices = np.array(w_idx_buf, dtype=np.int64)
    w_offsets = np.array(w_off_buf, dtype=np.int64)  # длина N+1
    b_indices = np.array(b_idx_buf, dtype=np.int64)
    b_offsets = np.array(b_off_buf, dtype=np.int64)
    y = np.array(outs, dtype=np.float32)
    s = np.array(scs, dtype=np.float32)
    hs = np.array(has_sc, dtype=np.float32)
    stms_arr = np.array(stms, dtype=np.int64)
    n = len(outs)
    n_sc = int(hs.sum())
    print(f"Загружено {n} позиций за {time.time()-t0:.0f}s "
          f"(всего {len(w_indices)} активных фич на white POV, "
          f"{len(w_indices)/n:.1f} avg; {n_sc} со score)")
    return w_indices, w_offsets, b_indices, b_offsets, y, s, hs, stms_arr


# --- Модель --------------------------------------------------------------

class HalfKPNet(nn.Module):
    def __init__(self, hidden=HIDDEN):
        super().__init__()
        # EmbeddingBag с mode='sum' это эквивалент `Linear(sparse_input, hidden)`,
        # где для каждого примера складываются строки матрицы весов по
        # активным индексам. Намного эффективнее dense Linear для разреженного.
        self.l1 = nn.EmbeddingBag(N_FEATURES, hidden, mode='sum', sparse=False)
        # Один общий bias на L1 (вместо per-feature как было бы у Linear).
        self.l1_bias = nn.Parameter(torch.zeros(hidden))
        # Output: concat(2 perspectives) → 1
        self.out = nn.Linear(2 * hidden, 1)

    def forward(self, w_ind, w_off, b_ind, b_off, stm):
        # EmbeddingBag принимает (indices, offsets), возвращает (batch, hidden)
        w_acc = self.l1(w_ind, w_off) + self.l1_bias
        b_acc = self.l1(b_ind, b_off) + self.l1_bias
        # ClippedReLU [0, 1]
        w_acc = torch.clamp(w_acc, 0.0, 1.0)
        b_acc = torch.clamp(b_acc, 0.0, 1.0)
        # stm=0 (белые ходят) → our=white, their=black
        # stm=1 (чёрные ходят) → our=black, their=white
        stm_mask = stm.float().unsqueeze(1)  # (B, 1): 0 для white, 1 для black
        ours = w_acc * (1.0 - stm_mask) + b_acc * stm_mask
        theirs = b_acc * (1.0 - stm_mask) + w_acc * stm_mask
        h = torch.cat([ours, theirs], dim=1)
        # output слой; сеть учится сама правильному масштабу, дальше пропустим
        # через sigmoid для loss.
        return self.out(h).squeeze(-1)


# --- Экспорт квантованных весов в C-header -------------------------------

def export_weights_c(model, path):
    """Квантизация и экспорт. Формат header похож на старый, но с двумя
    структурами весов: L1 (40960×H, общая) и OUT (2H×1).
    """
    state = model.state_dict()
    l1_w = state["l1.weight"].cpu().numpy()      # (N_FEATURES, H)
    l1_b = state["l1_bias"].cpu().numpy()         # (H,)
    out_w = state["out.weight"].cpu().numpy()     # (1, 2H)
    out_b = state["out.bias"].cpu().numpy()       # (1,)

    SCALE1 = 64
    SCALE2 = 64
    OUTPUT_SCALE = K_SCALE

    l1_w_q = np.clip(np.round(l1_w * SCALE1), -32768, 32767).astype(np.int16)
    l1_b_q = np.clip(np.round(l1_b * SCALE1), -32768, 32767).astype(np.int16)
    out_w_q = np.clip(np.round(out_w * SCALE2), -32768, 32767).astype(np.int16)
    out_b_q = float(out_b[0])

    H = l1_w.shape[1]
    print(f"Экспорт: H={H}, L1={l1_w_q.shape}, OUT={out_w_q.shape}")

    with open(path, "w") as f:
        f.write("// Auto-generated by scripts/train_nnue_halfkp.py. Не редактируй вручную.\n")
        f.write("#pragma once\n#include <cstdint>\n\n")
        f.write("namespace chess {\n\n")
        f.write("// HalfKP architecture: 40960 -> H (shared 2 POV) -> concat 2H -> 1\n")
        f.write(f"constexpr int NNUE_HKP_FEATURES = {N_FEATURES};\n")
        f.write(f"constexpr int NNUE_HKP_HIDDEN = {H};\n")
        f.write(f"constexpr int NNUE_HKP_SCALE1 = {SCALE1};\n")
        f.write(f"constexpr int NNUE_HKP_SCALE2 = {SCALE2};\n")
        f.write(f"constexpr float NNUE_HKP_OUTPUT_SCALE = {OUTPUT_SCALE}f;\n\n")

        # L1 weights — большой массив, пишем компактно по строкам
        f.write(f"constexpr int16_t NNUE_HKP_L1_W[NNUE_HKP_FEATURES][NNUE_HKP_HIDDEN] = {{\n")
        for i in range(N_FEATURES):
            f.write("{" + ",".join(str(int(x)) for x in l1_w_q[i]) + "},\n")
        f.write("};\n\n")

        f.write(f"constexpr int16_t NNUE_HKP_L1_B[NNUE_HKP_HIDDEN] = {{")
        f.write(",".join(str(int(x)) for x in l1_b_q))
        f.write("};\n\n")

        f.write(f"constexpr int16_t NNUE_HKP_OUT_W[2 * NNUE_HKP_HIDDEN] = {{")
        f.write(",".join(str(int(x)) for x in out_w_q[0]))
        f.write("};\n\n")

        f.write(f"constexpr float NNUE_HKP_OUT_B = {out_b_q}f;\n\n")
        f.write("} // namespace chess\n")
    print(f"Веса записаны в {path}")


# --- Тренировка ----------------------------------------------------------

def main():
    w_ind_np, w_off_np, b_ind_np, b_off_np, y_np, sc_np, hs_np, stm_np = load_dataset(DATASET)
    n = len(y_np)
    perm = np.random.permutation(n)
    cut = int(n * 0.95)
    train_pos = perm[:cut]
    val_pos = perm[cut:]

    device = "cuda" if torch.cuda.is_available() else "cpu"
    print(f"Устройство: {device}  HIDDEN={HIDDEN}  EPOCHS={EPOCHS}  BATCH={BATCH}")
    print(f"Loss: LAMBDA={LAMBDA} score + {1-LAMBDA:.2f} outcome, SCORE_SCALE={SCORE_SCALE}")

    model = HalfKPNet(HIDDEN).to(device)
    opt = torch.optim.AdamW(model.parameters(), lr=1e-3, weight_decay=1e-5)
    sched = torch.optim.lr_scheduler.CosineAnnealingLR(opt, T_max=EPOCHS)

    # Сразу на устройстве — буферы небольшие в этом представлении
    w_ind_t = torch.from_numpy(w_ind_np).to(device)
    w_off_t = torch.from_numpy(w_off_np).to(device)  # длина n+1
    b_ind_t = torch.from_numpy(b_ind_np).to(device)
    b_off_t = torch.from_numpy(b_off_np).to(device)
    y_t = torch.from_numpy(y_np).to(device)
    sc_t = torch.from_numpy(sc_np).to(device)
    hs_t = torch.from_numpy(hs_np).to(device)
    stm_t = torch.from_numpy(stm_np).to(device)

    def build_batch(idx_arr_t):
        """Из массива position-индексов собирает аргументы для EmbeddingBag.
        idx_arr_t — (B,) int64-индексы позиций в полном датасете.
        Возвращает w_ind_batch, w_off_batch, b_ind_batch, b_off_batch."""
        # Для каждой выбранной позиции i:
        #   start = w_off_t[i], end = w_off_t[i+1]
        # Эффективно собираем concatenated indices через repeat+take.
        # Простая реализация на CPU/GPU: проходим по выборке, режем слайсы.
        # Для скорости лучше делать предрасчёт, но для первой версии — простой путь.
        starts_w = w_off_t[idx_arr_t]
        ends_w   = w_off_t[idx_arr_t + 1]
        starts_b = b_off_t[idx_arr_t]
        ends_b   = b_off_t[idx_arr_t + 1]
        # offsets для EmbeddingBag — кумулятивные стартовые позиции в локальном
        # буфере indices.
        lens_w = ends_w - starts_w
        lens_b = ends_b - starts_b
        # Локальные offsets: prefix-sum длин с нулём в начале.
        local_w_off = torch.cat([torch.zeros(1, dtype=torch.int64, device=device),
                                  torch.cumsum(lens_w, dim=0)[:-1]])
        local_b_off = torch.cat([torch.zeros(1, dtype=torch.int64, device=device),
                                  torch.cumsum(lens_b, dim=0)[:-1]])
        # Индексы: конкатенируем слайсы. Простейший путь — list comprehension
        # на CPU; для больших batch медленно. Достаточно для PoC.
        w_pieces = [w_ind_t[s:e] for s, e in zip(starts_w.tolist(), ends_w.tolist())]
        b_pieces = [b_ind_t[s:e] for s, e in zip(starts_b.tolist(), ends_b.tolist())]
        w_ind_local = torch.cat(w_pieces) if w_pieces else torch.empty(0, dtype=torch.int64, device=device)
        b_ind_local = torch.cat(b_pieces) if b_pieces else torch.empty(0, dtype=torch.int64, device=device)
        return w_ind_local, local_w_off, b_ind_local, local_b_off

    def run_epoch(idx_arr, train=True):
        model.train(train)
        total_loss = 0.0
        n_acc = 0
        for s_off in range(0, len(idx_arr), BATCH):
            batch_pos = idx_arr[s_off:s_off+BATCH]
            batch_pos_t = torch.from_numpy(batch_pos).to(device)
            w_ind_b, w_off_b, b_ind_b, b_off_b = build_batch(batch_pos_t)
            stm_b = stm_t[batch_pos_t]
            yb = y_t[batch_pos_t]
            sb = sc_t[batch_pos_t]
            hb = hs_t[batch_pos_t]

            pred = model(w_ind_b, w_off_b, b_ind_b, b_off_b, stm_b)
            prob = torch.sigmoid(pred)
            sc_prob = torch.sigmoid(sb / SCORE_SCALE)
            sc_prob = torch.where(hb > 0.5, sc_prob, yb)
            eff_lambda = LAMBDA * hb
            target = eff_lambda * sc_prob + (1.0 - eff_lambda) * yb
            loss = F.mse_loss(prob, target)
            if train:
                opt.zero_grad()
                loss.backward()
                opt.step()
            total_loss += loss.item() * len(batch_pos)
            n_acc += len(batch_pos)
        return total_loss / max(n_acc, 1)

    best_val = 1e9
    for ep in range(1, EPOCHS + 1):
        np.random.shuffle(train_pos)
        tr = run_epoch(train_pos, train=True)
        with torch.no_grad():
            va = run_epoch(val_pos, train=False)
        sched.step()
        flag = ""
        if va < best_val:
            best_val = va
            torch.save(model.state_dict(), OUT_PT)
            flag = " *"
        print(f"  Epoch {ep:3d}: train={tr:.5f}  val={va:.5f}  lr={opt.param_groups[0]['lr']:.6f}{flag}")

    model.load_state_dict(torch.load(OUT_PT))
    export_weights_c(model, OUT_WEIGHTS_C)
    print(f"Лучший val_loss = {best_val:.5f}")


if __name__ == "__main__":
    main()

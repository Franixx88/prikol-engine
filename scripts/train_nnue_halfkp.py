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
N_FEATURES = 49152  # HalfKA: 64*12*64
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

    # HalfKA: короли — тоже фичи (KING:5). 6 типов × 2 цвета = 12, блок 768.
    pt_idx = {chess.PAWN: 0, chess.KNIGHT: 1, chess.BISHOP: 2, chess.ROOK: 3,
              chess.QUEEN: 4, chess.KING: 5}

    w_feats = []
    b_feats = []
    for sq, piece in board.piece_map().items():
        pt = pt_idx[piece.piece_type]
        # White POV: own = white pieces. p_color_rel = 0 если piece белого цвета.
        w_color_rel = 0 if piece.color == chess.WHITE else 1
        w_idx = wk * 768 + (pt * 2 + w_color_rel) * 64 + sq
        w_feats.append(w_idx)
        # Black POV: own = black pieces. Зеркалим доску.
        b_color_rel = 0 if piece.color == chess.BLACK else 1
        b_idx = bk_mirror * 768 + (pt * 2 + b_color_rel) * 64 + (sq ^ 56)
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
    import array
    # array.array('i') хранит сырые int32 (4 байта) вместо Python-int
    # объектов (~36 байт в list) — критично для памяти на больших датасетах.
    # Индексы фич < 40960 и кумулятивные офсеты (< ~2e9) умещаются в int32.
    w_idx_buf = array.array('i')
    w_off_buf = array.array('i', [0])
    b_idx_buf = array.array('i')
    b_off_buf = array.array('i', [0])
    outs = array.array('f')
    scs = array.array('f')
    has_sc = array.array('f')
    stms = array.array('b')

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

    # np.frombuffer — zero-copy view на буфер array.array (держит ссылку, не
    # будет освобождён). Индексы/офсеты остаются int32 для экономии памяти;
    # в int64 кастуем точечно на батч в build_batch (нужно для EmbeddingBag).
    n = len(outs)
    w_indices = np.frombuffer(w_idx_buf, dtype=np.int32)
    w_offsets = np.frombuffer(w_off_buf, dtype=np.int32)  # длина N+1
    b_indices = np.frombuffer(b_idx_buf, dtype=np.int32)
    b_offsets = np.frombuffer(b_off_buf, dtype=np.int32)
    y = np.frombuffer(outs, dtype=np.float32)
    s = np.frombuffer(scs, dtype=np.float32)
    hs = np.frombuffer(has_sc, dtype=np.float32)
    stms_arr = np.frombuffer(stms, dtype=np.int8).astype(np.int64)
    n_sc = int(hs.sum())
    print(f"Загружено {n} позиций за {time.time()-t0:.0f}s "
          f"(всего {len(w_indices)} активных фич на white POV, "
          f"{len(w_indices)/n:.1f} avg; {n_sc} со score)")
    return w_indices, w_offsets, b_indices, b_offsets, y, s, hs, stms_arr


# --- Модель --------------------------------------------------------------

# Виртуальные (король-независимые) фичи для факторизации: (piece_type, color, sq).
# real_idx = king_sq*768 + virtual_idx  ⇒  virtual_idx = real_idx % 768.
N_VIRTUAL = 768  # HalfKA: 12*64 (король-независимая компонента)
FACTORIZE = os.environ.get("NNUE_FACTORIZE", "1") == "1"

class HalfKPNet(nn.Module):
    def __init__(self, hidden=HIDDEN):
        super().__init__()
        # EmbeddingBag mode='sum' = Linear по разреженному входу (складывает
        # строки весов по активным индексам).
        self.l1 = nn.EmbeddingBag(N_FEATURES, hidden, mode='sum', sparse=False)
        self.l1_bias = nn.Parameter(torch.zeros(hidden))
        # Факторизация: общая король-независимая компонента. Встречается на
        # порядок чаще (в каждой позиции с этой фигурой) → учится быстро,
        # обобщает. При экспорте вливается в реальные веса (C++ не меняется).
        if FACTORIZE:
            self.l1_virtual = nn.EmbeddingBag(N_VIRTUAL, hidden, mode='sum', sparse=False)
            nn.init.zeros_(self.l1_virtual.weight)
        self.out = nn.Linear(2 * hidden, 1)

    def forward(self, w_ind, w_off, b_ind, b_off, stm):
        w_acc = self.l1(w_ind, w_off) + self.l1_bias
        b_acc = self.l1(b_ind, b_off) + self.l1_bias
        if FACTORIZE:
            # Те же offsets — у виртуальных фич ровно те же активные позиции.
            w_acc = w_acc + self.l1_virtual(w_ind % N_VIRTUAL, w_off)
            b_acc = b_acc + self.l1_virtual(b_ind % N_VIRTUAL, b_off)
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
    l1_w = state["l1.weight"].cpu().numpy().copy()  # (N_FEATURES, H)
    # Коалесценс факторизации: real_w[f] += virtual_w[f % 640]. После этого
    # сетка имеет ту же форму, и C++-инференс работает без изменений.
    if "l1_virtual.weight" in state:
        vw = state["l1_virtual.weight"].cpu().numpy()   # (640, H)
        idx = np.arange(N_FEATURES) % N_VIRTUAL
        l1_w += vw[idx]
        print(f"Факторизация слита: virtual (768×H) → real ({N_FEATURES}×H)")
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


# --- Загрузка из пред-экстрагированного бинаря (memmap, стриминг) ----------

def load_dataset_binary(prefix):
    """Меммапит бинарь от extract_features_bin.py. Данные не грузятся в RAM
    целиком — ОС страницами подгружает при доступе. score-only (LAMBDA=1.0),
    поэтому y/hs синтезируем константами в run_epoch."""
    import json
    with open(prefix + ".meta.json") as f:
        meta = json.load(f)
    n = meta["n"]
    print(f"Бинарь {prefix}: {n} позиций, avg {meta['avg_feat']:.1f} фич (memmap)")
    w_ind = np.memmap(prefix + ".wfeat", dtype=np.int32, mode='r')
    w_off = np.memmap(prefix + ".woff", dtype=np.int64, mode='r')
    b_ind = np.memmap(prefix + ".bfeat", dtype=np.int32, mode='r')
    b_off = np.memmap(prefix + ".boff", dtype=np.int64, mode='r')
    sc = np.memmap(prefix + ".score", dtype=np.int16, mode='r')
    stm = np.memmap(prefix + ".stm", dtype=np.int8, mode='r')
    return w_ind, w_off, b_ind, b_off, sc, stm, n


# --- Тренировка ----------------------------------------------------------

def main():
    # Бинарный режим: путь без .epd и с существующим .meta.json.
    binary_mode = (not str(DATASET).endswith(".epd")) and Path(str(DATASET) + ".meta.json").exists()
    if binary_mode:
        w_ind_np, w_off_np, b_ind_np, b_off_np, sc_np, stm_np, n = load_dataset_binary(str(DATASET))
        y_np = None; hs_np = None  # score-only, синтезируем в run_epoch
    else:
        w_ind_np, w_off_np, b_ind_np, b_off_np, y_np, sc_np, hs_np, stm_np = load_dataset(DATASET)
        n = len(y_np)

    device = "cuda" if torch.cuda.is_available() else "cpu"
    print(f"Устройство: {device}  HIDDEN={HIDDEN}  EPOCHS={EPOCHS}  BATCH={BATCH}")
    print(f"Loss: LAMBDA={LAMBDA} score + {1-LAMBDA:.2f} outcome, SCORE_SCALE={SCORE_SCALE}")

    model = HalfKPNet(HIDDEN).to(device)
    opt = torch.optim.AdamW(model.parameters(), lr=1e-3, weight_decay=1e-5)
    sched = torch.optim.lr_scheduler.CosineAnnealingLR(opt, T_max=EPOCHS)

    # Большие массивы остаются на CPU/диске (numpy или memmap). На GPU уходят
    # только per-batch тензоры. Метки индексируем по батчу прямо из numpy.

    def gather_ragged(ind_np, off_np, idx):
        """Векторизованный ragged-gather: для набора позиций idx собирает
        конкатенированные фичи + локальные offsets для EmbeddingBag.
        Полностью на numpy, без Python-цикла по батчу."""
        starts = off_np[idx]
        ends   = off_np[idx + 1]
        lens   = ends - starts
        total  = int(lens.sum())
        out_off = np.zeros(len(idx), dtype=np.int64)
        if len(idx) > 1:
            out_off[1:] = np.cumsum(lens)[:-1]
        seg_id = np.repeat(np.arange(len(idx), dtype=np.int64), lens)
        within = np.arange(total, dtype=np.int64) - out_off[seg_id]
        flat_src = starts[seg_id] + within
        ind_local = ind_np[flat_src]
        return ind_local, out_off

    def run_batch(idx, arrays, train):
        """Один батч. arrays = (w_ind, w_off, b_ind, b_off, sc, stm, y, hs) —
        numpy-массивы (полные в in-memory режиме, или локальные для блока в
        чанковом). idx — локальные индексы позиций в этих массивах."""
        w_ind, w_off, b_ind, b_off, sc, stm, y, hs = arrays
        w_il, w_ol = gather_ragged(w_ind, w_off, idx)
        b_il, b_ol = gather_ragged(b_ind, b_off, idx)
        w_ind_b = torch.from_numpy(w_il).long().to(device, non_blocking=True)
        w_off_b = torch.from_numpy(w_ol).to(device, non_blocking=True)
        b_ind_b = torch.from_numpy(b_il).long().to(device, non_blocking=True)
        b_off_b = torch.from_numpy(b_ol).to(device, non_blocking=True)
        stm_b = torch.from_numpy(np.asarray(stm[idx], dtype=np.int64)).to(device, non_blocking=True)
        sb = torch.from_numpy(np.asarray(sc[idx], dtype=np.float32)).to(device, non_blocking=True)
        if y is None:   # score-only (бинарный режим): outcome не используется
            yb = torch.full((len(idx),), 0.5, device=device)
            hb = torch.ones((len(idx),), device=device)
        else:
            yb = torch.from_numpy(np.asarray(y[idx], dtype=np.float32)).to(device, non_blocking=True)
            hb = torch.from_numpy(np.asarray(hs[idx], dtype=np.float32)).to(device, non_blocking=True)

        pred = model(w_ind_b, w_off_b, b_ind_b, b_off_b, stm_b)
        prob = torch.sigmoid(pred)
        # Таргеты в stm-POV (модель stm-relative; в данных score/outcome white-POV).
        stm_f = stm_b.float()
        sb_stm = sb * (1.0 - 2.0 * stm_f)
        yb_stm = yb * (1.0 - stm_f) + (1.0 - yb) * stm_f
        sc_prob = torch.sigmoid(sb_stm / SCORE_SCALE)
        sc_prob = torch.where(hb > 0.5, sc_prob, yb_stm)
        eff_lambda = LAMBDA * hb
        target = eff_lambda * sc_prob + (1.0 - eff_lambda) * yb_stm
        loss = F.mse_loss(prob, target)
        if train:
            opt.zero_grad(); loss.backward(); opt.step()
        return loss.item() * len(idx), len(idx)

    def load_block(p0, p1):
        """Материализует позиции [p0,p1) с диска в RAM ПОСЛЕДОВАТЕЛЬНЫМ чтением
        (memmap-срез). Офсеты ребейзятся к 0. Это ключ: вместо random-доступа по
        всему бинарю (своп-смерть на данных > RAM) — последовательные блоки."""
        ws, we = int(w_off_np[p0]), int(w_off_np[p1])
        bs, be = int(b_off_np[p0]), int(b_off_np[p1])
        w_ind_blk = np.array(w_ind_np[ws:we])
        w_off_blk = np.array(w_off_np[p0:p1 + 1]) - ws   # длина (p1-p0)+1, начинается с 0
        b_ind_blk = np.array(b_ind_np[bs:be])
        b_off_blk = np.array(b_off_np[p0:p1 + 1]) - bs
        sc_blk = np.array(sc_np[p0:p1])
        stm_blk = np.array(stm_np[p0:p1])
        y_blk = None if binary_mode else np.array(y_np[p0:p1])
        hs_blk = None if binary_mode else np.array(hs_np[p0:p1])
        return (w_ind_blk, w_off_blk, b_ind_blk, b_off_blk, sc_blk, stm_blk, y_blk, hs_blk)

    def epoch_inmemory(idx_arr, train):
        model.train(train)
        arrays = (w_ind_np, w_off_np, b_ind_np, b_off_np, sc_np, stm_np, y_np, hs_np)
        tot = 0.0; cnt = 0
        for s in range(0, len(idx_arr), BATCH):
            l, c = run_batch(idx_arr[s:s+BATCH], arrays, train)
            tot += l; cnt += c
        return tot / max(cnt, 1)

    def epoch_chunked(p_start, p_end, train, block_size):
        model.train(train)
        tot = 0.0; cnt = 0
        blocks = [(s, min(s + block_size, p_end)) for s in range(p_start, p_end, block_size)]
        if train:
            np.random.shuffle(blocks)        # порядок блоков случаен между эпохами
        for (b0, b1) in blocks:
            arrays = load_block(b0, b1)       # последовательное чтение блока в RAM
            local = np.arange(b1 - b0, dtype=np.int64)
            if train:
                np.random.shuffle(local)      # шаффл ВНУТРИ блока
            for s in range(0, len(local), BATCH):
                l, c = run_batch(local[s:s+BATCH], arrays, train)
                tot += l; cnt += c
        return tot / max(cnt, 1)

    # Разбивка train/val и выбор стратегии эпохи.
    if binary_mode:
        BLOCK = int(os.environ.get("NNUE_BLOCK", "4000000"))   # ~4M поз ≈ 600МБ/блок
        val_n = max(BATCH, n // 20)                            # 5% хвоста на валидацию
        train_end = n - val_n
        print(f"Чанковый режим: блок {BLOCK} поз, train [0,{train_end}), val [{train_end},{n})")
        run_train = lambda: epoch_chunked(0, train_end, True, BLOCK)
        run_val   = lambda: epoch_chunked(train_end, n, False, val_n)
    else:
        perm = np.random.permutation(n)
        cut = int(n * 0.95)
        train_pos, val_pos = perm[:cut], perm[cut:]
        run_train = lambda: (np.random.shuffle(train_pos), epoch_inmemory(train_pos, True))[1]
        run_val   = lambda: epoch_inmemory(val_pos, False)

    best_val = 1e9
    for ep in range(1, EPOCHS + 1):
        tr = run_train()
        with torch.no_grad():
            va = run_val()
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

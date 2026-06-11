#!/usr/bin/env python3
"""Пред-экстракция HalfKP-фич из EPD в компактный бинарь для стримингового
обучения. Парсинг python-chess дорогой (~15k поз/сек) — делаем его ОДИН раз,
а тренер потом меммапит результат и стримит чанками (RAM не лимит, только диск).

Выход (raw binary, без заголовков; форма/тип в <prefix>.meta.json):
    <prefix>.wfeat  int32  — конкатенированные white-POV индексы фич
    <prefix>.woff   int64  — офсеты (N+1)
    <prefix>.bfeat  int32  — black-POV индексы
    <prefix>.boff   int64
    <prefix>.score  int16  — score cp (white-POV)
    <prefix>.stm    int8   — 0=white to move, 1=black

Использование:
    python scripts/extract_features_bin.py <in.epd> <out_prefix> [limit]
"""
import sys, json, time, array
from pathlib import Path
import chess

IN = sys.argv[1]
PREFIX = sys.argv[2]
LIMIT = int(sys.argv[3]) if len(sys.argv) > 3 else 0  # 0 = всё

# HalfKA: короли — тоже фичи (KING:5). Блок на короля = 12*64 = 768.
PT_IDX = {chess.PAWN:0, chess.KNIGHT:1, chess.BISHOP:2, chess.ROOK:3, chess.QUEEN:4, chess.KING:5}
CHUNK = 1_000_000  # позиций на флаш

def halfkp_feats(board):
    wk = board.king(chess.WHITE); bk = board.king(chess.BLACK)
    if wk is None or bk is None:
        return None
    bkm = bk ^ 56
    wf = []; bf = []
    for sq, pc in board.piece_map().items():
        pt = PT_IDX[pc.piece_type]
        wcr = 0 if pc.color == chess.WHITE else 1
        wf.append(wk * 768 + (pt*2 + wcr)*64 + sq)
        bcr = 0 if pc.color == chess.BLACK else 1
        bf.append(bkm * 768 + (pt*2 + bcr)*64 + (sq ^ 56))
    return wf, bf, (0 if board.turn == chess.WHITE else 1)

def main():
    t0 = time.time()
    wfeat = array.array('i'); woff = array.array('q', [0])
    bfeat = array.array('i'); boff = array.array('q', [0])
    score = array.array('h'); stm = array.array('b')

    f_wfeat = open(PREFIX + ".wfeat", "wb")
    f_bfeat = open(PREFIX + ".bfeat", "wb")
    f_score = open(PREFIX + ".score", "wb")
    f_stm   = open(PREFIX + ".stm", "wb")
    # офсеты накапливаем в RAM целиком (N+1 int64 — для 50M это 400МБ, ок)
    # но обнулим базу при флашах фич.
    w_base = 0; b_base = 0
    n = 0; flushed_feat_w = 0; flushed_feat_b = 0

    def flush_feats():
        nonlocal flushed_feat_w, flushed_feat_b
        wfeat.tofile(f_wfeat); flushed_feat_w += len(wfeat); del wfeat[:]
        bfeat.tofile(f_bfeat); flushed_feat_b += len(bfeat); del bfeat[:]
        score.tofile(f_score); del score[:]
        stm.tofile(f_stm); del stm[:]

    with open(IN) as f:
        for line in f:
            parts = line.split('|')
            if len(parts) < 3:
                continue
            try:
                board = chess.Board(parts[0].strip())
                sc = int(parts[2].strip())
            except Exception:
                continue
            r = halfkp_feats(board)
            if r is None:
                continue
            wf, bf, s = r
            wfeat.extend(wf); woff.append(woff[-1] + len(wf))
            bfeat.extend(bf); boff.append(boff[-1] + len(bf))
            sc = max(-30000, min(30000, sc))
            score.append(sc); stm.append(s)
            n += 1
            if len(score) >= CHUNK:
                flush_feats()
                print(f"  {n} позиций за {time.time()-t0:.0f}s")
            if LIMIT and n >= LIMIT:
                break
    flush_feats()
    f_wfeat.close(); f_bfeat.close(); f_score.close(); f_stm.close()

    # офсеты пишем целиком в конце
    import numpy as np
    np.asarray(woff, dtype=np.int64).tofile(PREFIX + ".woff")
    np.asarray(boff, dtype=np.int64).tofile(PREFIX + ".boff")

    meta = {"n": n,
            "n_wfeat": int(woff[-1]), "n_bfeat": int(boff[-1]),
            "avg_feat": woff[-1]/max(n,1)}
    with open(PREFIX + ".meta.json", "w") as mf:
        json.dump(meta, mf, indent=2)
    print(f"Готово: {n} позиций, avg {meta['avg_feat']:.1f} фич, "
          f"за {time.time()-t0:.0f}s → {PREFIX}.*")

if __name__ == "__main__":
    main()

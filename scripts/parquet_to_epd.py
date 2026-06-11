#!/usr/bin/env python3
"""Конвертер lichess-stockfish parquet → наш EPD-формат.

Датасет mateuszgrzyb/lichess-stockfish-normalized: поля fen, depth, cp, mate.
cp — оценка Stockfish в сантипешках, WHITE-POV (проверено против локального SF:
для black-to-move позиции знак cp противоположен stm-POV оценке SF).

Выход: строки "FEN | 0.5 | cp_white".
  - outcome = 0.5 (фиктивный, не используется — тренируем с LAMBDA=1.0, чистый score)
  - cp_white = cp, либо для мата sign(mate)*MATE_CP

ВАЖНО: датасет отсортирован лексикографически по FEN (дедупликация), поэтому
первые строки — необычные композиции. Берём СЛУЧАЙНУЮ выборку по всем
row-group'ам, чтобы получить нормальное распределение позиций.

Использование:
    python scripts/parquet_to_epd.py <in.parquet> <out.epd> [target_n] [seed]
"""
import sys, random
import pyarrow.parquet as pq

IN = sys.argv[1] if len(sys.argv) > 1 else "lichess_data/train-00000.parquet"
OUT = sys.argv[2] if len(sys.argv) > 2 else "dataset_lichess.epd"
TARGET_N = int(sys.argv[3]) if len(sys.argv) > 3 else 10_000_000
SEED = int(sys.argv[4]) if len(sys.argv) > 4 else 42

MATE_CP = 10000  # |cp| для мата; sigmoid(10000/400) насыщается в ~1.0

def board_counts_ok(board):
    """Быстрый строковый фильтр нелегальных/композиционных позиций (lichess
    хранит и анализ произвольных позиций из редактора доски). ~0.2% мусора."""
    wK = board.count('K'); bK = board.count('k')
    if wK != 1 or bK != 1: return False
    if board.count('P') > 8 or board.count('p') > 8: return False
    for c in 'BNRQ':
        if board.count(c) > 4 or board.count(c.lower()) > 4: return False
    w = sum(board.count(c) for c in 'BNRQKP')
    b = sum(board.count(c) for c in 'bnrqkp')
    return w <= 16 and b <= 16

def main():
    random.seed(SEED)
    pf = pq.ParquetFile(IN)
    total_rows = pf.metadata.num_rows
    n_groups = pf.num_row_groups
    frac = min(1.0, TARGET_N / total_rows)
    print(f"Вход: {IN} ({total_rows} строк, {n_groups} row-groups)")
    print(f"Цель: ~{TARGET_N} позиций (доля {frac:.3f}), seed={SEED}")

    written = 0
    skipped = 0
    with open(OUT, "w") as out:
        for g in range(n_groups):
            tbl = pf.read_row_group(g, columns=["fen", "cp", "mate"]).to_pydict()
            fens = tbl["fen"]; cps = tbl["cp"]; mates = tbl["mate"]
            buf = []
            for i in range(len(fens)):
                if random.random() > frac:
                    continue
                cp = cps[i]; mate = mates[i]
                if cp is not None:
                    score = int(cp)
                elif mate is not None and mate != 0:
                    score = MATE_CP if mate > 0 else -MATE_CP
                else:
                    skipped += 1
                    continue
                # FEN в датасете без halfmove/fullmove счётчиков — допишем "0 1",
                # python-chess это переварит.
                fen = fens[i]
                board = fen.split(" ", 1)[0]
                if not board_counts_ok(board):
                    skipped += 1
                    continue
                if fen.count(" ") == 3:
                    fen = fen + " 0 1"
                buf.append(f"{fen} | 0.5 | {score}\n")
            out.writelines(buf)
            written += len(buf)
            if (g + 1) % 5 == 0 or g == n_groups - 1:
                print(f"  row-group {g+1}/{n_groups}: всего записано {written}")
    print(f"Готово: {written} позиций → {OUT} (пропущено без оценки: {skipped})")

if __name__ == "__main__":
    main()

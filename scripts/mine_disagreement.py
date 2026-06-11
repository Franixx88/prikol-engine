#!/usr/bin/env python3
"""«Петля самокритики», шаг 1: майнинг расхождений.

Находит позиции, где СТАТИЧЕСКАЯ оценка нашей сетки максимально расходится
с глубокой меткой (SF-оценка из датасета) — т.е. слепые зоны сетки.
Эти позиции потом подмешиваются в обучение с повышенным весом.

Статику считаем через standalone-тул halfkp_test (чистый инференс сетки,
без поиска и без HCE-бленда — нас интересуют слепые зоны именно НЕТА).

Фильтры (важны, без них майнинг ловит не то):
  - позиции под шахом отбрасываем: их статика бессмысленна by design,
    поиск всегда продлевает шахи — сетка их статически не оценивает;
  - |label| > cap отбрасываем: решённые/остро-тактические позиции,
    расхождение там — работа поиска, а не позиционная слепота сетки.

Использование:
    python scripts/mine_disagreement.py <pool.epd> <out.epd> [top_n] [sample_every] [cap_cp]

    pool.epd     — датасет "FEN | outcome | score_white"
    out.epd      — топ-N строк с наибольшим |static - label| (тот же формат)
    top_n        — сколько позиций отобрать (default 1_000_000)
    sample_every — брать каждую k-ю строку пула (default 4: из 64M смотрим 16M)
    cap_cp       — фильтр |label| (default 800)
"""
import sys, subprocess, heapq, time
from pathlib import Path
import chess

ROOT = Path(__file__).resolve().parent.parent
POOL = sys.argv[1] if len(sys.argv) > 1 else str(ROOT / "dataset_lichess_64m.epd")
OUT = sys.argv[2] if len(sys.argv) > 2 else str(ROOT / "mined.epd")
TOP_N = int(sys.argv[3]) if len(sys.argv) > 3 else 1_000_000
SAMPLE_EVERY = int(sys.argv[4]) if len(sys.argv) > 4 else 4
CAP = int(sys.argv[5]) if len(sys.argv) > 5 else 800
EVAL_BIN = ROOT / "halfkp_test"


def main():
    if not EVAL_BIN.exists():
        print(f"ERROR: {EVAL_BIN} не собран (make halfkp_test)"); sys.exit(2)
    proc = subprocess.Popen([str(EVAL_BIN)], stdin=subprocess.PIPE,
                            stdout=subprocess.PIPE, text=True, bufsize=1)
    heap = []  # min-heap of (delta, seq, line)
    seq = 0
    n_seen = n_used = n_check = n_cap = 0
    t0 = time.time()

    with open(POOL) as f:
        for i, line in enumerate(f):
            if i % SAMPLE_EVERY:
                continue
            n_seen += 1
            parts = line.split('|')
            if len(parts) < 3:
                continue
            fen = parts[0].strip()
            try:
                label = int(parts[2])
            except ValueError:
                continue
            if abs(label) > CAP:
                n_cap += 1
                continue
            # шах? — статика бессмысленна, пропускаем
            try:
                if chess.Board(fen).is_check():
                    n_check += 1
                    continue
            except Exception:
                continue
            # статическая оценка сетки (stm-POV) → white-POV
            proc.stdin.write(fen + "\n")
            resp = proc.stdout.readline().strip()
            if "cp=" not in resp:
                continue
            cp_stm = int(resp.rsplit("cp=", 1)[1])
            net_white = cp_stm if " w " in fen else -cp_stm
            delta = abs(net_white - label)
            n_used += 1
            seq += 1
            item = (delta, seq, line)
            if len(heap) < TOP_N:
                heapq.heappush(heap, item)
            else:
                heapq.heappushpop(heap, item)
            if n_used % 500_000 == 0:
                thr = heap[0][0] if len(heap) >= TOP_N else 0
                print(f"  {n_used} оценено за {time.time()-t0:.0f}s "
                      f"(порог δ сейчас: {thr})", flush=True)

    proc.stdin.close(); proc.wait()
    heap.sort(reverse=True)  # от большего δ к меньшему
    with open(OUT, "w") as out:
        for delta, _, line in heap:
            out.write(line)
    deltas = [h[0] for h in heap]
    print(f"Готово: просмотрено {n_seen}, оценено {n_used} "
          f"(шахи: {n_check}, |label|>{CAP}: {n_cap})")
    if deltas:
        print(f"Отобрано {len(deltas)}: δ от {deltas[-1]} до {deltas[0]} cp, "
              f"медиана {deltas[len(deltas)//2]} → {OUT}")


if __name__ == "__main__":
    main()

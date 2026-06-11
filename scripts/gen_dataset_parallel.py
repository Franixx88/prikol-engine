#!/usr/bin/env python3
"""Параллельная генерация датасета через multiprocessing.
Каждый воркер играет свою долю партий, пишет в отдельный файл.
Worker 0 также пишет live-state для визуализации.

Использование:
    .venv/bin/python scripts/gen_dataset_parallel.py [N_GAMES] [MOVETIME_MS] [N_WORKERS]
"""
import sys, time, random, os, multiprocessing as mp
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ENGINE = ROOT / "engine_bin"
# Имя выходного файла можно задать 4-м аргументом; по умолчанию dataset.epd.
# Формат строки: "FEN | outcome | score_cp"
#   outcome   — 0.0 / 0.5 / 1.0 (с точки зрения white, как и раньше)
#   score_cp  — оценка движка с точки зрения white (или 'NA' если info нет)
# Старые датасеты со строкой "FEN | outcome" остаются совместимыми с тренером.

N_GAMES = int(sys.argv[1]) if len(sys.argv) > 1 else 500
MOVETIME = int(sys.argv[2]) if len(sys.argv) > 2 else 100
N_WORKERS = int(sys.argv[3]) if len(sys.argv) > 3 else 6
OUT = Path(sys.argv[4]) if len(sys.argv) > 4 else ROOT / "dataset.epd"

OPENINGS = [
    None,  # стартпоз
    # === 1.e4 ===
    "rnbqkbnr/pppp1ppp/8/4p3/4P3/8/PPPP1PPP/RNBQKBNR w KQkq e6 0 2",       # open game
    "rnbqkbnr/pp1ppppp/8/2p5/4P3/8/PPPP1PPP/RNBQKBNR w KQkq c6 0 2",       # Sicilian
    "rnbqkbnr/ppp1pppp/8/3p4/4P3/8/PPPP1PPP/RNBQKBNR w KQkq d6 0 2",       # Scandi
    "rnbqkbnr/pp1ppppp/2p5/8/4P3/8/PPPP1PPP/RNBQKBNR w KQkq - 0 2",        # Caro-Kann
    "rnbqkbnr/pppp1ppp/4p3/8/4P3/8/PPPP1PPP/RNBQKBNR w KQkq - 0 2",        # French
    "rnbqkbnr/pppppp1p/6p1/8/4P3/8/PPPP1PPP/RNBQKBNR w KQkq - 0 2",        # Modern
    "rnbqkb1r/pppppppp/5n2/8/4P3/8/PPPP1PPP/RNBQKBNR w KQkq - 1 2",        # Alekhine
    "rnbqkbnr/ppp1pppp/8/3p4/4P3/5N2/PPPP1PPP/RNBQK2R b KQkq - 1 2",       # 1.e4 d5 2.Nf3
    "rnbqkb1r/pppp1ppp/5n2/4p3/4P3/2N5/PPPP1PPP/R1BQKBNR w KQkq - 2 3",    # Vienna
    "r1bqkbnr/pppp1ppp/2n5/4p3/4P3/5N2/PPPP1PPP/RNBQKB1R w KQkq - 2 3",    # Italian setup
    "r1bqkbnr/pppp1ppp/2n5/4p3/2B1P3/5N2/PPPP1PPP/RNBQK2R b KQkq - 3 3",   # Italian
    "rnbqkb1r/pp1ppppp/5n2/2p5/4P3/5N2/PPPP1PPP/RNBQKB1R w KQkq - 2 3",    # Sic Nf3
    "rnbqkb1r/pp1p1ppp/5n2/2pP4/4P3/8/PPP2PPP/RNBQKBNR b KQkq d6 0 3",     # Sicilian Alapin
    # === 1.d4 ===
    "rnbqkbnr/pppp1ppp/8/4p3/3P4/8/PPP1PPPP/RNBQKBNR w KQkq e6 0 2",       # 1.d4 e5
    "rnbqkbnr/ppp1pppp/8/3p4/3P4/8/PPP1PPPP/RNBQKBNR w KQkq d6 0 2",       # 1.d4 d5
    "rnbqkb1r/pppppppp/5n2/8/3P4/8/PPP1PPPP/RNBQKBNR w KQkq - 1 2",        # Indian def
    "rnbqkb1r/pppppppp/5n2/8/2PP4/8/PP2PPPP/RNBQKBNR b KQkq c3 0 2",       # 1.d4 Nf6 2.c4
    "rnbqkb1r/pppp1ppp/4pn2/8/2PP4/8/PP2PPPP/RNBQKBNR w KQkq - 0 3",       # Q's gambit decline
    "rnbqk2r/ppppppbp/5np1/8/2PP4/2N5/PP2PPPP/R1BQKBNR w KQkq - 2 4",      # King's Indian
    "rnbqkb1r/pppppp1p/5np1/8/3P4/8/PPP1PPPP/RNBQKBNR w KQkq - 1 3",       # KID start
    # === 1.c4 ===
    "rnbqkbnr/pppppppp/8/8/2P5/8/PP1PPPPP/RNBQKBNR b KQkq - 0 1",          # English
    "rnbqkb1r/pppppppp/5n2/8/2P5/8/PP1PPPPP/RNBQKBNR w KQkq - 1 2",        # English Nf6
    "rnbqkbnr/pp1ppppp/8/2p5/2P5/8/PP1PPPPP/RNBQKBNR w KQkq c6 0 2",       # English symmetric
    # === 1.Nf3 ===
    "rnbqkbnr/pppppppp/8/8/8/5N2/PPPPPPPP/RNBQKB1R b KQkq - 1 1",          # Réti
    "rnbqkb1r/pppppppp/5n2/8/8/5N2/PPPPPPPP/RNBQKB1R w KQkq - 2 2",        # Reti Nf6
    "rnbqkbnr/ppp1pppp/8/3p4/8/5N2/PPPPPPPP/RNBQKB1R w KQkq d6 0 2",       # 1.Nf3 d5
    # === Прочие ===
    "rnbqkbnr/ppppp1pp/5p2/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 2",          # Bird-ish
    "rnbqkbnr/pppppppp/8/8/8/2N5/PPPPPPPP/R1BQKBNR b KQkq - 1 1",          # 1.Nc3
    "rnbqkbnr/pppppppp/8/8/6P1/8/PPPPPP1P/RNBQKBNR b KQkq g3 0 1",         # 1.g3
    "rnbqkbnr/pppppp1p/8/6p1/3P4/8/PPP1PPPP/RNBQKBNR w KQkq - 0 2",        # 1.d4 g5 (Borg)
]


def worker(worker_id, n_games, movetime, out_path, visualize, progress_q):
    """Играет n_games партий, пишет позиции в out_path.
    Шлёт прогресс через progress_q как (worker_id, game_done, n_pos, result)."""
    import chess, chess.engine
    if visualize:
        sys.path.insert(0, str(ROOT))
        from match_state import MatchState
        state = MatchState("White", "Black", "PrikolEngine (white)", "PrikolEngine (black)")

    with open(out_path, "w") as out:
        for i in range(n_games):
            e1 = chess.engine.SimpleEngine.popen_uci(str(ENGINE))
            e2 = chess.engine.SimpleEngine.popen_uci(str(ENGINE))
            try:
                op = random.choice(OPENINGS)
                fen = chess.STARTING_FEN if op is None else op
                if visualize:
                    state.start_game(i + 1, n_games, True, movetime, movetime, fen)
                b = chess.Board(fen)
                positions = []  # (fen, quiet, score_cp_white_or_None)
                while not b.is_game_over(claim_draw=True) and len(b.move_stack) < 250:
                    in_check = b.is_check()
                    after_capture = b.halfmove_clock == 0 and len(b.move_stack) > 0
                    quiet = (not in_check) and (not after_capture) and len(b.move_stack) >= 6
                    eng = e1 if b.turn == chess.WHITE else e2
                    try:
                        r = eng.play(b, chess.engine.Limit(time=movetime / 1000),
                                     info=chess.engine.INFO_SCORE)
                    except Exception:
                        break
                    if r.move is None: break
                    # Извлекаем оценку из info ДО push — это оценка позиции,
                    # которую мы сейчас сохраняем. score из r.info уже относится
                    # к стороне на ходу; конвертируем в white-POV.
                    score_cp = None
                    score = r.info.get("score") if r.info else None
                    if score is not None:
                        sc_w = score.white()
                        # mate-score: даём большую (но не бесконечную) величину
                        score_cp = sc_w.score(mate_score=10000)
                    positions.append((b.fen(), quiet, score_cp))
                    b.push(r.move)
                    if visualize:
                        state.push_move(b, r.move)
                result = b.result(claim_draw=True)
                outcome = 1.0 if result == "1-0" else (0.0 if result == "0-1" else 0.5)
                kept = 0
                for fen2, q, sc in positions:
                    if q:
                        sc_field = "NA" if sc is None else str(sc)
                        out.write(f"{fen2} | {outcome} | {sc_field}\n")
                        kept += 1
                out.flush()
                if visualize:
                    # Накапливаем счёт по результатам для отображения.
                    progress_q.put((worker_id, i + 1, kept, result, b.fen()))
                else:
                    progress_q.put((worker_id, i + 1, kept, result, None))
            finally:
                try: e1.quit()
                except: pass
                try: e2.quit()
                except: pass


def main():
    print(f"Параллельная генерация: {N_GAMES} партий, {N_WORKERS} воркеров, "
          f"{MOVETIME}мс/ход")
    # Разделим игры по воркерам.
    per = [N_GAMES // N_WORKERS + (1 if i < N_GAMES % N_WORKERS else 0)
           for i in range(N_WORKERS)]

    # Очистим/удалим старые worker-файлы.
    worker_files = []
    for i in range(N_WORKERS):
        wf = ROOT / f"dataset_w{i}.epd"
        if wf.exists(): wf.unlink()
        worker_files.append(wf)

    progress_q = mp.Queue()
    procs = []
    for i in range(N_WORKERS):
        if per[i] == 0: continue
        p = mp.Process(target=worker, args=(i, per[i], MOVETIME, worker_files[i],
                                            i == 0, progress_q))
        p.start()
        procs.append(p)

    # Мониторинг.
    total_games_done = 0
    total_positions = 0
    white_wins = draws = black_wins = 0
    target_games = sum(per)
    t0 = time.time()
    last_print = t0
    while total_games_done < target_games:
        try:
            wid, gid, kept, result, fen = progress_q.get(timeout=10)
        except Exception:
            continue
        total_games_done += 1
        total_positions += kept
        if result == "1-0": white_wins += 1
        elif result == "0-1": black_wins += 1
        else: draws += 1
        now = time.time()
        if now - last_print >= 1.0 or total_games_done == target_games:
            elapsed = now - t0
            eta_min = (elapsed / total_games_done) * (target_games - total_games_done) / 60
            print(f"  [{total_games_done}/{target_games}] всего {total_positions} позиций, "
                  f"W{white_wins}/D{draws}/B{black_wins}, {elapsed:.0f}s, ETA {eta_min:.1f}min",
                  flush=True)
            last_print = now

    for p in procs:
        p.join()

    # Конкатенация.
    print("Конкатенация...")
    with OUT.open("w") as out:
        for wf in worker_files:
            if wf.exists():
                out.write(wf.read_text())
    total = sum(1 for _ in OUT.open())
    print(f"Готово: {total} позиций → {OUT}")


if __name__ == "__main__":
    main()

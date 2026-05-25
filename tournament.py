#!/usr/bin/env python3
"""Round-robin турнир всех версий PrikolEngine.

Каждая пара играет N партий (по умолчанию 4, по 2 каждым цветом).
Считается рейтинг каждой версии (Эло-приращения относительно средней).
Live-визуализация: http://localhost:8081/match.html

Использование:
    .venv/bin/python tournament.py [GAMES_PER_PAIR] [MOVETIME_MS]
"""
import sys, time, math, itertools, json
from pathlib import Path
from collections import defaultdict
import chess, chess.engine
from match_state import MatchState

ROOT = Path(__file__).resolve().parent

ENGINES = [
    # (short_name, full_name, binary_path)
    ("mailbox",  "1. Mailbox (legacy)",       ROOT / "legacy_mailbox" / "engine_bin"),
    ("pretune",  "2. Bitboards (pre-Texel)",   ROOT / "engine_bin_pretune"),
    ("hc",       "3. Handcrafted (post-Texel)", ROOT / "engine_bin_handcrafted"),
    ("nnue20",   "4. NNUE 20/80 (current)",    ROOT / "engine_bin_nnue20"),
    ("nnue50",   "5. NNUE 50/50",              ROOT / "engine_bin_nnue50"),
    ("nnue70",   "6. NNUE 70/30",              ROOT / "engine_bin_nnue70"),
]

GAMES_PER_PAIR = int(sys.argv[1]) if len(sys.argv) > 1 else 4
MT = int(sys.argv[2]) if len(sys.argv) > 2 else 200

OPENINGS = [
    chess.STARTING_FEN,
    "rnbqkbnr/ppp1pppp/8/3p4/4P3/8/PPPP1PPP/RNBQKBNR w KQkq d6 0 2",
    "rnbqkbnr/pp1ppppp/8/2p5/4P3/8/PPPP1PPP/RNBQKBNR w KQkq c6 0 2",
    "rnbqkbnr/pppp1ppp/8/4p3/4P3/8/PPPP1PPP/RNBQKBNR w KQkq e6 0 2",
    "rnbqkbnr/pppp1ppp/8/4p3/2P5/8/PP1PPPPP/RNBQKBNR b KQkq c3 0 2",
    "rnbqkb1r/pppppppp/5n2/8/3P4/8/PPP1PPPP/RNBQKBNR w KQkq - 1 2",
]


def play(white_bin, black_bin, fen, mt):
    w = chess.engine.SimpleEngine.popen_uci(str(white_bin))
    b = chess.engine.SimpleEngine.popen_uci(str(black_bin))
    try:
        board = chess.Board(fen)
        while not board.is_game_over(claim_draw=True) and len(board.move_stack) < 250:
            eng = w if board.turn == chess.WHITE else b
            try:
                r = eng.play(board, chess.engine.Limit(time=mt / 1000))
            except Exception:
                return ("0-1" if board.turn == chess.WHITE else "1-0"), board
            if r.move is None:
                break
            board.push(r.move)
            yield board, r.move
        result = board.result(claim_draw=True)
        return result, board
    finally:
        try: w.quit()
        except: pass
        try: b.quit()
        except: pass


def expected(ra, rb):
    return 1 / (1 + 10 ** ((rb - ra) / 400))


def main():
    # Проверка существования бинарей
    missing = [name for name, _, p in ENGINES if not p.exists()]
    if missing:
        print(f"ОТСУТСТВУЮТ бинари: {missing}")
        return

    pairs = list(itertools.combinations(range(len(ENGINES)), 2))
    total_games = len(pairs) * GAMES_PER_PAIR
    print(f"Турнир: {len(ENGINES)} движков, {len(pairs)} пар × {GAMES_PER_PAIR} = {total_games} партий")
    print(f"Movetime: {MT}мс, ETA ~ {total_games * 25 / 60:.1f} минут")
    print("=" * 70)

    # Статистика: scores[i][j] = (wins, draws, losses) i против j по очкам
    points = defaultdict(float)        # points[i] — суммарные очки
    games_played = defaultdict(int)
    matrix = {}                         # matrix[(i,j)] = "+W=D-L" от лица i
    pair_scores = defaultdict(lambda: [0, 0, 0])  # (i, j) → [wins_i, draws, wins_j]

    state = MatchState("Tournament", "RoundRobin", "PrikolEngine — Round Robin", "All versions")

    game_idx = 0
    t0 = time.time()
    for (i, j) in pairs:
        for g in range(GAMES_PER_PAIR):
            game_idx += 1
            white_idx, black_idx = (i, j) if g % 2 == 0 else (j, i)
            fen = OPENINGS[game_idx % len(OPENINGS)]
            w_name = ENGINES[white_idx][1]
            b_name = ENGINES[black_idx][1]
            # custom state для каждой игры
            state.s["us_short"] = ENGINES[white_idx][0]
            state.s["opp_short"] = ENGINES[black_idx][0]
            state.s["us_name"] = w_name
            state.s["opp_name"] = b_name
            state.start_game(game_idx, total_games, True, MT, MT, fen)

            # Играем
            board = chess.Board(fen)
            w_eng = chess.engine.SimpleEngine.popen_uci(str(ENGINES[white_idx][2]))
            b_eng = chess.engine.SimpleEngine.popen_uci(str(ENGINES[black_idx][2]))
            try:
                while not board.is_game_over(claim_draw=True) and len(board.move_stack) < 250:
                    eng = w_eng if board.turn == chess.WHITE else b_eng
                    try:
                        r = eng.play(board, chess.engine.Limit(time=MT / 1000))
                    except Exception:
                        result = "0-1" if board.turn == chess.WHITE else "1-0"
                        board.push(chess.Move.null())  # avoid infinite loop
                        break
                    else:
                        if r.move is None:
                            break
                        board.push(r.move)
                        state.push_move(board, r.move)
                else:
                    result = None
                if not result:
                    result = board.result(claim_draw=True)
            finally:
                try: w_eng.quit()
                except: pass
                try: b_eng.quit()
                except: pass

            # Очки
            if result == "1-0":
                points[white_idx] += 1.0
                pair_scores[(min(white_idx, black_idx), max(white_idx, black_idx))][0 if white_idx < black_idx else 2] += 1
            elif result == "0-1":
                points[black_idx] += 1.0
                pair_scores[(min(white_idx, black_idx), max(white_idx, black_idx))][2 if white_idx < black_idx else 0] += 1
            else:
                points[white_idx] += 0.5
                points[black_idx] += 0.5
                pair_scores[(min(white_idx, black_idx), max(white_idx, black_idx))][1] += 1
            games_played[white_idx] += 1
            games_played[black_idx] += 1

            elapsed = time.time() - t0
            eta = elapsed / game_idx * (total_games - game_idx)
            short_w = ENGINES[white_idx][0]
            short_b = ENGINES[black_idx][0]
            print(f"  [{game_idx:3d}/{total_games}] {short_w:7s}(W) vs {short_b:7s}(B): "
                  f"{result:8s} | elapsed {elapsed:.0f}s, ETA {eta/60:.1f}min", flush=True)

    # Финальные рейтинги (Эло-приращения через iterative фит).
    print("\n" + "=" * 70)
    print(f"Турнир завершён за {(time.time()-t0)/60:.1f} мин")
    print("=" * 70)

    # Простой Elo-фит: ratings r_i такие, что score_i = sum_j games(i,j) * expected(r_i, r_j)
    n = len(ENGINES)
    ratings = [1500.0] * n
    for _ in range(100):
        new = list(ratings)
        for i in range(n):
            expected_sum = 0
            actual = points[i]
            for j in range(n):
                if i == j: continue
                # сколько раз i играл с j
                gp = pair_scores[(min(i,j), max(i,j))]
                games_ij = gp[0] + gp[1] + gp[2]
                expected_sum += games_ij * expected(ratings[i], ratings[j])
            if games_played[i] > 0:
                # подстройка ELO в сторону соответствия
                diff = (actual - expected_sum) / games_played[i]
                new[i] = ratings[i] + diff * 100
        ratings = new

    # Нормируем средний рейтинг на 2500 (произвольная привязка)
    mean = sum(ratings) / n
    ratings = [r - mean + 2500 for r in ratings]

    # Сортируем по рейтингу
    order = sorted(range(n), key=lambda x: -ratings[x])
    print(f"\n{'Место':<6} {'Версия':<35} {'Очки':>8} {'Эло':>8}")
    print("-" * 65)
    for rank, idx in enumerate(order, 1):
        gp = games_played[idx]
        pct = points[idx] / gp * 100 if gp else 0
        print(f"{rank:<6} {ENGINES[idx][1]:<35} {points[idx]:>5.1f}/{gp:<2} ({pct:>4.0f}%) {ratings[idx]:>7.0f}")

    # Парные результаты — таблица
    print(f"\nПарная таблица (строка vs столбец, очки строки):")
    print(f"{'':>8}", end="")
    for j in range(n):
        print(f" {ENGINES[j][0]:>8}", end="")
    print()
    for i in range(n):
        print(f"{ENGINES[i][0]:>8}", end="")
        for j in range(n):
            if i == j:
                print(f" {'—':>8}", end="")
            else:
                gp = pair_scores[(min(i,j), max(i,j))]
                # очки i: если i<j → wins_first + 0.5*draws; иначе wins_second + 0.5*draws
                if i < j:
                    pts = gp[0] + 0.5 * gp[1]
                else:
                    pts = gp[2] + 0.5 * gp[1]
                total_p = gp[0] + gp[1] + gp[2]
                print(f" {pts:>3.1f}/{total_p:<2}", end="")
        print()

    # Сохраним результаты
    out = ROOT / "tournament_results.json"
    out.write_text(json.dumps({
        "engines": [e[1] for e in ENGINES],
        "points": [points[i] for i in range(n)],
        "games_played": [games_played[i] for i in range(n)],
        "ratings": ratings,
        "pair_scores": {f"{i}_{j}": pair_scores[(i,j)] for (i,j) in pair_scores},
    }, indent=2))
    print(f"\nРезультаты сохранены: {out}")


if __name__ == "__main__":
    main()

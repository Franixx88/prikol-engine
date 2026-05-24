#!/usr/bin/env python3
"""Генерирует датасет (FEN, исход) для Texel-тюнинга.

Играет N самоиграй-партий движка против себя на низком movetime,
из каждой партии вытаскивает тихие позиции (не шах, не сразу после взятия)
и метит исходом игры (1.0/0.5/0.0 с точки зрения белых).

Использование:
    .venv/bin/python scripts/gen_dataset.py [N_GAMES] [MOVETIME_MS]
"""
import sys, random, time
from pathlib import Path
import chess
import chess.engine

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
from match_state import MatchState

ENGINE = ROOT / "engine_bin"
OUT = ROOT / "dataset.epd"

N_GAMES = int(sys.argv[1]) if len(sys.argv) > 1 else 100
MOVETIME = int(sys.argv[2]) if len(sys.argv) > 2 else 30

OPENINGS = [
    chess.STARTING_FEN,
    "rnbqkb1r/pppppppp/5n2/8/8/2N5/PPPPPPPP/R1BQKBNR w KQkq - 2 2",
    "rnbqkbnr/ppp1pppp/8/3p4/4P3/8/PPPP1PPP/RNBQKBNR w KQkq d6 0 2",
    "rnbqkbnr/pp1ppppp/8/2p5/4P3/8/PPPP1PPP/RNBQKBNR w KQkq c6 0 2",
    "rnbqkbnr/pppp1ppp/8/4p3/4P3/8/PPPP1PPP/RNBQKBNR w KQkq e6 0 2",
    "rnbqkb1r/pppppppp/5n2/8/3P4/8/PPP1PPPP/RNBQKBNR w KQkq - 1 2",
    "rnbqkbnr/pp1ppppp/8/2p5/4P3/5N2/PPPP1PPP/RNBQKBNR b KQkq - 1 2",
    "rnbqkbnr/pppp1ppp/8/4p3/2P5/8/PP1PPPPP/RNBQKBNR b KQkq c3 0 2",
]


def play_one_game(state, game_idx, total_games):
    e1 = chess.engine.SimpleEngine.popen_uci(str(ENGINE))
    e2 = chess.engine.SimpleEngine.popen_uci(str(ENGINE))
    try:
        fen = random.choice(OPENINGS)
        state.start_game(game_idx, total_games, True, MOVETIME, MOVETIME, fen)
        b = chess.Board(fen)
        positions = []  # (fen, quiet)
        while not b.is_game_over(claim_draw=True) and len(b.move_stack) < 250:
            in_check = b.is_check()
            after_capture = b.halfmove_clock == 0 and len(b.move_stack) > 0
            quiet = (not in_check) and (not after_capture) and len(b.move_stack) >= 6
            positions.append((b.fen(), quiet))
            eng = e1 if b.turn == chess.WHITE else e2
            try:
                r = eng.play(b, chess.engine.Limit(time=MOVETIME / 1000))
            except Exception:
                break
            if r.move is None:
                break
            b.push(r.move)
            state.push_move(b, r.move)
        result = b.result(claim_draw=True)
        if result == "1-0":
            outcome = 1.0
        elif result == "0-1":
            outcome = 0.0
        else:
            outcome = 0.5
        return [(fen, outcome) for fen, q in positions if q], result
    finally:
        try: e1.quit()
        except: pass
        try: e2.quit()
        except: pass


def main():
    state = MatchState("White", "Black", "PrikolEngine (white)", "PrikolEngine (black)")
    t0 = time.time()
    total = 0
    white_wins = draws = black_wins = 0
    with OUT.open("w") as out:
        for i in range(N_GAMES):
            ps, res = play_one_game(state, i + 1, N_GAMES)
            for fen, outcome in ps:
                out.write(f"{fen} | {outcome}\n")
                total += 1
            out.flush()
            if res == "1-0": white_wins += 1
            elif res == "0-1": black_wins += 1
            else: draws += 1
            state.update_score(white_wins, draws, black_wins)
            state.finish_game(i + 1, True, res, i + 1 == N_GAMES)
            elapsed = time.time() - t0
            eta = (elapsed / (i + 1)) * (N_GAMES - i - 1)
            print(f"  [{i+1}/{N_GAMES}] +{len(ps)} (всего {total}, "
                  f"W{white_wins}/D{draws}/B{black_wins}), "
                  f"{elapsed:.0f}s, ETA {eta/60:.1f}min", flush=True)
    print(f"Готово: {total} позиций → {OUT}")


if __name__ == "__main__":
    main()

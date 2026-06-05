#!/usr/bin/env python3
"""A/B матч: новый bitboard-движок vs архив mailbox.

Использование:
    .venv/bin/python ab_match.py [GAMES] [MOVETIME_MS]

Открой http://localhost:8080/match.html — live-визуализация
(сначала запусти `node web/server.js` чтобы поднять статику).
"""
import sys, time, math
from pathlib import Path
import chess
import chess.engine
from match_state import MatchState

ROOT = Path(__file__).parent

GAMES = int(sys.argv[1]) if len(sys.argv) > 1 else 20
MOVETIME = int(sys.argv[2]) if len(sys.argv) > 2 else 300
# Опциональные пути к бинарникам (3-й и 4-й аргументы). По умолчанию — старая
# пара BB vs mailbox для обратной совместимости.
# Относительные пути резолвятся от папки этого скрипта, а не от cwd, — чтобы
# `./engine_next_xxx_bin` работало одинаково из любого места.
def _resolve(p):
    pp = Path(p)
    return pp if pp.is_absolute() else (ROOT / pp).resolve()
BB = _resolve(sys.argv[3]) if len(sys.argv) > 3 else ROOT / "engine_bin"
MB = _resolve(sys.argv[4]) if len(sys.argv) > 4 else ROOT / "legacy_mailbox/engine_bin"
# PGN всех партий (для ACPL-анализа). Перезаписываем при старте матча.
PGN_OUT = Path(sys.argv[5]) if len(sys.argv) > 5 else ROOT / "ab_match.pgn"
open(PGN_OUT, "w").close()

OPENINGS = [
    chess.STARTING_FEN,
    "rnbqkb1r/pppppppp/5n2/8/8/2N5/PPPPPPPP/R1BQKBNR w KQkq - 2 2",
    "rnbqkbnr/ppp1pppp/8/3p4/4P3/8/PPPP1PPP/RNBQKBNR w KQkq d6 0 2",
    "rnbqkbnr/pp1ppppp/8/2p5/4P3/8/PPPP1PPP/RNBQKBNR w KQkq c6 0 2",
    "rnbqkbnr/pppp1ppp/8/4p3/4P3/8/PPPP1PPP/RNBQKBNR w KQkq e6 0 2",
    "rnbqkb1r/pppppppp/5n2/8/3P4/8/PPP1PPPP/RNBQKBNR w KQkq - 1 2",
    "rnbqkbnr/pp1ppppp/8/2p5/4P3/5N2/PPPP1PPP/RNBQKBNR b KQkq - 1 2",
    "rnbqkbnr/pppp1ppp/8/4p3/2P5/8/PP1PPPPP/RNBQKBNR b KQkq c3 0 2",
    "rnbqkbnr/pppppp1p/6p1/8/3P4/8/PPP1PPPP/RNBQKBNR w KQkq - 0 2",
    "rnbqkbnr/pp1ppppp/2p5/8/3P4/8/PPP1PPPP/RNBQKBNR w KQkq - 0 2",
]


def play(white, black, fen, mt, state, us_white, game_idx, games_total):
    state.start_game(game_idx, games_total, us_white, mt, mt, fen)
    b = chess.Board(fen)
    while not b.is_game_over(claim_draw=True) and len(b.move_stack) < 300:
        eng = white if b.turn == chess.WHITE else black
        try:
            r = eng.play(b, chess.engine.Limit(time=mt / 1000))
        except Exception as e:
            return ("0-1" if b.turn == chess.WHITE else "1-0"), str(e), b
        if r.move is None:
            break
        b.push(r.move)
        state.push_move(b, r.move)
    return b.result(claim_draw=True), None, b


def save_pgn(path, board, white_name, black_name, result, opening_fen, round_i):
    """Дописывает партию в PGN-файл (для последующего ACPL-анализа)."""
    import chess.pgn
    game = chess.pgn.Game.from_board(board)
    game.headers["Event"] = "ab_match"
    game.headers["Round"] = str(round_i)
    game.headers["White"] = white_name
    game.headers["Black"] = black_name
    game.headers["Result"] = result
    if opening_fen != chess.STARTING_FEN:
        game.headers["FEN"] = opening_fen
        game.headers["SetUp"] = "1"
    with open(path, "a") as f:
        f.write(str(game) + "\n\n")


def elo_diff(score):
    s = max(0.001, min(0.999, score))
    return -400 * math.log10(1 / s - 1)


state = MatchState("BB", "MB", "BB (new bitboard)", "MB (legacy mailbox)")

print(f"BB (new) vs MB (legacy) — {GAMES} игр, {MOVETIME}мс/ход")
print("-" * 60)
wins = draws = losses = 0
t0 = time.time()
for i in range(GAMES):
    fen = OPENINGS[i % len(OPENINGS)]
    bb_white = (i % 2 == 0)
    try:
        bb = chess.engine.SimpleEngine.popen_uci(str(BB))
        mb = chess.engine.SimpleEngine.popen_uci(str(MB))
    except Exception as e:
        print(f"Не стартовал движок: {e}"); break

    w, b = (bb, mb) if bb_white else (mb, bb)
    result, err, final_board = play(w, b, fen, MOVETIME, state, bb_white, i + 1, GAMES)
    try: bb.quit()
    except: pass
    try: mb.quit()
    except: pass

    # Сохраняем PGN (имена сторон — по бинарникам, для ACPL-анализа).
    wname = (BB.name if bb_white else MB.name)
    bname = (MB.name if bb_white else BB.name)
    save_pgn(PGN_OUT, final_board, str(wname), str(bname), result, fen, i + 1)

    if result == "1-0":
        if bb_white: wins += 1
        else: losses += 1
    elif result == "0-1":
        if bb_white: losses += 1
        else: wins += 1
    else:
        draws += 1

    state.update_score(wins, draws, losses)
    state.finish_game(i + 1, bb_white, result, i + 1 == GAMES)

    n = wins + draws + losses
    score = (wins + 0.5 * draws) / n
    diff = elo_diff(score)
    elapsed = time.time() - t0
    side = "W" if bb_white else "B"
    print(f"  [{i+1:3d}/{GAMES}] BB как {side}: {result:8s} | "
          f"BB: +{wins} ={draws} -{losses} | Δ={diff:+.0f} Эло | {elapsed:.0f}s")

print("-" * 60)
n = wins + draws + losses
if n:
    score = (wins + 0.5 * draws) / n
    diff = elo_diff(score)
    se = math.sqrt(score * (1 - score) / n) * 1.96
    elo_lo = -400 * math.log10(1 / max(0.001, score - se) - 1)
    elo_hi = -400 * math.log10(1 / min(0.999, score + se) - 1)
    print(f"BB: +{wins} ={draws} -{losses}  ({score*100:.1f}%)")
    print(f"Прирост BB над MB: {diff:+.0f} Эло  (95% CI: {elo_lo:+.0f}…{elo_hi:+.0f})")

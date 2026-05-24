#!/usr/bin/env python3
"""ULTRA-матч: PrikolEngine BB+NNUE vs Stockfish MAX, 5000мс/ход.

Сохраняет PGN с аннотациями по eval каждого хода.
Live-визуализация: http://localhost:8081/match.html

Использование: .venv/bin/python showcase_ultra.py [MOVETIME_MS]
"""
import sys, time, math
from pathlib import Path
from datetime import datetime
import chess, chess.engine, chess.pgn
from match_state import MatchState

ROOT = Path(__file__).resolve().parent
ENGINE = ROOT / "engine_bin"
MT = int(sys.argv[1]) if len(sys.argv) > 1 else 5000

p = chess.engine.SimpleEngine.popen_uci(str(ENGINE))
s = chess.engine.SimpleEngine.popen_uci("stockfish")
try:
    s.configure({"Threads": 1})
except Exception:
    pass

state = MatchState("Prikol", "SF MAX", "PrikolEngine BB+NNUE", "Stockfish (full strength)")
state.start_game(1, 1, us_white=True, us_ms=MT, opp_ms=MT, fen=chess.STARTING_FEN)

print(f"🎬 ULTRA-матч: Prikol (W) vs Stockfish MAX (B), {MT}мс/ход")
print("=" * 70)

b = chess.Board()
game = chess.pgn.Game()
game.headers["Event"] = "PrikolEngine vs Stockfish (Ultra Showcase)"
game.headers["Date"] = datetime.now().strftime("%Y.%m.%d")
game.headers["White"] = "PrikolEngine BB+NNUE"
game.headers["Black"] = "Stockfish (max strength)"
game.headers["TimeControl"] = f"movetime/{MT}ms"
node = game
t0 = time.time()
last_eval_w = 0  # cp с точки зрения white

while not b.is_game_over(claim_draw=True) and len(b.move_stack) < 300:
    eng = p if b.turn == chess.WHITE else s
    who = "Prikol" if b.turn == chess.WHITE else "SF"
    try:
        info = eng.analyse(b, chess.engine.Limit(time=MT / 1000))
        move = info.get("pv", [None])[0]
        if move is None:
            break
        sc = info.get("score")
        depth = info.get("depth", 0)
        if sc is not None:
            cp_white = sc.pov(chess.WHITE).score(mate_score=10000)
            if cp_white is None:
                cp_white = 0
            last_eval_w = cp_white
    except Exception as e:
        print(f"  Ошибка {who}: {e}")
        break

    san = b.san(move)
    b.push(move)
    state.push_move(b, move)

    node = node.add_variation(move)
    node.comment = f"d{depth} cp{last_eval_w:+d}"

    elapsed = time.time() - t0
    ply = len(b.move_stack)
    print(f"  {ply:3d}. {who:6s} {san:7s}  d{depth:2d}  cp{last_eval_w:+5d}  | {elapsed:.0f}s elapsed", flush=True)

result = b.result(claim_draw=True)
game.headers["Result"] = result

print("=" * 70)
print(f"🏁 Результат: {result} за {len(b.move_stack)} полу-ходов ({time.time()-t0:.0f}s)")

# Сохраним PGN
pgn_path = ROOT / f"ultra_match_{datetime.now().strftime('%Y%m%d_%H%M%S')}.pgn"
with pgn_path.open("w") as f:
    print(game, file=f)
print(f"📋 PGN сохранён: {pgn_path}")

if result == "1-0":
    wins = 1; draws = 0; losses = 0
elif result == "0-1":
    wins = 0; draws = 0; losses = 1
else:
    wins = 0; draws = 1; losses = 0
state.update_score(wins, draws, losses)
state.finish_game(1, True, result, True)

p.quit(); s.quit()

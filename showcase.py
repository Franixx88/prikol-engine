#!/usr/bin/env python3
"""Показуха: одна партия Prikol vs Stockfish (полная сила).

Использование: .venv/bin/python showcase.py [MOVETIME_MS]
Дефолт: 1000 мс/ход (для обоих).

Live-визуализация: http://localhost:8081/match.html
"""
import sys, time, math
from pathlib import Path
import chess, chess.engine
from match_state import MatchState

ROOT = Path(__file__).resolve().parent
ENGINE = ROOT / "engine_bin"
MT = int(sys.argv[1]) if len(sys.argv) > 1 else 1000

p = chess.engine.SimpleEngine.popen_uci(str(ENGINE))
s = chess.engine.SimpleEngine.popen_uci("stockfish")
# Полная сила SF — без UCI_LimitStrength. Но один поток для честности нагрузки.
try:
    s.configure({"Threads": 1})
except Exception:
    pass

state = MatchState("Prikol", "SF MAX", "PrikolEngine BB", "Stockfish (full strength)")
state.start_game(1, 1, us_white=True, us_ms=MT, opp_ms=MT, fen=chess.STARTING_FEN)

print(f"Prikol (белые) vs Stockfish MAX (чёрные), {MT}ms/ход")
print("-" * 60)

b = chess.Board()
t0 = time.time()
while not b.is_game_over(claim_draw=True) and len(b.move_stack) < 300:
    eng = p if b.turn == chess.WHITE else s
    who = "Prikol" if b.turn == chess.WHITE else "SF"
    try:
        r = eng.play(b, chess.engine.Limit(time=MT / 1000))
    except Exception as e:
        print(f"  Ошибка движка {who}: {e}")
        break
    if r.move is None:
        break
    b.push(r.move)
    state.push_move(b, r.move)
    if len(b.move_stack) % 5 == 0:
        print(f"  {len(b.move_stack):3d} ходов, последний: {who} → {r.move.uci()}  "
              f"({time.time()-t0:.0f}s elapsed)", flush=True)

result = b.result(claim_draw=True)
us_white = True
if result == "1-0":
    wins = 1; draws = 0; losses = 0
elif result == "0-1":
    wins = 0; draws = 0; losses = 1
else:
    wins = 0; draws = 1; losses = 0
state.update_score(wins, draws, losses)
state.finish_game(1, us_white, result, True)

print("-" * 60)
print(f"Результат: {result} за {len(b.move_stack)} полу-ходов ({time.time()-t0:.0f}s)")
p.quit(); s.quit()

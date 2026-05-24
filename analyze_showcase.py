#!/usr/bin/env python3
"""Анализирует партию из match_state.json: для каждого хода Prikol считает
centipawn loss (насколько ход отстаёт от рекомендации Stockfish).
Из ACPL грубо оценивает Эло.
"""
import json, sys
from pathlib import Path
import chess, chess.engine

ROOT = Path(__file__).resolve().parent
STATE = ROOT / "web" / "match_state.json"
DEPTH = int(sys.argv[1]) if len(sys.argv) > 1 else 16

with STATE.open() as f:
    s = json.load(f)
moves_uci = s.get("moves", [])
us_white = s.get("us_white", True)
print(f"Загружено {len(moves_uci)} ходов. Prikol играл {'белыми' if us_white else 'чёрными'}.")
print(f"Анализ Stockfish на глубине {DEPTH}...")

sf = chess.engine.SimpleEngine.popen_uci("stockfish")
sf.configure({"Threads": 1, "Hash": 64})

def score_to_cp(score_obj, who):
    """Извлекает cp с точки зрения who (chess.WHITE/BLACK)."""
    s = score_obj.pov(who)
    if s.is_mate():
        return 10000 if s.mate() > 0 else -10000
    return s.score(mate_score=10000)

board = chess.Board()
prikol_color = chess.WHITE if us_white else chess.BLACK
cp_losses = []
move_details = []

for i, uci in enumerate(moves_uci):
    move = chess.Move.from_uci(uci)
    is_prikol = (board.turn == prikol_color)
    if is_prikol:
        # SF — что бы сыграл и какая оценка ДО хода Prikol
        info_before = sf.analyse(board, chess.engine.Limit(depth=DEPTH))
        score_before = score_to_cp(info_before["score"], prikol_color)
        best_move = info_before.get("pv", [None])[0]

        board.push(move)
        info_after = sf.analyse(board, chess.engine.Limit(depth=DEPTH))
        score_after = score_to_cp(info_after["score"], prikol_color)

        # cp_loss: насколько ухудшилась оценка нашей стороны.
        loss = max(0, score_before - score_after)
        cp_losses.append(loss)
        move_details.append((i, move.uci(), best_move.uci() if best_move else "?",
                             score_before, score_after, loss))
    else:
        board.push(move)

sf.quit()

# Распечатать худшие 10 ходов
move_details.sort(key=lambda x: -x[5])
print()
print("Топ-10 худших ходов Prikol:")
print(f"  {'ply':>4} {'played':>7} {'sf_best':>7} {'cp_before':>10} {'cp_after':>9} {'loss':>5}")
for d in move_details[:10]:
    print(f"  {d[0]:>4} {d[1]:>7} {d[2]:>7} {d[3]:>10} {d[4]:>9} {d[5]:>5}")

if cp_losses:
    acpl = sum(cp_losses) / len(cp_losses)
    print()
    print(f"Сделано ходов Prikol: {len(cp_losses)}")
    print(f"Средний centipawn loss (ACPL): {acpl:.1f}")
    # Грубое сопоставление ACPL → Эло
    def acpl_to_elo(a):
        # эмпирическая монотонная кривая (lichess approximation)
        if a < 15: return 3000
        if a < 25: return 2700
        if a < 35: return 2500
        if a < 50: return 2300
        if a < 70: return 2100
        if a < 100: return 1800
        if a < 150: return 1500
        return 1200
    elo = acpl_to_elo(acpl)
    print(f"Грубая оценка силы Prikol по этой партии: ~{elo} Эло")
    print(f"(точность ±150-200, одна партия — мало данных)")

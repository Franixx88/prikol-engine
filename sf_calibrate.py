#!/usr/bin/env python3
"""Абсолютная оценка силы: наш движок vs Stockfish с фиксированным UCI_Elo.

    .venv/bin/python sf_calibrate.py <our_bin> [--levels 2700,2850,3000]
        [--games 40] [--movetime 300] [--sf /usr/bin/stockfish]

Для каждого уровня E играет матч (чередуя цвета), считает счёт s нашего движка
и подразумеваемое Эло = E + (-400*log10(1/s - 1)). UCI_Elo у SF — его внутренняя
калибровка (не точный CCRL), поэтому это ОРИЕНТИР. Оба движка в 1 поток.
"""
import sys, time, math, argparse
from pathlib import Path
import chess, chess.engine
from match_state import MatchState   # живая трансляция в web/match.html

ROOT = Path(__file__).parent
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

def play(white, black, fen, mt, state=None):
    b = chess.Board(fen)
    while not b.is_game_over(claim_draw=True) and len(b.move_stack) < 300:
        eng = white if b.turn == chess.WHITE else black
        try:
            r = eng.play(b, chess.engine.Limit(time=mt / 1000))
        except Exception:
            return 0.0 if b.turn == chess.WHITE else 1.0
        if r.move is None: break
        b.push(r.move)
        if state: state.push_move(b, r.move)
    res = b.result(claim_draw=True)
    return {"1-0": 1.0, "0-1": 0.0}.get(res, 0.5)

def implied_elo(score, base):
    s = max(0.001, min(0.999, score))
    return base + (-400 * math.log10(1 / s - 1))

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("our_bin")
    ap.add_argument("--levels", default="2700,2850,3000")
    ap.add_argument("--games", type=int, default=40)
    ap.add_argument("--movetime", type=int, default=300)
    ap.add_argument("--sf", default="/usr/bin/stockfish")
    a = ap.parse_args()
    our = Path(a.our_bin).resolve()
    levels = [int(x) for x in a.levels.split(",")]

    print(f"НАШ: {our.name}  vs  Stockfish (UCI_Elo)  |  {a.games} игр/уровень, {a.movetime}мс/ход")
    print("=" * 64)
    for E in levels:
        W = D = L = 0
        t0 = time.time()
        state = MatchState(our.name[:10], f"SF{E}", our.name, f"Stockfish UCI_Elo {E}")
        for i in range(a.games):
            fen = OPENINGS[i % len(OPENINGS)]
            our_white = (i % 2 == 0)
            try:
                oe = chess.engine.SimpleEngine.popen_uci(str(our))
                sf = chess.engine.SimpleEngine.popen_uci(a.sf)
            except Exception as e:
                print(f"движок не стартовал: {e}"); return
            sf.configure({"UCI_LimitStrength": True, "UCI_Elo": E, "Threads": 1})
            try: oe.configure({"Threads": 1})
            except Exception: pass
            state.start_game(i + 1, a.games, our_white, a.movetime, a.movetime, fen)
            w, bl = (oe, sf) if our_white else (sf, oe)
            ws = play(w, bl, fen, a.movetime, state)
            os_ = ws if our_white else (1.0 - ws)
            if os_ == 1.0: W += 1
            elif os_ == 0.0: L += 1
            else: D += 1
            for e in (oe, sf):
                try: e.quit()
                except Exception: pass
            n = W + D + L
            res_str = "1-0" if ws == 1.0 else ("0-1" if ws == 0.0 else "1/2-1/2")
            state.update_score(W, D, L)
            state.finish_game(i + 1, our_white, res_str, i + 1 == a.games)
            sc = (W + 0.5 * D) / n
            print(f"  SF@{E} [{n:3d}/{a.games}] наш: +{W} ={D} -{L}  "
                  f"({sc*100:4.1f}%)  ~Эло {implied_elo(sc, E):.0f}  {time.time()-t0:.0f}s",
                  flush=True)
        n = W + D + L
        sc = (W + 0.5 * D) / n
        se = 1.96 * math.sqrt(sc * (1 - sc) / n)
        lo = implied_elo(max(0.001, sc - se), E)
        hi = implied_elo(min(0.999, sc + se), E)
        print(f"== SF@{E}: наш {sc*100:.1f}%  ->  ~Эло {implied_elo(sc, E):.0f}  "
              f"(95% CI {lo:.0f}..{hi:.0f}) ==")
        print("-" * 64)

if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""ACPL / accuracy анализ партий локальным Stockfish (как Lichess-анализ).

Для каждой позиции гоняем SF на фиксированной глубине, берём его оценку.
Потеря хода (centipawn loss) = eval_до_лучшего − eval_после_сыгранного,
с точки зрения ходящего, клампится в [0, CAP]. Усредняем по каждому игроку.

Accuracy% считаем по формуле Lichess (через win%): чем меньше потеря, тем выше.

Использование:
    python scripts/acpl_analyze.py <games.pgn> [depth] [cap_cp]
"""
import sys, math
import chess, chess.engine, chess.pgn

PGN = sys.argv[1] if len(sys.argv) > 1 else "ab_match.pgn"
DEPTH = int(sys.argv[2]) if len(sys.argv) > 2 else 18
CAP = int(sys.argv[3]) if len(sys.argv) > 3 else 1000   # макс. потеря на ход
SF_BIN = "stockfish"

def win_pct(cp):
    """cp (с точки зрения ходящего) → ожидаемый % очков (модель Lichess)."""
    return 50 + 50 * (2 / (1 + math.exp(-0.00368208 * cp)) - 1)

def accuracy_from_loss(wp_before, wp_after):
    """Lichess accuracy формула из падения win%."""
    d = max(0.0, wp_before - wp_after)
    return max(0.0, min(100.0, 103.1668 * math.exp(-0.04354 * d) - 3.1669))

class SF:
    """Обёртка с авто-рестартом: SF иногда падает (-6) на отдельных позициях."""
    def __init__(self):
        self.eng = chess.engine.SimpleEngine.popen_uci(SF_BIN)
    def restart(self):
        try: self.eng.quit()
        except Exception: pass
        self.eng = chess.engine.SimpleEngine.popen_uci(SF_BIN)
    def eval_cp(self, board, depth):
        """cp с точки зрения стороны на ходу. Терминальные позиции — без SF."""
        if board.is_checkmate():
            return -100000          # на ходу — уже мат, проигрыш
        if board.is_game_over():
            return 0                # пат/ничья
        try:
            info = self.eng.analyse(board, chess.engine.Limit(depth=depth))
        except chess.engine.EngineTerminatedError:
            self.restart()
            try:
                info = self.eng.analyse(board, chess.engine.Limit(depth=depth))
            except Exception:
                return None          # пропустить ход
        return info["score"].pov(board.turn).score(mate_score=100000)

def main():
    sf = SF()
    stats = {}  # name -> [sum_loss, n_moves, sum_acc]
    games = 0
    with open(PGN) as f:
        while True:
            game = chess.pgn.read_game(f)
            if game is None:
                break
            games += 1
            white = game.headers.get("White", "White")
            black = game.headers.get("Black", "Black")
            board = game.board()
            for mv in game.mainline_moves():
                mover = white if board.turn == chess.WHITE else black
                cp_before = sf.eval_cp(board, DEPTH)
                board.push(mv)
                cp_after_pov = sf.eval_cp(board, DEPTH)
                if cp_before is None or cp_after_pov is None:
                    continue  # позицию пропустили (SF не смог) — не считаем
                cp_after = -cp_after_pov  # к точке зрения ходившего
                loss = max(0, min(CAP, cp_before - cp_after))
                acc = accuracy_from_loss(win_pct(cp_before), win_pct(cp_after))
                s = stats.setdefault(mover, [0, 0, 0.0])
                s[0] += loss; s[1] += 1; s[2] += acc
            print(f"  партия {games}: {white} vs {black} [{game.headers.get('Result','?')}]")
    try: sf.eng.quit()
    except Exception: pass

    print("\n" + "=" * 60)
    print(f"Анализ {games} партий, SF depth {DEPTH}")
    print(f"{'Движок':<32} {'ACPL':>7} {'Accuracy%':>10} {'ходов':>7}")
    print("-" * 60)
    for name, (sl, n, sa) in sorted(stats.items(), key=lambda x: x[1][0]/max(x[1][1],1)):
        print(f"{name:<32} {sl/max(n,1):>7.1f} {sa/max(n,1):>10.1f} {n:>7}")

if __name__ == "__main__":
    main()
